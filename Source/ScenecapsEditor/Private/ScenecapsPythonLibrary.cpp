// Plugins/Scenecaps/Source/ScenecapsEditor/Private/ScenecapsPythonLibrary.cpp

#include "ScenecapsPythonLibrary.h"

#include "ScenecapsAsset.h"
#include "ScenecapsModule.h"
#include "ScenecapsTypes.h"

#include "AssetToolsModule.h"
#include "EditorAssetLibrary.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"

UScenecapsAsset* UScenecapsPythonLibrary::CreateSceneCollectionAsset(const FString& PackagePath, const FString& AssetName)
{
    if (PackagePath.IsEmpty() || AssetName.IsEmpty())
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] CreateSceneCollectionAsset: 包路径或资产名为空"));
        return nullptr;
    }

    if (!FPackageName::IsValidLongPackageName(PackagePath))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] CreateSceneCollectionAsset: 非法包路径 %s"), *PackagePath);
        return nullptr;
    }

    FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
    UObject* NewAsset = AssetToolsModule.Get().CreateAsset(AssetName, PackagePath, UScenecapsAsset::StaticClass(), nullptr);
    if (!IsValid(NewAsset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] CreateSceneCollectionAsset: 创建失败 %s/%s"), *PackagePath, *AssetName);
        return nullptr;
    }

    UScenecapsAsset* Collection = Cast<UScenecapsAsset>(NewAsset);
    if (!SaveAsset(Collection))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] CreateSceneCollectionAsset: 资产已创建但保存失败 %s/%s"), *PackagePath, *AssetName);
    }
    return Collection;
}

TArray<AActor*> UScenecapsPythonLibrary::SpawnCollection(UObject* WorldContextObject, UScenecapsAsset* Asset, const FTransform& WorldTransform, FName VariantName)
{
    TArray<AActor*> Result;
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollection: 资产无效"));
        return Result;
    }
    if (WorldContextObject == nullptr)
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollection: WorldContextObject 无效"));
        return Result;
    }

    return Asset->SpawnCollection(WorldContextObject, WorldTransform, false, VariantName);
}

TArray<AActor*> UScenecapsPythonLibrary::SpawnCollectionAsISM(UObject* WorldContextObject, UScenecapsAsset* Asset, const FTransform& WorldTransform, FName VariantName)
{
    TArray<AActor*> Result;
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollectionAsISM: 资产无效"));
        return Result;
    }
    if (WorldContextObject == nullptr)
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollectionAsISM: WorldContextObject 无效"));
        return Result;
    }

    UInstancedStaticMeshComponent* ISM = Asset->SpawnCollectionAsISM(WorldContextObject, WorldTransform, VariantName);
    if (!IsValid(ISM))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollectionAsISM: 没有可用的静态网格实例"));
        return Result;
    }

    // 底层 API 只返回第一个 ISM 组件，这里改返回其所属容器 Actor
    if (AActor* ContainerActor = ISM->GetOwner())
    {
        Result.Add(ContainerActor);
    }
    else
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SpawnCollectionAsISM: ISM 组件没有 Owner"));
    }
    return Result;
}

bool UScenecapsPythonLibrary::AddEntryFromAsset(UScenecapsAsset* Asset, UObject* EntryAsset, const FTransform& RelativeTransform, FGuid ParentId, FName DisplayName)
{
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] AddEntryFromAsset: 资产无效"));
        return false;
    }
    if (!IsValid(EntryAsset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] AddEntryFromAsset: 条目资产无效"));
        return false;
    }

    FScenecapsEntry Entry;
    Entry.EntryId = FGuid::NewGuid();
    Entry.Asset = FSoftObjectPath(EntryAsset);
    // 未提供有效父级时挂到资产根节点，避免条目脱离层级树
    Entry.ParentId = ParentId.IsValid() ? ParentId : Asset->RootId;
    Entry.RelativeTransform = RelativeTransform;
    Entry.DisplayName = DisplayName.ToString();

    Asset->Entries.Add(Entry);
    Asset->MarkPackageDirty();
    return true;
}

bool UScenecapsPythonLibrary::AddVariant(UScenecapsAsset* Asset, FName VariantName, FName ParentVariant, const FString& Description)
{
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] AddVariant: 资产无效"));
        return false;
    }
    if (VariantName.IsNone())
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] AddVariant: NAME_None 保留给 Base，不能使用"));
        return false;
    }

    for (const FScenecapsVariant& Existing : Asset->Variants)
    {
        if (Existing.Name == VariantName)
        {
            UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] AddVariant: 变体 %s 已存在"), *VariantName.ToString());
            return false;
        }
    }

    FScenecapsVariant Variant;
    Variant.Name = VariantName;
    Variant.Description = FText::FromString(Description);

    // ParentVariant 由另一处改动加入 FScenecapsVariant；用反射赋值可兼容字段尚未存在的版本。
    if (FProperty* Prop = FScenecapsVariant::StaticStruct()->FindPropertyByName(FName(TEXT("ParentVariant"))))
    {
        if (FNameProperty* NameProp = CastField<FNameProperty>(Prop))
        {
            NameProp->SetPropertyValue_InContainer(&Variant, ParentVariant);
        }
    }

    Asset->Variants.Add(Variant);
    Asset->MarkPackageDirty();
    return true;
}

bool UScenecapsPythonLibrary::SaveAsset(UScenecapsAsset* Asset)
{
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SaveAsset: 资产无效"));
        return false;
    }

    if (!UEditorAssetLibrary::SaveLoadedAsset(Asset, false))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] SaveAsset: 保存失败 %s"), *Asset->GetPathName());
        return false;
    }
    return true;
}

TArray<FName> UScenecapsPythonLibrary::GetVariantNames(UScenecapsAsset* Asset)
{
    TArray<FName> Result;
    if (!IsValid(Asset))
    {
        UE_LOG(LogScenecaps, Warning, TEXT("[ScenecapsPython] GetVariantNames: 资产无效"));
        return Result;
    }

    return Asset->GetVariantNames();
}
