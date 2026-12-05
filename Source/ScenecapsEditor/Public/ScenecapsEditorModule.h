#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "Containers/Ticker.h"
#include "Modules/ModuleManager.h"

class FScenecapsEditorToolkit;
class IConsoleObject;
class UScenecapsActorFactory;
class FSlateStyleSet;

class FScenecapsEditorModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;

    /** Toolkit 在 InitEditor 时把自己登记进来，方便统一刷新。 */
    void RegisterToolkit(const TSharedRef<FScenecapsEditorToolkit>& Toolkit);

    /** 本地化数据重载后刷新所有打开中的 Scene Collection 编辑器。 */
    void RefreshAllToolkitsLocalizedUI();

    /** 打开（或激活）「Scenecaps 使用教程」引导 Tab，菜单入口与首次自动弹出共用。 */
    static void OpenOnboardingTab();

private:
    void RegisterContentBrowserMenus();
    void RegisterConsoleCommands();
    void RegisterOnboardingTab();
    void UnregisterOnboardingTab();
    void ScheduleOnboardingAutoOpen();

private:
    /** 弱引用：toolkit 销毁后自动失效，不需要反注册。 */
    TArray<TWeakPtr<FScenecapsEditorToolkit>> OpenToolkits;

    /** 需要在 ShutdownModule 里反注册的命令句柄。 */
    TArray<IConsoleObject*> RegisteredConsoleCommands;

    /** 启动后延迟打开一次引导页的 Ticker 句柄，Shutdown 时撤销，避免模块卸载后回调。 */
    FTSTicker::FDelegateHandle OnboardingTickerHandle;

    /** 显式注册的 Actor 工厂（本模块加载晚于引擎自动扫描，必须自己注册才能拖放） */
    TStrongObjectPtr<UScenecapsActorFactory> RegisteredPlacementFactory;
    TStrongObjectPtr<UScenecapsActorFactory> RegisteredLegacyFactory;

    /** 资产图标 Slate 样式集（ClassIcon/ClassThumbnail.ScenecapsAsset） */
    TSharedPtr<FSlateStyleSet> ScenecapsStyleSet;
};