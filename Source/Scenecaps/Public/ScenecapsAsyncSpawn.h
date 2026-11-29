// Plugins/Scenecaps/Source/Scenecaps/Public/ScenecapsAsyncSpawn.h

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "TimerManager.h"
#include "ScenecapsAsyncSpawn.generated.h"

class UScenecapsAsset;
class AActor;

/**
 * 分帧生成完成事件。
 * bCompleted=false 表示被取消或世界/资产失效；SpawnedCount 为仍有效的 Actor 数量。
 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
    FOnScenecapsAsyncSpawnCompleted, bool, bCompleted, int32, SpawnedCount);

/** 单个条目的生成计划：父条目一定排在子条目之前。 */
struct FScenecapsAsyncSpawnTask
{
    int32 EntryIndex = INDEX_NONE;
    // 多帧期间资产条目可能被删除/重排，按 EntryId 重新查找，而非依赖易失效的数组下标
    FGuid EntryId;
    FTransform ParentWorld = FTransform::Identity;
    bool bParentSkipped = false;
};

/**
 * 分帧 / 异步生成子系统：每个世界自动创建一个实例。
 * 复用 UScenecapsAsset::SpawnSingleEntry 逐条生成，父子挂接由本子系统按映射自行维护。
 */
UCLASS(BlueprintType)
class SCENECAPS_API UScenecapsAsyncSpawnSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    // ~ UWorldSubsystem
    virtual void Deinitialize() override;

protected:
    // 编辑器 / 预览世界也允许分帧生成（UE 默认不创建预览世界的 WorldSubsystem）
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override { return true; }

public:
    /** 启动分帧生成；已有生成在进行中或参数无效时返回 false。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Async Spawn",
        meta = (WorldContext = "WorldContextObject"))
    bool BeginAsyncSpawn(UObject* WorldContextObject,
        UScenecapsAsset* Asset,
        const FTransform& WorldTransform,
        FName VariantName,
        int32 EntriesPerFrame);

    /** 取消生成（停止后续条目，已生成的 Actor 保留）。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Async Spawn")
    void CancelAsyncSpawn();

    UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Scenecaps|Async Spawn")
    bool IsSpawnInProgress() const { return bIsRunning; }

    /** 生成完成或被中止时广播。 */
    UPROPERTY(BlueprintAssignable, Category = "Scenecaps|Async Spawn")
    FOnScenecapsAsyncSpawnCompleted OnAsyncSpawnCompleted;

private:
    /** 由 TimerManager 的 SetTimerForNextTick 每帧调度，处理 EntriesPerFrame 个条目并调度下一帧。 */
    void ProcessBatch();

    /** 结束并广播；bCompleted=false 表示取消 / 中止。 */
    void Finish(bool bCompleted);

    bool bIsRunning = false;
    int32 EntriesPerFrame = 1;
    int32 NextTaskIndex = 0;
    // 代次令牌：取消 / 重新生成后递增，使上一轮已排队的 ProcessBatch 回调自行失效
    uint32 Generation = 0;

    TWeakObjectPtr<UScenecapsAsset> WeakAsset;
    TWeakObjectPtr<AActor> WeakWorldContextActor;
    FName SpawnVariantName = NAME_None;

    TArray<FScenecapsAsyncSpawnTask> Tasks;
    TMap<FGuid, AActor*> EntryToActor;
    TArray<TWeakObjectPtr<AActor>> SpawnedActors;
};
