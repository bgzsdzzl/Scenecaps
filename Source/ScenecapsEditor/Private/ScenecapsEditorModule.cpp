// Plugins/Scenecaps/Source/ScenecapsEditor/Private/ScenecapsEditorModule.cpp
#include "ScenecapsEditorModule.h"

#include "ScenecapsActorFactory.h"
#include "ScenecapsFactory.h"
#include "AssetDefinition_Scenecaps.h"
#include "ScenecapsAsset.h"
#include "ScenecapsActor.h"
#include "ScenecapsEditorCommands.h"
#include "ScenecapsEditorToolkit.h"
#include "ScenecapsLocalization.h"
#include "ScenecapsModule.h"
#include "ScenecapsAssetCategories.h"
#include "ScenecapsOnboarding.h"
#include "ScenecapsViewportConfig.h"
#include "AssetDefinitionRegistry.h"
#include "Subsystems/PlacementSubsystem.h"
#include "Factories/AssetFactoryInterface.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Brushes/SlateImageBrush.h"

#include "Widgets/SWindow.h"
#include "Widgets/Docking/SDockTab.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ContentBrowserMenuContexts.h"
#include "ToolMenus.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "ScenecapsEditorModule"

namespace
{
    // 标记引导页 Tab 是否已注册（无查询 API，用文件级状态代替）
    bool GBOnboardingTabRegistered = false;
}

void FScenecapsEditorModule::StartupModule()
{
    (void)UScenecapsActorFactory::StaticClass();
    (void)UScenecapsFactory::StaticClass();
    (void)UAssetDefinition_Scenecaps::StaticClass();

    if (UAssetDefinitionRegistry* Registry = UAssetDefinitionRegistry::Get())
    {
        Registry->RegisterAssetDefinition(GetMutableDefault<UAssetDefinition_Scenecaps>());
    }

    // 资产图标：注册 Slate 样式，使内容浏览器按 ClassIcon/ClassThumbnail.ScenecapsAsset
    // 找到 Resources/Icon128.png，而不是回退到默认齿轮
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Scenecaps"));
    if (Plugin.IsValid())
    {
        const FString ResourcesDir = Plugin->GetBaseDir() / TEXT("Resources");
        const FString IconPath = ResourcesDir / TEXT("Icon128.png");
        ScenecapsStyleSet = MakeShared<FSlateStyleSet>(TEXT("ScenecapsStyle"));
        ScenecapsStyleSet->SetContentRoot(ResourcesDir);
        ScenecapsStyleSet->Set(TEXT("ClassIcon.ScenecapsAsset"),
            new FSlateImageBrush(IconPath, FVector2D(16.f, 16.f)));
        ScenecapsStyleSet->Set(TEXT("ClassThumbnail.ScenecapsAsset"),
            new FSlateImageBrush(IconPath, FVector2D(64.f, 64.f)));
        FSlateStyleRegistry::RegisterSlateStyle(*ScenecapsStyleSet);
    }

    if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetTools")))
    {
        IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
        ScenecapsAssetCategories::GCategoryBit = AssetTools.RegisterAdvancedAssetCategory(
            ScenecapsAssetCategories::CategoryKey(),
            SC_LOCTEXT(ScenecapsCategory, "Scenecaps"));
    }

    // 本模块在 PostEngineInit 加载，晚于引擎的 ActorFactory 自动扫描，
    // 因此必须显式注册，否则内容浏览器无法把资产拖入关卡生成容器 Actor。
    if (GEditor)
    {
        // ① 关卡拖放真正走的路径：UPlacementSubsystem 的工厂注册表
        if (UPlacementSubsystem* Placement = GEditor->GetEditorSubsystem<UPlacementSubsystem>())
        {
            if (!Placement->GetAssetFactoryFromFactoryClass(UScenecapsActorFactory::StaticClass()))
            {
                UScenecapsActorFactory* Factory = NewObject<UScenecapsActorFactory>();
                Placement->RegisterAssetFactory(TScriptInterface<IAssetFactoryInterface>(Factory));
                RegisteredPlacementFactory.Reset(Factory);
            }
        }

        // ② 旧路径（右键 Add Actor / 放置模式 / 拖放预览等）仍使用 GEditor->ActorFactories
        if (!GEditor->FindActorFactoryByClass(UScenecapsActorFactory::StaticClass()))
        {
            UScenecapsActorFactory* Factory = NewObject<UScenecapsActorFactory>();
            GEditor->ActorFactories.Add(Factory);
            RegisteredLegacyFactory.Reset(Factory);
        }
    }

    RegisterContentBrowserMenus();
    RegisterConsoleCommands();

    // 引导页 Tab 注册：菜单入口与首次自动弹出共用同一个 Tab。
    RegisterOnboardingTab();

    // 初次使用时自动弹出一次教程：延迟到编辑器主窗口就绪后，避免启动过程中弹窗。
    if (GetMutableDefault<UScenecapsViewportSettings>()->bShowOnboardingOnOpen)
    {
        ScheduleOnboardingAutoOpen();
    }
}

void FScenecapsEditorModule::ShutdownModule()
{
    // 先撤销尚未触发的延迟弹出，确保模块卸载后不会有回调再打开 Tab。
    if (OnboardingTickerHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(OnboardingTickerHandle);
        OnboardingTickerHandle.Reset();
    }
    UnregisterOnboardingTab();

    if (GEditor)
    {
        if (UPlacementSubsystem* Placement = GEditor->GetEditorSubsystem<UPlacementSubsystem>())
        {
            if (UScenecapsActorFactory* Factory = RegisteredPlacementFactory.Get())
            {
                Placement->UnregisterAssetFactory(TScriptInterface<IAssetFactoryInterface>(Factory));
                RegisteredPlacementFactory.Reset();
            }
        }
        GEditor->ActorFactories.RemoveAll([](const UActorFactory* F)
            { return F && F->IsA<UScenecapsActorFactory>(); });
        RegisteredLegacyFactory.Reset();
    }

    // 与 StartupModule 中的注册对称，避免热重载/模块卸载后残留失效定义
    if (UAssetDefinitionRegistry* Registry = UAssetDefinitionRegistry::Get())
    {
        Registry->UnregisterAssetDefinition(GetMutableDefault<UAssetDefinition_Scenecaps>());
    }

    if (ScenecapsStyleSet.IsValid())
    {
        FSlateStyleRegistry::UnRegisterSlateStyle(*ScenecapsStyleSet);
        ScenecapsStyleSet.Reset();
    }

    ScenecapsAssetCategories::GCategoryBit = 0;
    for (IConsoleObject* Cmd : RegisteredConsoleCommands)
    {
        if (Cmd) IConsoleManager::Get().UnregisterConsoleObject(Cmd);
    }
    RegisteredConsoleCommands.Reset();
}

void FScenecapsEditorModule::RegisterToolkit(const TSharedRef<FScenecapsEditorToolkit>& Toolkit)
{
    OpenToolkits.RemoveAll([](const TWeakPtr<FScenecapsEditorToolkit>& T) { return !T.IsValid(); });
    OpenToolkits.AddUnique(Toolkit);
}

void FScenecapsEditorModule::RefreshAllToolkitsLocalizedUI()
{
    OpenToolkits.RemoveAll([](const TWeakPtr<FScenecapsEditorToolkit>& T) { return !T.IsValid(); });
    for (const TWeakPtr<FScenecapsEditorToolkit>& Weak : OpenToolkits)
    {
        if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = Weak.Pin())
            Toolkit->RefreshLocalizedUI();
    }
}

void FScenecapsEditorModule::RegisterContentBrowserMenus()
{
    FToolMenuOwnerScoped OwnerScoped(FName(TEXT("ScenecapsEditor")));

    UToolMenu* AssetMenu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu");
    FToolMenuSection& AssetSection = AssetMenu->FindOrAddSection(
        "GetAssetActions", NSLOCTEXT("ContentBrowser", "GetAssetActions", "Get Asset Actions"));

    AssetSection.AddDynamicEntry("ScenecapsActions", FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
        {
            const UContentBrowserAssetContextMenuContext* Context =
                InSection.FindContext<UContentBrowserAssetContextMenuContext>();
            if (!Context) return;

            TArray<UScenecapsAsset*> SceneAssets;
            for (const FAssetData& Data : Context->SelectedAssets)
            {
                if (UScenecapsAsset* A = Cast<UScenecapsAsset>(Data.GetAsset()))
                    SceneAssets.Add(A);
            }

            if (SceneAssets.Num() > 0)
            {
                InSection.AddMenuEntry("Scenecaps_PlaceIntoLevel",
                    SC_LOCTEXT(PlaceIntoLevel, "Place into Level"),
                    SC_LOCTEXT(PlaceIntoLevelTip, "Spawn a Scenecaps container in the current level"),
                    FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([SceneAssets]()
                        {
                            for (UScenecapsAsset* A : SceneAssets)
                                FScenecapsEditorCommands::PlaceIntoCurrentLevel(A);
                        })));

                InSection.AddMenuEntry("Scenecaps_GatherFromSelection",
                    SC_LOCTEXT(GatherFromSelection, "Gather from Selection"),
                    SC_LOCTEXT(GatherFromSelectionTip, "Replace this asset's entries with currently selected Actors"),
                    FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([SceneAssets]()
                        {
                            for (UScenecapsAsset* A : SceneAssets)
                                FScenecapsEditorCommands::GatherFromSelection(A);
                        })));

                InSection.AddMenuEntry("Scenecaps_ExportCustomBinary",
                    FText::FromString(TEXT("Export to Custom Binary")),
                    FText::FromString(TEXT("Export this Scene Collection to a custom binary format")),
                    FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([SceneAssets]()
                        {
                            for (UScenecapsAsset* A : SceneAssets)
                                FScenecapsEditorCommands::ExportToCustomBinary(A);
                        })));

                InSection.AddMenuEntry("Scenecaps_ImportCustomBinary",
                    FText::FromString(TEXT("Import from Custom Binary")),
                    FText::FromString(TEXT("Import entries from a custom binary file (.scnb) into this asset")),
                    FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([SceneAssets]()
                        {
                            for (UScenecapsAsset* A : SceneAssets)
                                FScenecapsEditorCommands::ImportFromCustomBinary(A);
                        })));
            }
        }));

    // 追加教程入口：不依赖选中资产，右键内容浏览器任意位置都能打开。
    UToolMenu* TutorialAssetMenu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu");
    FToolMenuSection& TutorialSection = TutorialAssetMenu->FindOrAddSection(
        "ScenecapsTutorial", SC_LOCTEXT(ScenecapsTutorialSection, "Scenecaps"));
    TutorialSection.AddMenuEntry(
        "Scenecaps_OpenTutorial",
        SC_LOCTEXT(OpenTutorial, "Scenecaps 使用教程"),
        SC_LOCTEXT(OpenTutorialTip, "打开 Scenecaps 入门引导页"),
        FSlateIcon(),
        FUIAction(FExecuteAction::CreateStatic(&FScenecapsEditorModule::OpenOnboardingTab)));

    // 主菜单 Help 中同样提供入口，方便随时回看教程。
    UToolMenu* HelpMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Help");
    FToolMenuSection& HelpSection = HelpMenu->FindOrAddSection(
        "ScenecapsHelp", SC_LOCTEXT(ScenecapsHelpSection, "Scenecaps"));
    HelpSection.AddMenuEntry(
        "Scenecaps_OpenTutorial_Help",
        SC_LOCTEXT(OpenTutorial, "Scenecaps 使用教程"),
        SC_LOCTEXT(OpenTutorialTip, "打开 Scenecaps 入门引导页"),
        FSlateIcon(),
        FUIAction(FExecuteAction::CreateStatic(&FScenecapsEditorModule::OpenOnboardingTab)));
}

void FScenecapsEditorModule::RegisterConsoleCommands()
{
    IConsoleManager& CM = IConsoleManager::Get();

    {
        IConsoleObject* Cmd = CM.RegisterConsoleCommand(
            TEXT("Scenecaps.ReloadLocalization"),
            TEXT("Reload localization JSON and refresh open editors."),
            FConsoleCommandDelegate::CreateLambda([]()
                {
                    FScenecapsLocalization::Get().Reload();
                    if (FScenecapsEditorModule* M = FModuleManager::GetModulePtr<FScenecapsEditorModule>("ScenecapsEditor"))
                        M->RefreshAllToolkitsLocalizedUI();
                }),
            ECVF_Default);
        if (Cmd) RegisteredConsoleCommands.Add(Cmd);
    }

    {
        IConsoleObject* Cmd = CM.RegisterConsoleCommand(
            TEXT("Scenecaps.DumpWorldPartition"),
            TEXT("Dump all ScenecapsActors with their Data Layer status."),
            FConsoleCommandDelegate::CreateLambda([]()
                {
                    if (!GEditor) return;
                    UWorld* World = GEditor->GetEditorWorldContext().World();
                    if (!World) return;

                    int32 Count = 0;

                    for (TActorIterator<AScenecapsActor> It(World); It; ++It)
                    {
                        AScenecapsActor* Actor = *It;
                        if (!Actor) continue;
                        ++Count;
                        UE_LOG(LogScenecaps, Log, TEXT("[Scene] %s Spawned=%d DL=%s Status=%s"),
                            *Actor->GetActorNameOrLabel(),
                            Actor->GetSpawnedCount(),
                            Actor->TargetDataLayer.IsNull() ? TEXT("<none>") : *Actor->TargetDataLayer.GetAssetName(),
                            *Actor->GetDataLayerStatusText().ToString());
                    }

                    UE_LOG(LogScenecaps, Log, TEXT("Total ScenecapsActors: %d"), Count);
                }),
            ECVF_Default);
        if (Cmd) RegisteredConsoleCommands.Add(Cmd);
    }
}

void FScenecapsEditorModule::RegisterOnboardingTab()
{
    const FName TabId(TEXT("Scenecaps_Onboarding"));
    if (GBOnboardingTabRegistered)
    {
        return; // 已注册（例如模块重载），避免重复注册。
    }

    FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
        TabId,
        FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
            {
                return SNew(SDockTab)
                    .TabRole(ETabRole::NomadTab)
                    .Label(SC_LOCTEXT(OnboardingTabLabel, "Scenecaps 使用教程"))
                    [
                        SNew(SScenecapsOnboarding)
                    ];
            }))
        .SetDisplayName(SC_LOCTEXT(OnboardingTabDisplayName, "Scenecaps 使用教程"))
        .SetTooltipText(SC_LOCTEXT(OnboardingTabTooltip, "查看 Scenecaps 的初次使用教程"))
        .SetMenuType(ETabSpawnerMenuType::Hidden);
    GBOnboardingTabRegistered = true;
}

void FScenecapsEditorModule::UnregisterOnboardingTab()
{
    if (GBOnboardingTabRegistered)
    {
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(FName(TEXT("Scenecaps_Onboarding")));
        GBOnboardingTabRegistered = false;
    }
}

void FScenecapsEditorModule::ScheduleOnboardingAutoOpen()
{
    if (OnboardingTickerHandle.IsValid())
    {
        return;
    }

    OnboardingTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateLambda([](float /*DeltaTime*/) -> bool
            {
                // 模块可能已经卸载，仅在仍处于加载状态时打开。
                if (!FModuleManager::Get().IsModuleLoaded(TEXT("ScenecapsEditor")))
                {
                    return false;
                }
                OpenOnboardingTab();
                return false; // 一次性：自动弹出只执行一次
            }),
        1.0f);
}

void FScenecapsEditorModule::OpenOnboardingTab()
{
    const FName TabId(TEXT("Scenecaps_Onboarding"));
    // TryInvokeTab 在 Tab 已打开时会自动激活已有实例，不会重复弹出。
    FGlobalTabmanager::Get()->TryInvokeTab(TabId);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FScenecapsEditorModule, ScenecapsEditor)




