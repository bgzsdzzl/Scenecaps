// Plugins/Scenecaps/Source/Scenecaps/Private/ScenecapsAsset.cpp

#include "ScenecapsAsset.h"

#include "ScenecapsEntryRegistry.h"
#include "ScenecapsModule.h"
#include "ScenecapsActor.h"

#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "ScenecapsISMComponent.h"
#include "ScenecapsModifierManager.h"

UScenecapsAsset::UScenecapsAsset()
{
    RootId = FGuid::NewGuid();
}

void UScenecapsAsset::PostLoad()
{
    Super::PostLoad();
    if (!RootId.IsValid())
    {
        RootId = FGuid::NewGuid();
    }
}

// ---------- Variant helpers ----------

TArray<FName> UScenecapsAsset::GetVariantNames() const
{
    TArray<FName> Out;
    Out.Reserve(Variants.Num());
    for (const FScenecapsVariant& V : Variants)
    {
        if (!V.Name.IsNone())
        {
            Out.Add(V.Name);
        }
    }
    return Out;
}

const FScenecapsVariant* UScenecapsAsset::FindVariant(FName VariantName) const
{
    if (VariantName.IsNone()) return nullptr;
    return Variants.FindByPredicate(
        [&](const FScenecapsVariant& V) { return V.Name == VariantName; });
}

const FScenecapsEntryOverride* UScenecapsAsset::FindOverride(
    const FScenecapsVariant& Variant, FGuid EntryId) const
{
    return Variant.Overrides.FindByPredicate(
        [&](const FScenecapsEntryOverride& O) { return O.EntryId == EntryId; });
}

/** 把一条稀疏覆盖写入目标条目；只写 bOverrideXxx 打开的字段。 */
static void ApplyEntryOverride(const FScenecapsEntryOverride& Override, FScenecapsEntry& InOutEntry)
{
    if (Override.bOverrideVisible)
    {
        InOutEntry.bVisible = Override.bVisible;
    }
    if (Override.bOverrideTransform)
    {
        InOutEntry.RelativeTransform = Override.RelativeTransform;
    }
    if (Override.bOverrideMaterial)
    {
        InOutEntry.MaterialOverride = Override.MaterialOverride;
        InOutEntry.MaterialSlotIndex = Override.MaterialSlotIndex;
    }
    // ---- 新增：自定义参数覆盖 ----
    if (Override.bOverrideFloatParams)
    {
        InOutEntry.FloatParams = Override.FloatParams;
    }
    if (Override.bOverrideVectorParams)
    {
        InOutEntry.VectorParams = Override.VectorParams;
    }
    if (Override.bOverrideColorParams)
    {
        InOutEntry.ColorParams = Override.ColorParams;
    }
    if (Override.bOverrideBoolParams)
    {
        InOutEntry.BoolParams = Override.BoolParams;
    }
    // ---- 新增：程序化参数覆盖 ----
    if (Override.bOverrideProceduralParams)
    {
        InOutEntry.ProceduralParams = Override.ProceduralParams;
    }
}

FScenecapsEntry UScenecapsAsset::ApplyVariantToEntry(
    const FScenecapsEntry& BaseEntry, FName VariantName) const
{
    FScenecapsEntry Result = BaseEntry;

    const FScenecapsVariant* Variant = FindVariant(VariantName);
    if (!Variant) return Result;

    // 递归顺序：父 -> 子。每条 override 都是稀疏的，因此子只覆盖自己打开的字段，
    // 父未覆盖的字段自然保留 Base，实现"稀疏继承 + 子覆盖父"。
    TSet<FName> Visited;
    TFunction<void(const FScenecapsVariant&)> ApplyRecursive =
        [&](const FScenecapsVariant& Current)
        {
            if (Visited.Contains(Current.Name))
            {
                UE_LOG(LogScenecaps, Warning,
                    TEXT("Circular variant inheritance detected at '%s', skipping to avoid infinite recursion."),
                    *Current.Name.ToString());
                return;
            }
            Visited.Add(Current.Name);

            if (!Current.ParentVariant.IsNone())
            {
                if (const FScenecapsVariant* Parent = FindVariant(Current.ParentVariant))
                {
                    ApplyRecursive(*Parent);
                }
                else
                {
                    UE_LOG(LogScenecaps, Warning,
                        TEXT("Variant '%s' references missing parent '%s'; inheritance chain stops here."),
                        *Current.Name.ToString(), *Current.ParentVariant.ToString());
                }
            }

            if (const FScenecapsEntryOverride* Override = FindOverride(Current, Result.EntryId))
            {
                ApplyEntryOverride(*Override, Result);
            }
        };

    ApplyRecursive(*Variant);
    return Result;
}

TArray<FName> UScenecapsAsset::GetVariantChain(FName VariantName) const
{
    TArray<FName> Chain;
    if (VariantName.IsNone()) return Chain;

    TSet<FName> Visited;
    FName Current = VariantName;
    while (!Current.IsNone())
    {
        if (Visited.Contains(Current))
        {
            UE_LOG(LogScenecaps, Warning,
                TEXT("Circular variant inheritance detected while building chain at '%s'."),
                *Current.ToString());
            break;
        }
        Visited.Add(Current);

        const FScenecapsVariant* Variant = FindVariant(Current);
        if (!Variant) break;

        Chain.Add(Current);
        Current = Variant->ParentVariant;
    }

    // Chain 当前是"自身 -> 根"，翻转为"根 -> 自身"
    TArray<FName> RootToSelf;
    RootToSelf.SetNum(Chain.Num());
    for (int32 i = 0; i < Chain.Num(); ++i)
    {
        RootToSelf[Chain.Num() - 1 - i] = Chain[i];
    }
    return RootToSelf;
}

// ---- 新增：变体插值实现 ----

static float LerpFloat(float A, float B, float Alpha) { return A + (B - A) * Alpha; }
static FVector LerpVector(const FVector& A, const FVector& B, float Alpha) { return FMath::Lerp(A, B, Alpha); }
static FLinearColor LerpColor(const FLinearColor& A, const FLinearColor& B, float Alpha) { return FMath::Lerp(A, B, Alpha); }
static FTransform LerpTransform(const FTransform& A, const FTransform& B, float Alpha)
{
    // FMath::Lerp 对四元数是线性插值，结果不是单位四元数，会造成缩放/旋转异常；使用 Slerp
    return FTransform(
        FQuat::Slerp(A.GetRotation().GetNormalized(), B.GetRotation().GetNormalized(), Alpha),
        FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha),
        FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Alpha)
    );
}

FScenecapsInterpolatedEntry UScenecapsAsset::InterpolateEntry(
    const FScenecapsEntry& BaseEntry,
    FName FromVariant,
    FName ToVariant,
    float Alpha) const
{
    FScenecapsInterpolatedEntry Result;
    Result.EntryId = BaseEntry.EntryId;

    // 应用 From 变体
    FScenecapsEntry FromEntry = ApplyVariantToEntry(BaseEntry, FromVariant);
    // 应用 To 变体
    FScenecapsEntry ToEntry = ApplyVariantToEntry(BaseEntry, ToVariant);

    // 插值
    Alpha = FMath::Clamp(Alpha, 0.0f, 1.0f);

    Result.bVisible = Alpha < 0.5f ? FromEntry.bVisible : ToEntry.bVisible;
    Result.RelativeTransform = LerpTransform(FromEntry.RelativeTransform, ToEntry.RelativeTransform, Alpha);
    Result.MaterialOverride = Alpha < 0.5f ? FromEntry.MaterialOverride : ToEntry.MaterialOverride;
    Result.MaterialSlotIndex = Alpha < 0.5f ? FromEntry.MaterialSlotIndex : ToEntry.MaterialSlotIndex;

    // 插值 FloatParams
    for (const auto& Pair : FromEntry.FloatParams)
    {
        float FromVal = Pair.Value;
        float ToVal = ToEntry.FloatParams.Contains(Pair.Key) ? ToEntry.FloatParams[Pair.Key] : 0.0f;
        Result.FloatParams.Add(Pair.Key, LerpFloat(FromVal, ToVal, Alpha));
    }
    // To 中有但 From 中没有的
    for (const auto& Pair : ToEntry.FloatParams)
    {
        if (!FromEntry.FloatParams.Contains(Pair.Key))
        {
            Result.FloatParams.Add(Pair.Key, LerpFloat(0.0f, Pair.Value, Alpha));
        }
    }

    // 插值 VectorParams
    for (const auto& Pair : FromEntry.VectorParams)
    {
        FVector FromVal = Pair.Value;
        FVector ToVal = ToEntry.VectorParams.Contains(Pair.Key) ? ToEntry.VectorParams[Pair.Key] : FVector::ZeroVector;
        Result.VectorParams.Add(Pair.Key, LerpVector(FromVal, ToVal, Alpha));
    }
    for (const auto& Pair : ToEntry.VectorParams)
    {
        if (!FromEntry.VectorParams.Contains(Pair.Key))
        {
            Result.VectorParams.Add(Pair.Key, LerpVector(FVector::ZeroVector, Pair.Value, Alpha));
        }
    }

    // 插值 ColorParams
    for (const auto& Pair : FromEntry.ColorParams)
    {
        FLinearColor FromVal = Pair.Value;
        FLinearColor ToVal = ToEntry.ColorParams.Contains(Pair.Key) ? ToEntry.ColorParams[Pair.Key] : FLinearColor::Transparent;
        Result.ColorParams.Add(Pair.Key, LerpColor(FromVal, ToVal, Alpha));
    }
    for (const auto& Pair : ToEntry.ColorParams)
    {
        if (!FromEntry.ColorParams.Contains(Pair.Key))
        {
            Result.ColorParams.Add(Pair.Key, LerpColor(FLinearColor::Transparent, Pair.Value, Alpha));
        }
    }

    // BoolParams 不插值，用 Alpha 阈值
    for (const auto& Pair : FromEntry.BoolParams)
    {
        bool FromVal = Pair.Value;
        bool ToVal = ToEntry.BoolParams.Contains(Pair.Key) ? ToEntry.BoolParams[Pair.Key] : false;
        Result.BoolParams.Add(Pair.Key, Alpha < 0.5f ? FromVal : ToVal);
    }
    for (const auto& Pair : ToEntry.BoolParams)
    {
        if (!FromEntry.BoolParams.Contains(Pair.Key))
        {
            Result.BoolParams.Add(Pair.Key, Alpha >= 0.5f ? Pair.Value : false);
        }
    }

    return Result;
}

TArray<FScenecapsInterpolatedEntry> UScenecapsAsset::InterpolateAllEntries(
    FName FromVariant,
    FName ToVariant,
    float Alpha) const
{
    TArray<FScenecapsInterpolatedEntry> Results;
    Results.Reserve(Entries.Num());

    for (const FScenecapsEntry& Entry : Entries)
    {
        Results.Add(InterpolateEntry(Entry, FromVariant, ToVariant, Alpha));
    }

    return Results;
}

FScenecapsVariantTransition UScenecapsAsset::BeginTransition(
    FName FromVariant,
    FName ToVariant,
    float Duration,
    EScenecapsInterpolationEase EaseType,
    bool bLoop,
    bool bPingPong) const
{
    FScenecapsVariantTransition Transition;
    Transition.FromVariant = FromVariant;
    Transition.ToVariant = ToVariant;
    Transition.Duration = FMath::Max(Duration, 0.001f);
    Transition.EaseType = EaseType;
    Transition.bLoop = bLoop;
    Transition.bPingPong = bPingPong;
    Transition.bIsActive = true;
    Transition.ElapsedTime = 0.0f;
    Transition.Alpha = 0.0f;
    return Transition;
}

// ---------- Spawn ----------

TArray<AActor*> UScenecapsAsset::SpawnCollection(
    UObject* WorldContextObject,
    const FTransform& WorldTransform,
    bool bIncludeHidden,
    FName VariantName)
{
    TMap<FGuid, AActor*> Ignored;
    return SpawnCollectionEx(WorldContextObject, WorldTransform, bIncludeHidden, VariantName, Ignored);
}

TArray<AActor*> UScenecapsAsset::SpawnCollectionEx(UObject* WorldContextObject, const FTransform& WorldTransform, bool bIncludeHidden, FName VariantName, TMap<FGuid, AActor*>& OutEntryToActor)
{
    TArray<AActor*> SpawnedActors;

    UWorld* World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)
        : nullptr;
    if (!World) return SpawnedActors;

    static thread_local TArray<const UScenecapsAsset*> GRecursionStack;
    constexpr int32 GMaxNestingDepth = 16;

    if (GRecursionStack.Contains(this))
    {
        UE_LOG(LogScenecaps, Error,
            TEXT("Circular reference detected: %s, skipping spawn"), *GetName());
        return SpawnedActors;
    }
    if (GRecursionStack.Num() >= GMaxNestingDepth)
    {
        UE_LOG(LogScenecaps, Error,
            TEXT("Nesting depth exceeds %d, skipping: %s"), GMaxNestingDepth, *GetName());
        return SpawnedActors;
    }

    GRecursionStack.Push(this);
    struct FRecursionGuard
    {
        ~FRecursionGuard() { GRecursionStack.Pop(); }
    } RecursionGuard;

    TMap<FGuid, AActor*> IdToActor;
    TSet<FGuid>          Processed;

    // 单条目生成抽到 SpawnSingleEntry，递归只负责遍历父子关系；分帧生成复用同一个函数。
    TFunction<void(const FScenecapsEntry&, const FTransform&, bool)> SpawnEntry =
        [&](const FScenecapsEntry& BaseEntry, const FTransform& ParentWorld, bool bParentSkipped)
        {
            if (Processed.Contains(BaseEntry.EntryId))
            {
                return;
            }
            Processed.Add(BaseEntry.EntryId);

            TMap<FGuid, AActor*> EntryActors;
            TArray<AActor*> NewActors = SpawnSingleEntry(
                World, WorldContextObject, BaseEntry, ParentWorld,
                VariantName, bIncludeHidden, bParentSkipped, EntryActors);

            SpawnedActors.Append(NewActors);
            for (const TPair<FGuid, AActor*>& Pair : EntryActors)
            {
                IdToActor.Add(Pair.Key, Pair.Value);
                OutEntryToActor.Add(Pair.Key, Pair.Value);
            }

            // 计算子条目使用的世界变换与可见性（与 SpawnSingleEntry 内部规则一致）
            const FScenecapsEntry Entry = ApplyVariantToEntry(BaseEntry, VariantName);
            // UE 的 FTransform 组合语义：A*B = 先 A 后 B，因此局部变换必须写在父变换左侧
            const FTransform FinalWorld = Entry.RelativeTransform * ParentWorld;
            const bool bShouldSpawn = (Entry.bVisible || bIncludeHidden) && !bParentSkipped;

            for (const FScenecapsEntry& Child : Entries)
            {
                if (Child.ParentId == BaseEntry.EntryId)
                {
                    SpawnEntry(Child, FinalWorld, bParentSkipped || !bShouldSpawn);
                }
            }
        };

    for (const FScenecapsEntry& Entry : Entries)
    {
        if (Entry.ParentId == RootId)
        {
            SpawnEntry(Entry, WorldTransform, false);
        }
    }

    for (const FScenecapsEntry& Entry : Entries)
    {
        if (!Processed.Contains(Entry.EntryId))
        {
            SpawnEntry(Entry, WorldTransform, false);
        }
    }

    for (const FScenecapsEntry& Entry : Entries)
    {
        AActor** ChildPtr = IdToActor.Find(Entry.EntryId);
        AActor** ParentPtr = IdToActor.Find(Entry.ParentId);
        if (ChildPtr && ParentPtr && *ChildPtr && *ParentPtr && *ChildPtr != *ParentPtr)
        {
            (*ChildPtr)->AttachToActor(*ParentPtr, FAttachmentTransformRules::KeepWorldTransform);
        }
    }

    return SpawnedActors;
}

TArray<AActor*> UScenecapsAsset::SpawnSingleEntry(
    UWorld* World,
    UObject* WorldContextObject,
    const FScenecapsEntry& BaseEntry,
    const FTransform& ParentWorld,
    FName VariantName,
    bool bIncludeHidden,
    bool bParentSkipped,
    TMap<FGuid, AActor*>& OutEntryToActor)
{
    TArray<AActor*> SpawnedActors;
    if (!World) return SpawnedActors;

    // ★ 变体应用：所有下游都基于实际使用的 Entry
    const FScenecapsEntry Entry = ApplyVariantToEntry(BaseEntry, VariantName);

    // UE 的 FTransform 组合语义：A*B = 先 A 后 B，因此局部变换必须写在父变换左侧
    const FTransform FinalWorld = Entry.RelativeTransform * ParentWorld;
    const bool bShouldSpawn = (Entry.bVisible || bIncludeHidden) && !bParentSkipped;

    if (bShouldSpawn && !Entry.Asset.IsNull())
    {
        if (UObject* Loaded = Entry.Asset.LoadSynchronous())
        {
            IScenecapsEntryHandler* Handler =
                FScenecapsEntryRegistry::Get().FindHandlerForAsset(Loaded);

            if (Handler)
            {
                // 程序化条目一次生成多个实例；该函数内部已叠加条目相对变换与父级世界变换
                TArray<FTransform> InstanceTransforms;
                if (Entry.ProceduralParams.IsValid())
                {
                    InstanceTransforms = GenerateProceduralTransforms(BaseEntry, ParentWorld, VariantName);
                }
                if (InstanceTransforms.Num() == 0)
                {
                    InstanceTransforms.Add(FinalWorld);
                }

                AActor* WorldContextActor = Cast<AActor>(WorldContextObject);

                for (int32 InstanceIdx = 0; InstanceIdx < InstanceTransforms.Num(); ++InstanceIdx)
                {
                    FScenecapsSpawnContext Context;
                    Context.World = World;
                    Context.EntryId = BaseEntry.EntryId;
                    Context.Transform = InstanceTransforms[InstanceIdx];
                    Context.bIsPreview = false;
                    Context.bIncludeHidden = bIncludeHidden;

                    Context.DecalSize = Entry.DecalSize;
                    Context.bOverrideMobility = Entry.bOverrideMobility;
                    Context.Mobility = Entry.Mobility;
                    Context.bOverrideCollision = Entry.bOverrideCollision;
                    Context.CollisionEnabled = Entry.CollisionEnabled;
                    Context.bOverrideCastShadow = Entry.bOverrideCastShadow;
                    Context.bCastShadow = Entry.bCastShadow;

                    Context.MaterialOverride = Entry.MaterialOverride.LoadSynchronous();
                    Context.MaterialSlotIndex = Entry.MaterialSlotIndex;

                    Context.FloatParams = Entry.FloatParams;
                    Context.VectorParams = Entry.VectorParams;
                    Context.ColorParams = Entry.ColorParams;
                    Context.BoolParams = Entry.BoolParams;

                    if (AActor* Spawned = Handler->SpawnActor(Context, Loaded))
                    {
                        // 只把首个实例登记为条目的代表 Actor，用于父子挂接与插值映射
                        if (InstanceIdx == 0 && WorldContextActor && BaseEntry.ParentId == RootId)
                        {
                            Spawned->AttachToActor(
                                WorldContextActor,
                                FAttachmentTransformRules::KeepWorldTransform);
                        }

                        SpawnedActors.Add(Spawned);
                        if (InstanceIdx == 0)
                        {
                            OutEntryToActor.Add(BaseEntry.EntryId, Spawned);
                        }
                    }
                }
            }
        }
    }

    return SpawnedActors;
}

// ---- 新增：程序化生成 ----

TArray<FTransform> UScenecapsAsset::GenerateProceduralTransforms(
    const FScenecapsEntry& BaseEntry,
    const FTransform& WorldTransform,
    FName VariantName) const
{
    TArray<FTransform> Transforms;

    const FScenecapsEntry Entry = ApplyVariantToEntry(BaseEntry, VariantName);
    const FScenecapsProceduralParams& Params = Entry.ProceduralParams;

    if (!Params.IsValid())
    {
        return Transforms;
    }

    // 简化版实现：基于类型生成
    FRandomStream Stream(Params.Seed);
    const FBox& Bounds = Params.Bounds;
    const FVector Extent = Bounds.GetExtent();
    const FVector Center = Bounds.GetCenter();

    int32 Count = FMath::Max(1, FMath::RoundToInt(Extent.X * Extent.Y * 4.0f * Params.Density));

    switch (Params.Type)
    {
    case EScenecapsProceduralType::Grid:
    {
        float Spacing = FMath::Max(Params.GridSpacing, 1.0f);
        int32 NumX = FMath::Max(1, FMath::RoundToInt(Extent.X * 2 / Spacing));
        int32 NumY = FMath::Max(1, FMath::RoundToInt(Extent.Y * 2 / Spacing));

        for (int32 x = 0; x < NumX; ++x)
        {
            for (int32 y = 0; y < NumY; ++y)
            {
                FVector LocalPos(
                    Center.X - Extent.X + (x + 0.5f) * Spacing,
                    Center.Y - Extent.Y + (y + 0.5f) * Spacing,
                    Center.Z
                );
                FTransform LocalTransform(LocalPos);
                Transforms.Add(LocalTransform * Entry.RelativeTransform * WorldTransform);
            }
        }
        break;
    }

    case EScenecapsProceduralType::PoissonDisk:
    {
        // 简化的 Poisson Disk（Bridson 算法）
        float MinDist = FMath::Max(Params.MinDistance, 1.0f);
        float CellSize = MinDist / FMath::Sqrt(2.0f);
        int32 GridW = FMath::Max(1, FMath::CeilToInt(Extent.X * 2 / CellSize));
        int32 GridH = FMath::Max(1, FMath::CeilToInt(Extent.Y * 2 / CellSize));

        TArray<FVector2D> Grid;
        Grid.SetNumZeroed(GridW * GridH);

        TArray<FVector2D> ActiveList;
        FVector2D First(
            Center.X + Stream.FRandRange(-Extent.X, Extent.X),
            Center.Y + Stream.FRandRange(-Extent.Y, Extent.Y)
        );
        ActiveList.Add(First);
        int32 GridX = FMath::FloorToInt((First.X - (Center.X - Extent.X)) / CellSize);
        int32 GridY = FMath::FloorToInt((First.Y - (Center.Y - Extent.Y)) / CellSize);
        if (GridX >= 0 && GridX < GridW && GridY >= 0 && GridY < GridH)
            Grid[GridY * GridW + GridX] = First;

        while (ActiveList.Num() > 0 && Transforms.Num() < Count)
        {
            int32 Idx = Stream.RandRange(0, ActiveList.Num() - 1);
            FVector2D Sample = ActiveList[Idx];
            bool Found = false;

            for (int32 i = 0; i < 30; ++i)
            {
                float Angle = Stream.FRandRange(0, 2 * PI);
                float Dist = Stream.FRandRange(MinDist, 2 * MinDist);
                FVector2D Candidate = Sample + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Dist;

                int32 Gx = FMath::FloorToInt((Candidate.X - (Center.X - Extent.X)) / CellSize);
                int32 Gy = FMath::FloorToInt((Candidate.Y - (Center.Y - Extent.Y)) / CellSize);

                if (Gx < 0 || Gx >= GridW || Gy < 0 || Gy >= GridH)
                    continue;

                bool TooClose = false;
                for (int32 dx = -1; dx <= 1 && !TooClose; ++dx)
                {
                    for (int32 dy = -1; dy <= 1; ++dy)
                    {
                        int32 Nx = Gx + dx, Ny = Gy + dy;
                        if (Nx >= 0 && Nx < GridW && Ny >= 0 && Ny < GridH)
                        {
                            FVector2D Other = Grid[Ny * GridW + Nx];
                            if (!Other.IsZero() && (Candidate - Other).Size() < MinDist)
                            {
                                TooClose = true;
                                break;
                            }
                        }
                    }
                }

                if (!TooClose)
                {
                    ActiveList.Add(Candidate);
                    Grid[Gy * GridW + Gx] = Candidate;
                    FVector LocalPos(Candidate.X, Candidate.Y, Center.Z);
                    FTransform LocalTransform(LocalPos);
                    Transforms.Add(LocalTransform * Entry.RelativeTransform * WorldTransform);
                    Found = true;
                    break;
                }
            }

            if (!Found)
            {
                ActiveList.RemoveAtSwap(Idx);
            }
        }
        break;
    }

    case EScenecapsProceduralType::NoiseCluster:
    {
        // 简化的噪声聚类
        for (int32 i = 0; i < Count; ++i)
        {
            float Angle = Stream.FRandRange(0, 2 * PI);
            float Radius = Stream.FRandRange(0, Params.ClusterRadius);
            FVector2D Offset = FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;

            // 叠加噪声
            float NoiseX = FMath::PerlinNoise2D(FVector2D(
                (Center.X + Offset.X) * Params.NoiseScale,
                (Center.Y + Offset.Y) * Params.NoiseScale)) * Params.ClusterRadius * 0.5f;
            float NoiseY = FMath::PerlinNoise2D(FVector2D(
                (Center.X + Offset.X) * Params.NoiseScale + 1000,
                (Center.Y + Offset.Y) * Params.NoiseScale + 1000)) * Params.ClusterRadius * 0.5f;

            FVector LocalPos(
                Center.X + Offset.X + NoiseX,
                Center.Y + Offset.Y + NoiseY,
                Center.Z
            );
            FTransform LocalTransform(LocalPos);
            Transforms.Add(LocalTransform * Entry.RelativeTransform * WorldTransform);
        }
        break;
    }

    case EScenecapsProceduralType::Radial:
    {
        float AngleStep = 2 * PI / FMath::Max(1, Params.RadialSegments);
        int32 PerSegment = FMath::Max(1, Count / FMath::Max(1, Params.RadialSegments));

        for (int32 seg = 0; seg < Params.RadialSegments; ++seg)
        {
            for (int32 i = 0; i < PerSegment && Transforms.Num() < Count; ++i)
            {
                float Radius = Stream.FRandRange(Params.RadialMinRadius, Params.RadialMaxRadius);
                float Angle = seg * AngleStep + Stream.FRandRange(-AngleStep * 0.5f, AngleStep * 0.5f);
                FVector LocalPos(
                    Center.X + FMath::Cos(Angle) * Radius,
                    Center.Y + FMath::Sin(Angle) * Radius,
                    Center.Z
                );
                FTransform LocalTransform(LocalPos);
                Transforms.Add(LocalTransform * Entry.RelativeTransform * WorldTransform);
            }
        }
        break;
    }

    default:
        break;
    }

    // 应用随机化：缩放、旋转、抖动
    for (FTransform& T : Transforms)
    {
        // 缩放
        FVector Scale(
            Stream.FRandRange(Params.MinScale.X, Params.MaxScale.X),
            Stream.FRandRange(Params.MinScale.Y, Params.MaxScale.Y),
            Stream.FRandRange(Params.MinScale.Z, Params.MaxScale.Z)
        );
        T.SetScale3D(T.GetScale3D() * Scale);

        // 旋转
        FRotator RotOffset(
            Stream.FRandRange(-Params.MaxRotationOffset.Pitch, Params.MaxRotationOffset.Pitch),
            Stream.FRandRange(-Params.MaxRotationOffset.Yaw, Params.MaxRotationOffset.Yaw),
            Stream.FRandRange(-Params.MaxRotationOffset.Roll, Params.MaxRotationOffset.Roll)
        );
        T.SetRotation((T.GetRotation() * RotOffset.Quaternion()).GetNormalized());

        // 位置抖动
        T.AddToTranslation(FVector(
            Stream.FRandRange(-Params.LocationJitter.X, Params.LocationJitter.X),
            Stream.FRandRange(-Params.LocationJitter.Y, Params.LocationJitter.Y),
            Stream.FRandRange(-Params.LocationJitter.Z, Params.LocationJitter.Z)
        ));
    }

    return Transforms;
}



// ================================================================
// ISM/HISM Batch Spawn
// ================================================================
// ISM/HISM Batch Spawn (UE 5.8 compatible)
// ================================================================

static void SetupISMForLumen(UInstancedStaticMeshComponent* ISM, const FScenecapsSpawnContext& Context = FScenecapsSpawnContext())
{
    if (!ISM || !ISM->GetStaticMesh()) return;

    // Lumen 关键设置
    ISM->SetAffectDistanceFieldLighting(true);        // 参与距离场光照（Lumen Surface Cache）
    ISM->SetAffectDynamicIndirectLighting(true);      // 参与动态间接光照
    ISM->SetCastShadow(true);                          // 投射阴影
    ISM->SetLightingChannels(true, false, false);     // Static Lighting 通道 (Channel 0 for default lights)

    // 碰撞/导航 - 从 Context 读取，缺省保持硬编码值
    ECollisionEnabled::Type CollisionEnabled = Context.bOverrideCollision
        ? Context.CollisionEnabled.GetValue()
        : ECollisionEnabled::QueryAndPhysics;
    ISM->SetCollisionEnabled(CollisionEnabled);
    ISM->SetGenerateOverlapEvents(false);
    ISM->SetCanEverAffectNavigation(false);
    ISM->bHasPerInstanceHitProxies = false;

    // Per-instance custom data 的槽位数量由调用方按条目实际数据设置，此处不再写死
}

static void SetupHISMForLumen(UHierarchicalInstancedStaticMeshComponent* HISM, const FScenecapsSpawnContext& Context = FScenecapsSpawnContext())
{
    if (!HISM || !HISM->GetStaticMesh()) return;

    HISM->SetAffectDistanceFieldLighting(true);
    HISM->SetAffectDynamicIndirectLighting(true);
    HISM->SetCastShadow(true);
    HISM->SetLightingChannels(true, false, false);

    ECollisionEnabled::Type CollisionEnabled = Context.bOverrideCollision
        ? Context.CollisionEnabled.GetValue()
        : ECollisionEnabled::QueryAndPhysics;
    HISM->SetCollisionEnabled(CollisionEnabled);
    HISM->SetGenerateOverlapEvents(false);
    HISM->SetCanEverAffectNavigation(false);
    HISM->bHasPerInstanceHitProxies = false;

    // HISM 特有：LOD/剔除
    // HISM->SetEnableAutoLODs(true); // API changed in UE 5.x
    HISM->bEnableDensityScaling = true;
}

UInstancedStaticMeshComponent* UScenecapsAsset::SpawnCollectionAsISM(UObject* WorldContextObject, const FTransform& WorldTransform, FName VariantName)
{
    UWorld* World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)
        : nullptr;
    if (!World) return nullptr;

    // 1. 按 StaticMesh 分组收集变换
    TMap<UStaticMesh*, TArray<FTransform>> MeshToTransforms;
    TMap<UStaticMesh*, TArray<FScenecapsSpawnContext>> MeshToContexts;

    TMap<FGuid, AActor*> DummyMap;
    TArray<AActor*> TempActors = this->SpawnCollectionEx(WorldContextObject, WorldTransform, false, VariantName, DummyMap);

    for (AActor* Actor : TempActors)
    {
        if (!IsValid(Actor)) continue;

        TArray<UStaticMeshComponent*> MeshComps;
        Actor->GetComponents<UStaticMeshComponent>(MeshComps);

        for (UStaticMeshComponent* MeshComp : MeshComps)
        {
            if (UStaticMesh* Mesh = MeshComp->GetStaticMesh())
            {
                FTransform InstanceTransform = MeshComp->GetComponentTransform();
                MeshToTransforms.FindOrAdd(Mesh).Add(InstanceTransform);

                FScenecapsSpawnContext Context;
                Context.Transform = InstanceTransform;
                Context.MaterialOverride = MeshComp->GetMaterial(0);
                Context.CustomPrimitiveData = MeshComp->GetCustomPrimitiveData().Data;
                MeshToContexts.FindOrAdd(Mesh).Add(Context);
            }
        }

        Actor->Destroy();
    }

if (MeshToTransforms.Num() == 0) return nullptr;

    // 2. 创建容器 Actor
    AActor* ContainerActor = World->SpawnActor<AActor>();
    if (!ContainerActor) return nullptr;
#if WITH_EDITOR
    ContainerActor->SetActorLabel(FString::Printf(TEXT("ScenecapsISMContainer_%s"), *GetName()));
#endif

    // 关联到场景 Actor，使变体过渡能定位到批量实例容器
    if (AScenecapsActor* SceneActor = Cast<AScenecapsActor>(WorldContextObject))
    {
        SceneActor->SetISMContainerActor(ContainerActor);
    }

    // 添加运行时管理组件
    UScenecapsISMComponent* Manager = Cast<UScenecapsISMComponent>(ContainerActor->AddComponentByClass(UScenecapsISMComponent::StaticClass(), false, FTransform::Identity, false));

    USceneComponent* Root = ContainerActor->GetRootComponent();
    if (!Root)
    {
        Root = NewObject<USceneComponent>(ContainerActor, TEXT("ISMRoot"));
        ContainerActor->SetRootComponent(Root);
    }

    UInstancedStaticMeshComponent* FirstISM = nullptr;

    // 3. 为每个唯一 Mesh 创建 ISM
    for (auto& Pair : MeshToTransforms)
    {
        UStaticMesh* Mesh = Pair.Key;
        const TArray<FTransform>& Transforms = Pair.Value;
        const TArray<FScenecapsSpawnContext>* Contexts = MeshToContexts.Find(Mesh);

        UInstancedStaticMeshComponent* ISM = NewObject<UInstancedStaticMeshComponent>(ContainerActor);
        ISM->SetStaticMesh(Mesh);
        ISM->RegisterComponentWithWorld(World);
        ISM->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);

        // 预留引擎上限的槽位，变体过渡可直接写入任意插值参数而无需重分配实例数据
        ISM->SetNumCustomDataFloats(36);

        // 添加实例、还原 CustomPrimitiveData，并建立条目 -> 实例绑定供变体过渡使用
        for (int32 i = 0; i < Transforms.Num(); ++i)
        {
            ISM->AddInstance(Transforms[i], true);

            if (Contexts && Contexts->IsValidIndex(i))
            {
                const FScenecapsSpawnContext& Ctx = (*Contexts)[i];
                const TArray<float>& Data = Ctx.CustomPrimitiveData;
                for (int32 c = 0; c < Data.Num() && c < ISM->NumCustomDataFloats; ++c)
                {
                    ISM->SetCustomDataValue(i, c, Data[c], true);
                }

                if (Manager && Ctx.EntryId.IsValid())
                {
                    FTransform BaseRelative = FTransform::Identity;
                    if (const FScenecapsEntry* Source = Entries.FindByPredicate(
                        [&](const FScenecapsEntry& E) { return E.EntryId == Ctx.EntryId; }))
                    {
                        BaseRelative = ApplyVariantToEntry(*Source, VariantName).RelativeTransform;
                    }
                    Manager->RegisterEntryInstance(Ctx.EntryId, ISM, i, Transforms[i], BaseRelative, Data);
                }
            }
        }

        // 使用第一个 Context（如果有）配置 ISM 级别的设置
        const FScenecapsSpawnContext* FirstCtx = (Contexts && Contexts->Num() > 0) ? &(*Contexts)[0] : nullptr;
        SetupISMForLumen(ISM, FirstCtx ? *FirstCtx : FScenecapsSpawnContext());

        if (!FirstISM) FirstISM = ISM;
    }

    // 注册容器 Actor 到管理组件（在所有 ISM 创建之后）
    if (Manager)
    {
        Manager->RegisterContainerActor(ContainerActor);
    }

    return FirstISM;
}

UHierarchicalInstancedStaticMeshComponent* UScenecapsAsset::SpawnCollectionAsHISM(UObject* WorldContextObject, const FTransform& WorldTransform, FName VariantName, int32 NumLODs, float LODScreenSize)
{
    UWorld* World = GEngine
        ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull)
        : nullptr;
    if (!World) return nullptr;

    TMap<UStaticMesh*, TArray<FTransform>> MeshToTransforms;
    TMap<UStaticMesh*, TArray<FScenecapsSpawnContext>> MeshToContexts;

    TMap<FGuid, AActor*> DummyMap;
    TArray<AActor*> TempActors = this->SpawnCollectionEx(WorldContextObject, WorldTransform, false, VariantName, DummyMap);

    for (AActor* Actor : TempActors)
    {
        if (!IsValid(Actor)) continue;

        TArray<UStaticMeshComponent*> MeshComps;
        Actor->GetComponents<UStaticMeshComponent>(MeshComps);

        for (UStaticMeshComponent* MeshComp : MeshComps)
        {
            if (UStaticMesh* Mesh = MeshComp->GetStaticMesh())
            {
                FTransform InstanceTransform = MeshComp->GetComponentTransform();
                MeshToTransforms.FindOrAdd(Mesh).Add(InstanceTransform);

                FScenecapsSpawnContext Context;
                Context.Transform = InstanceTransform;
                Context.MaterialOverride = MeshComp->GetMaterial(0);
                Context.CustomPrimitiveData = MeshComp->GetCustomPrimitiveData().Data;
                MeshToContexts.FindOrAdd(Mesh).Add(Context);
            }
        }

        Actor->Destroy();
    }

if (MeshToTransforms.Num() == 0) return nullptr;

AActor* ContainerActor = World->SpawnActor<AActor>();
    if (!ContainerActor) return nullptr;
#if WITH_EDITOR
    ContainerActor->SetActorLabel(FString::Printf(TEXT("ScenecapsHISMContainer_%s"), *GetName()));
#endif

    // 关联到场景 Actor，使变体过渡能定位到批量实例容器
    if (AScenecapsActor* SceneActor = Cast<AScenecapsActor>(WorldContextObject))
    {
        SceneActor->SetISMContainerActor(ContainerActor);
    }

    // 添加运行时管理组件
    UScenecapsISMComponent* Manager = Cast<UScenecapsISMComponent>(ContainerActor->AddComponentByClass(UScenecapsISMComponent::StaticClass(), false, FTransform::Identity, false));

    USceneComponent* Root = ContainerActor->GetRootComponent();
    if (!Root)
    {
        Root = NewObject<USceneComponent>(ContainerActor, TEXT("HISMRoot"));
        ContainerActor->SetRootComponent(Root);
    }

    UHierarchicalInstancedStaticMeshComponent* FirstHISM = nullptr;

    for (auto& Pair : MeshToTransforms)
    {
        UStaticMesh* Mesh = Pair.Key;
        const TArray<FTransform>& Transforms = Pair.Value;
        const TArray<FScenecapsSpawnContext>* Contexts = MeshToContexts.Find(Mesh);

        UHierarchicalInstancedStaticMeshComponent* HISM = NewObject<UHierarchicalInstancedStaticMeshComponent>(ContainerActor);
        HISM->SetStaticMesh(Mesh);
        HISM->RegisterComponentWithWorld(World);
        HISM->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);

        // UE 5.8 的 HISM 没有组件级 SetNumLODs / SetLODScreenSize；LOD 本身仍由 StaticMesh 的 LOD 组决定。
        // 这里把参数映射为引擎真实存在的剔除距离 / LOD 距离缩放（ISM 公开 API，HISM 继承）：
        //  - NumLODs 越大 => 代表越粗糙的远景 HLOD：剔除距离越远（每级约 100 m），LOD 切换越早。
        //  - LODScreenSize 为切换屏幕尺寸阈值 (0,1]。引擎内部屏幕尺寸缩放 = 1 / InstanceLODDistanceScale，
        //    较小的 InstanceLODDistanceScale 会让阈值变大、切换提前，因此直接用作 LODDistanceScale。
        const int32 ClampedLODCount = FMath::Clamp(NumLODs, 1, 32);
        const float ClampedScreenSize = FMath::Clamp(LODScreenSize, 0.01f, 1.0f);

        // 结束剔除距离：每级约 100 m；起始距离为 80%，形成淡出过渡带
        const int32 EndCullDistance = ClampedLODCount * 10000;
        const int32 StartCullDistance = FMath::RoundToInt(EndCullDistance * 0.8f);
        HISM->SetCullDistances(StartCullDistance, EndCullDistance);

        // NumLODs 越大 => scale 越小 => 越早切到粗 LOD
        const float LODDistanceScale = FMath::Clamp(
            ClampedScreenSize * (3.0f / static_cast<float>(ClampedLODCount)), 0.05f, 10.0f);
        HISM->SetLODDistanceScale(LODDistanceScale);

        // 预留引擎上限的槽位，变体过渡可直接写入任意插值参数
        HISM->SetNumCustomDataFloats(36);

        for (int32 i = 0; i < Transforms.Num(); ++i)
        {
            HISM->AddInstance(Transforms[i], true);

            if (Contexts && Contexts->IsValidIndex(i))
            {
                const FScenecapsSpawnContext& Ctx = (*Contexts)[i];
                const TArray<float>& Data = Ctx.CustomPrimitiveData;
                for (int32 c = 0; c < Data.Num() && c < HISM->NumCustomDataFloats; ++c)
                {
                    HISM->SetCustomDataValue(i, c, Data[c], true);
                }

                if (Manager && Ctx.EntryId.IsValid())
                {
                    FTransform BaseRelative = FTransform::Identity;
                    if (const FScenecapsEntry* Source = Entries.FindByPredicate(
                        [&](const FScenecapsEntry& E) { return E.EntryId == Ctx.EntryId; }))
                    {
                        BaseRelative = ApplyVariantToEntry(*Source, VariantName).RelativeTransform;
                    }
                    Manager->RegisterEntryInstance(Ctx.EntryId, HISM, i, Transforms[i], BaseRelative, Data);
                }
            }
        }

        // 使用第一个 Context（如果有）配置 HISM 级别的设置
        const FScenecapsSpawnContext* FirstCtx = (Contexts && Contexts->Num() > 0) ? &(*Contexts)[0] : nullptr;
        SetupHISMForLumen(HISM, FirstCtx ? *FirstCtx : FScenecapsSpawnContext());

        // 强制重建 HISM 层级树（用于视锥剔除和 LOD 选择）
        HISM->BuildTreeIfOutdated(true, false);

        if (!FirstHISM) FirstHISM = HISM;
    }

    // 注册容器 Actor 到管理组件（在所有 HISM 创建之后）
    if (Manager)
    {
        Manager->RegisterContainerActor(ContainerActor);
    }

    return FirstHISM;
}











// ---- Modifier System ----

UScenecapsModifierManager* UScenecapsAsset::GetOrCreateModifierManager()
{
    if (!ModifierManager)
    {
        ModifierManager = NewObject<UScenecapsModifierManager>(this);
    }
    return ModifierManager;
}

void UScenecapsAsset::ApplyModifiers(EScenecapsModifierPhase Phase, FName VariantName, FGuid EntryId)
{
    if (UScenecapsModifierManager* Mgr = GetOrCreateModifierManager())
    {
        Mgr->ExecuteModifiers(this, Phase, VariantName, EntryId, nullptr);
    }
}

void UScenecapsAsset::ApplyModifiersToActor(AActor* Actor, FName VariantName)
{
    if (!Actor) return;
    if (UScenecapsModifierManager* Mgr = GetOrCreateModifierManager())
    {
        Mgr->ExecuteModifiersOnActor(Actor, this, VariantName);
    }
}










