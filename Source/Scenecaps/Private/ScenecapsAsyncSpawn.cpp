// Plugins/Scenecaps/Source/Scenecaps/Private/ScenecapsAsyncSpawn.cpp

#include "ScenecapsAsyncSpawn.h"

#include "ScenecapsAsset.h"
#include "ScenecapsModule.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void UScenecapsAsyncSpawnSubsystem::Deinitialize()
{
    // 世界销毁时不能再广播委托（监听方可能已失效），只做静默清理。
    // 已排队的 SetTimerForNextTick 回调随世界销毁失效，另有 bIsRunning / Generation 防护。
    bIsRunning = false;
    ++Generation;
    Tasks.Reset();
    EntryToActor.Reset();
    SpawnedActors.Reset();
    WeakAsset.Reset();
    WeakWorldContextActor.Reset();
    NextTaskIndex = 0;

    Super::Deinitialize();
}

bool UScenecapsAsyncSpawnSubsystem::BeginAsyncSpawn(
    UObject* WorldContextObject,
    UScenecapsAsset* Asset,
    const FTransform& WorldTransform,
    FName VariantName,
    int32 InEntriesPerFrame)
{
    if (bIsRunning)
    {
        UE_LOG(LogScenecaps, Warning, TEXT("Async spawn is already in progress, request ignored."));
        return false;
    }

    UWorld* World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)
        : nullptr;
    if (!World || !IsValid(Asset) || Asset->Entries.Num() == 0)
    {
        UE_LOG(LogScenecaps, Warning, TEXT("Async spawn aborted: invalid world, asset or empty collection."));
        return false;
    }

    // 本子系统是 UWorldSubsystem，Timer 与 Actor 都必须在其所属世界执行；
    // 若 WorldContextObject 指向另一个世界，直接拒绝，避免跨世界生成。
    if (World != GetWorld())
    {
        UE_LOG(LogScenecaps, Warning,
            TEXT("Async spawn aborted: WorldContextObject belongs to a different world than this subsystem."));
        return false;
    }

    Tasks.Reset();
    EntryToActor.Reset();
    SpawnedActors.Reset();
    WeakAsset = Asset;
    WeakWorldContextActor = Cast<AActor>(WorldContextObject);
    SpawnVariantName = VariantName;
    this->EntriesPerFrame = FMath::Max(1, InEntriesPerFrame);
    NextTaskIndex = 0;

    // 一次性规划出"父在前、子在后"的扁平任务表；真正的 Spawn 在后续帧分批执行。
    // 这里只做变换/可见性的预计算，不生成任何 Actor。
    TMap<FGuid, TArray<int32>> ChildrenByParent;
    ChildrenByParent.Reserve(Asset->Entries.Num());
    TSet<FGuid> AllEntryIds;
    AllEntryIds.Reserve(Asset->Entries.Num());
    for (int32 i = 0; i < Asset->Entries.Num(); ++i)
    {
        const FScenecapsEntry& Entry = Asset->Entries[i];
        ChildrenByParent.FindOrAdd(Entry.ParentId).Add(i);
        AllEntryIds.Add(Entry.EntryId);
    }

    struct FStackNode
    {
        int32 Index;
        FTransform ParentWorld;
        bool bParentSkipped;
    };

    TArray<FStackNode> Stack;
    Stack.Reserve(Asset->Entries.Num());
    // 根条目与游离条目（父不存在）统一按根级入栈，整棵子树都由同一个栈循环遍历，
    // 这样游离节点的后代也能继承计算出的 ParentWorld / bParentSkipped，不丢失相对父变换。
    for (int32 i = 0; i < Asset->Entries.Num(); ++i)
    {
        const FGuid& ParentId = Asset->Entries[i].ParentId;
        if (ParentId == Asset->RootId || !AllEntryIds.Contains(ParentId))
        {
            Stack.Add(FStackNode{i, WorldTransform, false});
        }
    }

    TSet<FGuid> Visited;
    Visited.Reserve(Asset->Entries.Num());
    constexpr int32 MaxTasks = 100000; // 防御异常数据导致的循环引用

    while (Stack.Num() > 0 && Tasks.Num() < MaxTasks)
    {
        const FStackNode Node = Stack.Pop();
        const FScenecapsEntry& Entry = Asset->Entries[Node.Index];
        if (Visited.Contains(Entry.EntryId))
        {
            continue;
        }
        Visited.Add(Entry.EntryId);
        // 额外保存 EntryId：多帧期间条目可能被删除/重排，生成时按 Id 重新查找
        Tasks.Add(FScenecapsAsyncSpawnTask{
            Node.Index, Entry.EntryId, Node.ParentWorld, Node.bParentSkipped});

        // 与 SpawnSingleEntry 内部规则一致：先算有效条目，再算子条目使用的世界变换
        const FScenecapsEntry Applied = Asset->ApplyVariantToEntry(Entry, VariantName);
        const FTransform FinalWorld = Applied.RelativeTransform * Node.ParentWorld;
        const bool bShouldSpawn = Applied.bVisible; // 分帧生成不生成隐藏条目
        const bool bChildSkipped = Node.bParentSkipped || !bShouldSpawn;

        if (const TArray<int32>* Children = ChildrenByParent.Find(Entry.EntryId))
        {
            for (int32 ChildIdx : *Children)
            {
                Stack.Add(FStackNode{ChildIdx, FinalWorld, bChildSkipped});
            }
        }
    }

    // 规划被 MaxTasks 截断（仍有条目未规划）视为失败，避免静默少生成却上报成功。
    for (const FScenecapsEntry& Entry : Asset->Entries)
    {
        if (!Visited.Contains(Entry.EntryId))
        {
            UE_LOG(LogScenecaps, Warning,
                TEXT("Async spawn aborted: planning truncated at %d tasks."), MaxTasks);
            Tasks.Reset();
            WeakAsset.Reset();
            return false;
        }
    }

    if (Tasks.Num() == 0)
    {
        WeakAsset.Reset();
        return false;
    }

    Tasks.Shrink();

    bIsRunning = true;
    // 代次令牌：取消或重新生成后递增，让已排队的上一轮回调自行失效
    ++Generation;
    // 用"下一帧回调 + 末尾重新调度"推进，避免 0 速率循环 Timer 的语义歧义；
    // 由所属世界的 TimerManager 驱动，世界销毁后回调不再落地。
    World->GetTimerManager().SetTimerForNextTick(
        this, &UScenecapsAsyncSpawnSubsystem::ProcessBatch);

    UE_LOG(LogScenecaps, Log,
        TEXT("Async spawn started: %d tasks, %d entries/frame."), Tasks.Num(), EntriesPerFrame);
    return true;
}

void UScenecapsAsyncSpawnSubsystem::CancelAsyncSpawn()
{
    if (!bIsRunning)
    {
        return;
    }

    // Finish 会清空任务表并广播；已排队的下一帧回调靠 bIsRunning / Generation 检查自行退出
    Finish(false);
}

void UScenecapsAsyncSpawnSubsystem::ProcessBatch()
{
    if (!bIsRunning)
    {
        return;
    }

    const uint32 LocalGen = Generation;
    UWorld* World = GetWorld();
    UScenecapsAsset* Asset = WeakAsset.Get();
    if (!World || !IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("Async spawn aborted: world or asset became invalid."));
        Finish(false);
        return;
    }

    const int32 BatchEnd = FMath::Min(NextTaskIndex + EntriesPerFrame, Tasks.Num());
    for (; NextTaskIndex < BatchEnd; ++NextTaskIndex)
    {
        // 代次 / 运行态检查：同步触发的取消或新一轮生成会让本批次立即失效
        if (Generation != LocalGen || !bIsRunning)
        {
            return;
        }

        // 按值拷贝，避免 Finish 清空 Tasks 后引用悬空
        const FScenecapsAsyncSpawnTask Task = Tasks[NextTaskIndex];

        // 简化点：不快照整棵条目数据，而是按 EntryId 在当前数组重新查找；
        // 找不到说明条目已被删除，跳过该任务，避免用过时下标生成错误条目。
        const FScenecapsEntry* BaseEntryPtr = Asset->Entries.FindByPredicate(
            [&Task](const FScenecapsEntry& Candidate) { return Candidate.EntryId == Task.EntryId; });
        if (!BaseEntryPtr)
        {
            continue;
        }
        const FScenecapsEntry& BaseEntry = *BaseEntryPtr;

        // 简化点：不复用 SpawnCollectionEx 的递归/Processed 状态（那样会把整棵树一次性生成），
        // 而是逐条调用 Asset 的 SpawnSingleEntry，父子关系由本子系统的 EntryToActor 映射即时挂接。
        TMap<FGuid, AActor*> NewActors;
        TArray<AActor*> Spawned = Asset->SpawnSingleEntry(
            World, WeakWorldContextActor.Get(), BaseEntry, Task.ParentWorld,
            SpawnVariantName, /*bIncludeHidden=*/false, Task.bParentSkipped, NewActors);

        // SpawnSingleEntry 可能同步触发回调（取消 / 立即发起新一轮），
        // 此时任务表可能已被清空重建，必须立刻停止本批次，不能再用固定 BatchEnd 继续迭代。
        if (Generation != LocalGen || !bIsRunning)
        {
            return;
        }

        for (AActor* Actor : Spawned)
        {
            if (IsValid(Actor))
            {
                SpawnedActors.Add(Actor);
            }
        }
        for (const TPair<FGuid, AActor*>& Pair : NewActors)
        {
            EntryToActor.Add(Pair.Key, Pair.Value);
        }

        // 父条目先于子条目处理，因此此时父 Actor 已经存在
        AActor** ChildPtr = EntryToActor.Find(BaseEntry.EntryId);
        AActor** ParentPtr = EntryToActor.Find(BaseEntry.ParentId);
        if (ChildPtr && ParentPtr && IsValid(*ChildPtr) && IsValid(*ParentPtr) && *ChildPtr != *ParentPtr)
        {
            (*ChildPtr)->AttachToActor(*ParentPtr, FAttachmentTransformRules::KeepWorldTransform);
        }
    }

    if (NextTaskIndex >= Tasks.Num())
    {
        Finish(true);
    }
    else
    {
        // 每帧推进：始终用本子系统所属世界的 TimerManager 调度下一帧
        World->GetTimerManager().SetTimerForNextTick(
            this, &UScenecapsAsyncSpawnSubsystem::ProcessBatch);
    }
}

void UScenecapsAsyncSpawnSubsystem::Finish(bool bCompleted)
{
    if (!bIsRunning)
    {
        return;
    }
    bIsRunning = false;
    ++Generation;

    int32 ValidCount = 0;
    for (const TWeakObjectPtr<AActor>& WeakActor : SpawnedActors)
    {
        if (WeakActor.IsValid())
        {
            ++ValidCount;
        }
    }

    // 先清理再广播：回调里 IsSpawnInProgress() 已是 false，且回调可能立即发起新一轮生成，
    // 因此广播之后不再触碰任何成员状态。
    Tasks.Reset();
    EntryToActor.Reset();
    SpawnedActors.Reset();
    WeakAsset.Reset();
    WeakWorldContextActor.Reset();
    NextTaskIndex = 0;

    OnAsyncSpawnCompleted.Broadcast(bCompleted, ValidCount);
}
