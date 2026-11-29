// Plugins/Scenecaps/Source/ScenecapsEditor/Public/ScenecapsPythonLibrary.h

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ScenecapsPythonLibrary.generated.h"

class AActor;
class UScenecapsAsset;

/**
 * Scenecaps 的编辑器 Python 暴露层。
 * UFUNCTION(BlueprintCallable) 会被 PythonScriptPlugin 自动包装为
 * unreal.ScenecapsPythonLibrary.xxx(...)。
 */
UCLASS()
class SCENECAPSEDITOR_API UScenecapsPythonLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** 在指定包路径下创建并保存一个场景集合资产。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python")
    static UScenecapsAsset* CreateSceneCollectionAsset(const FString& PackagePath, const FString& AssetName);

    /** 在指定世界中生成普通 Actor 集合。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python", meta = (WorldContext = "WorldContextObject"))
    static TArray<AActor*> SpawnCollection(UObject* WorldContextObject, UScenecapsAsset* Asset, const FTransform& WorldTransform, FName VariantName = NAME_None);

    /** 生成 ISM 批量实例，返回承载 ISM 组件的容器 Actor。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python", meta = (WorldContext = "WorldContextObject"))
    static TArray<AActor*> SpawnCollectionAsISM(UObject* WorldContextObject, UScenecapsAsset* Asset, const FTransform& WorldTransform, FName VariantName = NAME_None);

    /** 向资产添加一个条目，条目资产以软引用保存。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python")
    static bool AddEntryFromAsset(UScenecapsAsset* Asset, UObject* EntryAsset, const FTransform& RelativeTransform, FGuid ParentId = FGuid(), FName DisplayName = NAME_None);

    /** 添加一个场景变体（NAME_None 保留给 Base，不能用作变体名）。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python")
    static bool AddVariant(UScenecapsAsset* Asset, FName VariantName, FName ParentVariant = NAME_None, const FString& Description = FString());

    /** 保存已加载的资产。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python")
    static bool SaveAsset(UScenecapsAsset* Asset);

    /** 获取资产中的变体名列表。 */
    UFUNCTION(BlueprintCallable, Category = "Scenecaps|Python")
    static TArray<FName> GetVariantNames(UScenecapsAsset* Asset);
};
