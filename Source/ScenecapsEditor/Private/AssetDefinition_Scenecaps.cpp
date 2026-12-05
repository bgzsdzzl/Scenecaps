
#include "AssetDefinition_Scenecaps.h"
#include "ScenecapsEditorToolkit.h"
#include "SDetailsDiff.h"
#include "Misc/PackageName.h"
#include "Styling/SlateStyleRegistry.h"

const FSlateBrush* UAssetDefinition_Scenecaps::GetIconBrush(const FAssetData&, const FName) const
{
    if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle(FName(TEXT("ScenecapsStyle"))))
    {
        return Style->GetBrush(TEXT("ClassIcon.ScenecapsAsset"));
    }
    return nullptr;
}

const FSlateBrush* UAssetDefinition_Scenecaps::GetThumbnailBrush(const FAssetData&, const FName) const
{
    if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle(FName(TEXT("ScenecapsStyle"))))
    {
        return Style->GetBrush(TEXT("ClassThumbnail.ScenecapsAsset"));
    }
    return nullptr;
}

EAssetCommandResult UAssetDefinition_Scenecaps::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
    TArray<UObject*> LoadedObjects = OpenArgs.LoadObjects<UObject>();
    for (UObject* Obj : LoadedObjects)
    {
        if (!Cast<UScenecapsAsset>(Obj)) continue;
        TSharedRef<FScenecapsEditorToolkit> Toolkit = MakeShareable(new FScenecapsEditorToolkit());
        Toolkit->InitEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Obj);
    }
    return EAssetCommandResult::Handled;
}

EAssetCommandResult UAssetDefinition_Scenecaps::PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const
{
    const UScenecapsAsset* OldAsset = Cast<UScenecapsAsset>(DiffArgs.OldAsset);
    const UScenecapsAsset* NewAsset = Cast<UScenecapsAsset>(DiffArgs.NewAsset);

    // 任一侧传入了非 Scenecaps 资产（或两侧都为空）时交给引擎默认流程处理
    if ((DiffArgs.OldAsset && !OldAsset) || (DiffArgs.NewAsset && !NewAsset) || (!OldAsset && !NewAsset))
    {
        return EAssetCommandResult::Unhandled;
    }

    // 使用引擎自带的 Details Diff 做属性级结构化对比；右侧为本地资产时允许 Choose Left/Right 合并
    const TSharedRef<SDetailsDiff> DetailsDiff = SDetailsDiff::CreateDiffWindow(
        OldAsset,
        NewAsset,
        DiffArgs.OldRevision,
        DiffArgs.NewRevision,
        UScenecapsAsset::StaticClass());

    if (NewAsset && !FPackageName::IsTempPackage(NewAsset->GetPackage()->GetName()))
    {
        DetailsDiff->SetOutputObject(const_cast<UScenecapsAsset*>(NewAsset));
    }

    return EAssetCommandResult::Handled;
}