// Plugins/Scenecaps/Source/ScenecapsEditor/Private/ScenecapsOnboarding.cpp

#include "ScenecapsOnboarding.h"

#include "ScenecapsLocalization.h"
#include "ScenecapsViewportConfig.h"

#include "Framework/Docking/TabManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ScenecapsOnboarding"

void SScenecapsOnboarding::Construct(const FArguments& InArgs)
{
    // config 存的是「是否显示」，复选框是「不再显示」，两者取值相反
    bDontShowAgain = !GetMutableDefault<UScenecapsViewportSettings>()->bShowOnboardingOnOpen;

    ChildSlot
    [
        SNew(SVerticalBox)

        // 上半部分：可滚动的教程正文
        + SVerticalBox::Slot().FillHeight(1.f)
        [
            SNew(SScrollBox)
            + SScrollBox::Slot()
            [
                SNew(SBorder)
                .Padding(FMargin(12.f, 4.f))
                [
                    SNew(SVerticalBox)

                    // 标题
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
                    [
                        SNew(STextBlock)
                        .Text(SC_LOCTEXT(OnboardingTitle, "欢迎使用 Scenecaps"))
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
                    ]

                    // 引导语
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 18.f)
                    [
                        SNew(STextBlock)
                        .Text(SC_LOCTEXT(OnboardingIntro, "用下面 5 个步骤快速上手 Scenecaps 场景集合编辑器。"))
                        .AutoWrapText(true)
                    ]

                    // 步骤 1：创建资产
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
                    [
                        MakeStepRow(
                            FText::FromString(TEXT("1")),
                            SC_LOCTEXT(OnboardingStep1Title, "创建场景集合资产"),
                            SC_LOCTEXT(OnboardingStep1Detail, "在内容浏览器右键 → Scenecaps → Scene Collection，新建一个场景集合资产并双击打开。"))
                    ]

                    // 步骤 2：添加条目
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
                    [
                        MakeStepRow(
                            FText::FromString(TEXT("2")),
                            SC_LOCTEXT(OnboardingStep2Title, "拖入对象添加条目"),
                            SC_LOCTEXT(OnboardingStep2Detail, "在编辑器里把关卡中的 Actor 拖入 Outliner 即可添加条目，也可右键用 Gather from Selection 从当前选择批量添加。"))
                    ]

                    // 步骤 3：变体覆盖
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
                    [
                        MakeStepRow(
                            FText::FromString(TEXT("3")),
                            SC_LOCTEXT(OnboardingStep3Title, "创建变体覆盖"),
                            SC_LOCTEXT(OnboardingStep3Detail, "选中条目加入变体，为同一套场景集合保存不同的摆放与属性覆盖，在 Outliner 中随时切换。"))
                    ]

                    // 步骤 4：放入关卡
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
                    [
                        MakeStepRow(
                            FText::FromString(TEXT("4")),
                            SC_LOCTEXT(OnboardingStep4Title, "放入关卡 / 批量实例化"),
                            SC_LOCTEXT(OnboardingStep4Detail, "内容浏览器右键资产选择 Place into Level，或直接把资产拖入关卡生成容器 Actor，即可一次性批量实例化全部条目。"))
                    ]

                    // 步骤 5：HDRI 与视口工具
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
                    [
                        MakeStepRow(
                            FText::FromString(TEXT("5")),
                            SC_LOCTEXT(OnboardingStep5Title, "HDRI 天空盒与视口工具条"),
                            SC_LOCTEXT(OnboardingStep5Detail, "视口顶部勾选 HDRI Skybox 并选择一张 Cubemap 作为背景；工具条可切换渲染模式、网格/坐标轴与相机书签。"))
                    ]
                ]
            ]
        ]

        // 底部：「不再显示」复选框 + 「开始使用」按钮
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SBorder)
            .Padding(FMargin(12.f, 8.f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 16.f, 0.f)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]() -> ECheckBoxState
                        {
                            return bDontShowAgain ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                        })
                    .OnCheckStateChanged(this, &SScenecapsOnboarding::OnDontShowAgainChanged)
                    [
                        SNew(STextBlock).Text(SC_LOCTEXT(OnboardingDontShow, "不再显示"))
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton)
                    .Text(SC_LOCTEXT(OnboardingGetStarted, "开始使用"))
                    .OnClicked(this, &SScenecapsOnboarding::OnGetStartedClicked)
                ]
            ]
        ]
    ];
}

TSharedRef<SWidget> SScenecapsOnboarding::MakeStepRow(const FText& Index, const FText& Title, const FText& Detail)
{
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(0.f, 1.f, 12.f, 0.f)
        [
            SNew(STextBlock)
            .Text(Index)
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
        ]
        + SHorizontalBox::Slot().FillWidth(1.f)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock)
                .Text(Title)
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
            [
                SNew(STextBlock)
                .Text(Detail)
                .AutoWrapText(true)
            ]
        ];
}

void SScenecapsOnboarding::OnDontShowAgainChanged(ECheckBoxState NewState)
{
    bDontShowAgain = (NewState == ECheckBoxState::Checked);

    if (UScenecapsViewportSettings* Settings = GetMutableDefault<UScenecapsViewportSettings>())
    {
        const bool bShouldShow = !bDontShowAgain;
        if (Settings->bShowOnboardingOnOpen != bShouldShow)
        {
            Settings->bShowOnboardingOnOpen = bShouldShow;
            Settings->SaveConfig();
        }
    }
}

FReply SScenecapsOnboarding::OnGetStartedClicked()
{
    if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FName(TEXT("Scenecaps_Onboarding"))))
    {
        Tab->RequestCloseTab();
    }
    return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
