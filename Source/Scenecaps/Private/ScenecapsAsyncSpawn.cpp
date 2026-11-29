// Plugins/Scenecaps/Source/Scenecaps/Private/ScenecapsAsyncSpawn.cpp

#include "ScenecapsAsyncSpawn.h"

#include "ScenecapsAsset.h"
#include "ScenecapsModule.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void UScenecapsAsyncSpawnSubsystem::Deinitialize()
{
    // 世界销毁时不能再广播委托（监听方可能已失效），只做静默清理
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TickTimerHandle);
    }

    bIsRunning = false;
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
    for (int32 i = 0; i < Asset->Entries.Num(); ++i)
    {
        ChildrenByParent.FindOrAdd(Asset->Entries[i].ParentId).Add(i);
    }

    struct FStackNode
    {
        int32 Index;
        FTransform ParentWorld;
        bool bParentSkipped;
    };

    TArray<FStackNode> Stack;
    Stack.Reserve(Asset->Entries.Num());
    for (int32 i = 0; i < Asset->Entries.Num(); ++i)
    {
        if (Asset->Entries[i].ParentId == Asset->RootId)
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
        Tasks.Add(FScenecapsAsyncSpawnTask{Node.Index, Node.ParentWorld, Node.bParentSkipped});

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

    // 游离条目（找不到父条目）：与原 SpawnCollectionEx 一致，按根级处理
    for (int32 i = 0; i < Asset->Entries.Num() && Tasks.Num() < MaxTasks; ++i)
    {
        if (!Visited.Contains(Asset->Entries[i].EntryId))
        {
            Tasks.Add(FScenecapsAsyncSpawnTask{i, WorldTransform, false});
        }
    }

    if (Tasks.Num() == 0)
    {
        WeakAsset.Reset();
        return false;
    }

    Tasks.Shrink();

    bIsRunning = true;
    // 速率 0 的循环 Timer 即"每帧一次"，由所属世界的 TimerManager 驱动，世界销毁时自动停止
    World->GetTimerManager().SetTimer(
        TickTimerHandle, this, &UScenecapsAsyncSpawnSubsystem::ProcessBatch, 0.0f, true);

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

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TickTimerHandle);
    }
    Finish(false);
}

void UScenecapsAsyncSpawnSubsystem::ProcessBatch()
{
    if (!bIsRunning)
    {
        return;
    }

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
        const FScenecapsAsyncSpawnTask& Task = Tasks[NextTaskIndex];
        if (!Asset->Entries.IsValidIndex(Task.EntryIndex))
        {
            continue;
        }

        const FScenecapsEntry& BaseEntry = Asset->Entries[Task.EntryIndex];

        // 简化点：不复用 SpawnCollectionEx 的递归/Processed 状态（那样会把整棵树一次性生成），
        // 而是逐条调用 Asset 的 SpawnSingleEntry，父子关系由本子系统的 EntryToActor 映射即时挂接。
        TMap<FGuid, AActor*> NewActors;
        TArray<AActor*> Spawned = Asset->SpawnSingleEntry(
            World, WeakWorldContextActor.Get(), BaseEntry, Task.ParentWorld,
            SpawnVariantName, /*bIncludeHidden=*/false, Task.bParentSkipped, NewActors);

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
}

void UScenecapsAsyncSpawnSubsystem::Finish(bool bCompleted)
{
    if (!bIsRunning)
    {
        return;
    }
    bIsRunning = false;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TickTimerHandle);
    }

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
