// Plugins/Scenecaps/Source/ScenecapsEditor/Public/ScenecapsOnboarding.h

#pragma once

#include "CoreMinimal.h"
#include "Input/Reply.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Scenecaps 入门引导页（Slate Widget）。
 * 用中文展示初次使用的简短步骤，并提供「不再显示」开关和「开始使用」按钮。
 */
class SCENECAPSEDITOR_API SScenecapsOnboarding : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SScenecapsOnboarding) {}
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs);

private:
    /** 构造单步教程：左侧序号 + 右侧标题与说明。 */
    TSharedRef<SWidget> MakeStepRow(const FText& Index, const FText& Title, const FText& Detail);

    /** 「不再显示」状态变化：写回 config 开关并 SaveConfig。 */
    void OnDontShowAgainChanged(ECheckBoxState NewState);

    /** 「开始使用」按钮：关闭当前引导 Tab。 */
    FReply OnGetStartedClicked();

private:
    /** 复选框本地状态，初值取自 config 的 bShowOnboardingOnOpen 的反面。 */
    bool bDontShowAgain = false;
};
