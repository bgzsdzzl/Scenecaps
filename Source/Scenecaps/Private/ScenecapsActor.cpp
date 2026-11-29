#include "ScenecapsActor.h"

#include "ScenecapsAsset.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "ScenecapsModifierManager.h"

// Data Layer 的查询/状态切换 API 在 Game 目标同样可用（BlueprintCallable/ENGINE_API），
// 因此这些头文件不能放在 WITH_EDITOR 内；仅编辑器专属的 Actor 打层操作单独条件编译。
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"

AScenecapsActor::AScenecapsActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickInterval = 0.25f;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);
}

// ---------- Data Layer helpers ----------

void AScenecapsActor::EnsureDataLayerCached()
{
    if (!CachedDataLayerAsset && !TargetDataLayer.IsNull())
    {
        CachedDataLayerAsset = TargetDataLayer.LoadSynchronous();
    }
}

// ---------- Rebuild / Clear ----------

void AScenecapsActor::Rebuild()
{
#if WITH_EDITOR
    Modify();
#endif

    Clear();
    EnsureDataLayerCached();
    if (ShouldDeferRebuild()) return;

    UScenecapsAsset* Asset = CollectionAsset.LoadSynchronous();
    if (!Asset) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const FTransform BaseTransform = GetActorTransform();
    TMap<FGuid, AActor*> EntryToActor;
    TArray<AActor*> NewActors =
        Asset->SpawnCollectionEx(this, BaseTransform, bIncludeHidden, ActiveVariant, EntryToActor);

    SpawnedActors.Reserve(NewActors.Num());

    for (AActor* Actor : NewActors)
    {
        if (!Actor) continue;
#if WITH_EDITOR
        Actor->SetIsSpatiallyLoaded(false);
#endif
        if (Actor->GetAttachParentActor() == nullptr)
        {
            Actor->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
        }
        SpawnedActors.Add(Actor);
    }

    // 记录条目 -> Actor 映射，供变体过渡精确应用，并记录实际添加的 Data Layer
    SpawnedEntries.Reserve(EntryToActor.Num());
    for (const TPair<FGuid, AActor*>& Pair : EntryToActor)
    {
        AActor* Actor = Pair.Value;
        if (!Actor) continue;

        FScenecapsSpawnedEntry Record;
        Record.EntryId = Pair.Key;
        Record.Actor = Actor;
        Record.SpawnTransform = Actor->GetActorTransform();

        const FScenecapsEntry* SourceEntry = Asset->Entries.FindByPredicate(
            [&](const FScenecapsEntry& X) { return X.EntryId == Pair.Key; });
        if (SourceEntry)
        {
            Record.BaseRelativeTransform =
                Asset->ApplyVariantToEntry(*SourceEntry, ActiveVariant).RelativeTransform;
        }

#if WITH_EDITOR
        UDataLayerAsset* LayerToUse = nullptr;
        if (SourceEntry)
        {
            if (!SourceEntry->DataLayer.IsNull())
            {
                LayerToUse = SourceEntry->DataLayer.LoadSynchronous();
            }
        }
        if (!LayerToUse) LayerToUse = CachedDataLayerAsset;
        if (LayerToUse)
        {
            ApplyDataLayerToActor(Actor, LayerToUse);
            Record.AppliedDataLayer = LayerToUse;
        }
#endif
        SpawnedEntries.Add(Record);
    }
}

void AScenecapsActor::Clear()
{
#if WITH_EDITOR
    // 只移除本次重建实际添加过的 Data Layer，避免残留条目专属层
    for (const FScenecapsSpawnedEntry& Record : SpawnedEntries)
    {
        if (!Record.AppliedDataLayer) continue;
        if (AActor* Actor = Record.Actor.Get())
        {
            if (IsValid(Actor))
            {
                RemoveDataLayerFromActor(Actor, Record.AppliedDataLayer);
            }
        }
    }
#endif
    SpawnedEntries.Empty();

    for (TObjectPtr<AActor>& Ptr : SpawnedActors)
    {
        if (AActor* Actor = Ptr.Get())
        {
            if (IsValid(Actor))
            {
                Actor->Destroy();
            }
        }
    }
    SpawnedActors.Empty();
}

// ---------- AActor lifecycle ----------

void AScenecapsActor::Destroyed()
{
    Clear();
    Super::Destroyed();
}

void AScenecapsActor::PostDuplicate(bool bDuplicateForPIE)
{
    Super::PostDuplicate(bDuplicateForPIE);
    SpawnedActors.Empty();
    Rebuild();
}

void AScenecapsActor::BeginPlay()
{
    Super::BeginPlay();
    EnsureDataLayerCached();

#if WITH_EDITOR
    if (bSpawnOnDataLayerLoaded && !TargetDataLayer.IsNull())
    {
        SetActorTickEnabled(true);
    }

    if (!ShouldDeferRebuild())
    {
        Rebuild();
    }
#else
    // Game 目标：按 Data Layer 状态决定是否生成，避免“先生成再清除”造成闪烁
    if (bSpawnOnDataLayerLoaded && !TargetDataLayer.IsNull())
    {
        SetActorTickEnabled(true);
        bRuntimeDataLayerStateInitialized = true;
        bLastRuntimeDataLayerActive = IsTargetDataLayerActive();
        if (bLastRuntimeDataLayerActive)
        {
            Rebuild();
        }
    }
    else
    {
        // 未绑定 Data Layer 或无需等待时，与编辑器路径一致直接生成集合
        Rebuild();
    }
#endif
}

void AScenecapsActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    SetActorTickEnabled(false);
    Super::EndPlay(EndPlayReason);
}

void AScenecapsActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bSpawnOnDataLayerLoaded || TargetDataLayer.IsNull()) return;

#if WITH_EDITOR
    // 编辑器保持既有行为：以“是否已生成 Actor”作为判定依据
    const bool bActive = IsTargetDataLayerActive();
    const bool bExists = SpawnedActors.Num() > 0;

    if (bActive && !bExists) Rebuild();
    else if (!bActive && bExists) Clear();
#else
    // Game：显式记录上次应用的状态，仅在状态变化时触发，避免每帧重复 Rebuild/Clear
    const bool bActive = IsTargetDataLayerActive();
    if (!bRuntimeDataLayerStateInitialized || bActive != bLastRuntimeDataLayerActive)
    {
        bRuntimeDataLayerStateInitialized = true;
        bLastRuntimeDataLayerActive = bActive;
        if (bActive)
        {
            Rebuild();
        }
        else
        {
            Clear();
        }
    }
#endif
}
#if WITH_EDITOR

void AScenecapsActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);

    const FName PropName = PropertyChangedEvent.GetPropertyName();
    if (PropName == GET_MEMBER_NAME_CHECKED(AScenecapsActor, CollectionAsset) ||
        PropName == GET_MEMBER_NAME_CHECKED(AScenecapsActor, bIncludeHidden) ||
        PropName == GET_MEMBER_NAME_CHECKED(AScenecapsActor, ActiveVariant))
    {
        Rebuild();
    }
    else if (PropName == GET_MEMBER_NAME_CHECKED(AScenecapsActor, TargetDataLayer) ||
        PropName == GET_MEMBER_NAME_CHECKED(AScenecapsActor, bSpawnOnDataLayerLoaded))
    {
        CachedDataLayerAsset = TargetDataLayer.IsNull()
            ? nullptr : TargetDataLayer.LoadSynchronous();

        SetActorTickEnabled(bSpawnOnDataLayerLoaded && !TargetDataLayer.IsNull());
        Rebuild();
    }
}
#endif

// ---------- WP state query ----------

bool AScenecapsActor::IsTargetDataLayerActive() const
{
    if (TargetDataLayer.IsNull()) return true;
    UWorld* World = GetWorld();
    if (!World) return true;
    UDataLayerManager* Manager = UDataLayerManager::GetDataLayerManager(World);
    if (!Manager) return true;

    UDataLayerAsset* Asset = CachedDataLayerAsset
        ? CachedDataLayerAsset.Get()
        : TargetDataLayer.LoadSynchronous();
    if (!Asset) return true;

    const UDataLayerInstance* Instance = Manager->GetDataLayerInstanceFromAsset(Asset);
    if (!Instance) return true;

    return Manager->GetDataLayerInstanceRuntimeState(Instance) == EDataLayerRuntimeState::Activated;
}

bool AScenecapsActor::ShouldDeferRebuild() const
{
    if (!bSpawnOnDataLayerLoaded) return false;
    if (TargetDataLayer.IsNull()) return false;
#if WITH_EDITOR
    if (GIsEditor && GetWorld() && GetWorld()->WorldType == EWorldType::Editor) return false;
#endif
    return !IsTargetDataLayerActive();
}

FText AScenecapsActor::GetDataLayerStatusText() const
{
    if (TargetDataLayer.IsNull()) return FText::FromString(TEXT("N/A (no Data Layer)"));
    UWorld* World = GetWorld();
    if (!World) return FText::FromString(TEXT("No World"));
    UDataLayerManager* M = UDataLayerManager::GetDataLayerManager(World);
    if (!M) return FText::FromString(TEXT("No DataLayerManager"));

    UDataLayerAsset* Asset = TargetDataLayer.LoadSynchronous();
    if (!Asset) return FText::FromString(TEXT("Asset missing"));
    const UDataLayerInstance* Instance = M->GetDataLayerInstanceFromAsset(Asset);
    if (!Instance) return FText::FromString(TEXT("Instance not registered"));

    switch (M->GetDataLayerInstanceRuntimeState(Instance))
    {
    case EDataLayerRuntimeState::Activated: return FText::FromString(TEXT("Activated"));
    case EDataLayerRuntimeState::Loaded:    return FText::FromString(TEXT("Loaded"));
    case EDataLayerRuntimeState::Unloaded:  return FText::FromString(TEXT("Unloaded"));
    default:                                return FText::FromString(TEXT("Unknown"));
    }
}

UDataLayerAsset* AScenecapsActor::GetTargetDataLayer() const
{
    return TargetDataLayer.LoadSynchronous();
}

void AScenecapsActor::SetTargetDataLayer(UDataLayerAsset* InDataLayer, bool bApplyImmediately)
{
    if (TargetDataLayer.Get() == InDataLayer) return;
    TargetDataLayer = InDataLayer;
    CachedDataLayerAsset = InDataLayer;
    if (bApplyImmediately) Rebuild();
}

void AScenecapsActor::SetDataLayerActive(bool bActive)
{
    if (!TargetDataLayer.IsNull())
    {
        if (UDataLayerManager* Manager = UDataLayerManager::GetDataLayerManager(GetWorld()))
        {
            if (UDataLayerAsset* Asset = TargetDataLayer.LoadSynchronous())
            {
                if (const UDataLayerInstance* Instance = Manager->GetDataLayerInstanceFromAsset(Asset))
                {
                    Manager->SetDataLayerInstanceRuntimeState(const_cast<UDataLayerInstance*>(Instance), bActive ? EDataLayerRuntimeState::Activated : EDataLayerRuntimeState::Unloaded);
                }
            }
        }
    }
}

bool AScenecapsActor::IsTargetDataLayerActiveRuntime() const
{
    return IsTargetDataLayerActive();
}

void AScenecapsActor::SetTargetDataLayerRuntimeState(bool bActivate)
{
    SetDataLayerActive(bActivate);
}

FText AScenecapsActor::GetTargetDataLayerStatusTextRuntime() const
{
    return GetDataLayerStatusText();
}

#if WITH_EDITOR

void AScenecapsActor::ApplyDataLayerToActor(AActor* Actor, UDataLayerAsset* LayerAsset) const
{
    if (!Actor || !LayerAsset) return;
    UWorld* World = GetWorld();
    if (!World) return;
    UDataLayerManager* Manager = UDataLayerManager::GetDataLayerManager(World);
    if (!Manager) return;
    if (const UDataLayerInstance* Instance = Manager->GetDataLayerInstanceFromAsset(LayerAsset))
    {
        Actor->AddDataLayer(Instance);
    }
}

void AScenecapsActor::RemoveDataLayerFromActor(AActor* Actor, UDataLayerAsset* LayerAsset) const
{
    if (!Actor || !LayerAsset) return;
    UWorld* World = GetWorld();
    if (!World) return;
    UDataLayerManager* Manager = UDataLayerManager::GetDataLayerManager(World);
    if (!Manager) return;
    if (const UDataLayerInstance* Instance = Manager->GetDataLayerInstanceFromAsset(LayerAsset))
    {
        Actor->RemoveDataLayer(Instance);
    }
}

#endif

void AScenecapsActor::SetISMContainerActor(AActor* InActor)
{
    ISMContainerActor = InActor;
}

AActor* AScenecapsActor::GetISMContainerActor() const
{
    return ISMContainerActor;
}

// ---------- Runtime Blueprint API ----------

UScenecapsAsset* AScenecapsActor::GetCollectionAsset() const
{
    return CollectionAsset.LoadSynchronous();
}

FName AScenecapsActor::GetActiveVariant() const
{
    return ActiveVariant;
}

TArray<FName> AScenecapsActor::GetVariantNames() const
{
    TArray<FName> Names;
    if (!CollectionAsset.IsNull())
    {
        if (UScenecapsAsset* Asset = CollectionAsset.LoadSynchronous())
            Names = Asset->GetVariantNames();
    }
    return Names;
}

void AScenecapsActor::SetCollectionAsset(UScenecapsAsset* InAsset, bool bRebuildImmediately)
{
    if (CollectionAsset.Get() == InAsset) return;
    CollectionAsset = InAsset;
    if (bRebuildImmediately) Rebuild();
}

void AScenecapsActor::SetActiveVariant(FName InVariant, bool bRebuildImmediately)
{
    if (ActiveVariant == InVariant) return;
    ActiveVariant = InVariant;
    if (bRebuildImmediately) Rebuild();
}

TArray<AActor*> AScenecapsActor::GetSpawnedActorArray() const
{
    TArray<AActor*> Result;
    Result.Reserve(SpawnedActors.Num());
    for (const TObjectPtr<AActor>& Ptr : SpawnedActors)
    {
        if (AActor* Actor = Ptr.Get())
            Result.Add(Actor);
    }
    return Result;
}

TArray<AActor*> AScenecapsActor::FindSpawnedActorsByClass(TSubclassOf<AActor> ActorClass) const
{
    TArray<AActor*> Result;
    for (const TObjectPtr<AActor>& Ptr : SpawnedActors)
    {
        if (AActor* Actor = Ptr.Get())
        {
            if (Actor->IsA(ActorClass))
                Result.Add(Actor);
        }
    }
    return Result;
}

UScenecapsModifierManager* AScenecapsActor::GetOrCreateModifierManager()
{
    if (!ModifierManager)
    {
        ModifierManager = NewObject<UScenecapsModifierManager>(this);
    }
    return ModifierManager;
}

void AScenecapsActor::ApplyModifiers(EScenecapsModifierPhase Phase, FName VariantName, FGuid EntryId)
{
    if (UScenecapsModifierManager* Mgr = GetOrCreateModifierManager())
    {
        Mgr->ExecuteModifiers(CollectionAsset.LoadSynchronous(), Phase, VariantName, EntryId, this);
    }
}

void AScenecapsActor::ApplyModifiersToActor(AActor* Actor, FName VariantName)
{
    if (!Actor) return;
    if (UScenecapsModifierManager* Mgr = GetOrCreateModifierManager())
    {
        Mgr->ExecuteModifiersOnActor(Actor, CollectionAsset.LoadSynchronous(), VariantName);
    }
}