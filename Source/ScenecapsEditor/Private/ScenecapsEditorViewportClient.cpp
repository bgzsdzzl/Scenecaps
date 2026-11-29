// Plugins/Scenecaps/Source/ScenecapsEditor/Private/ScenecapsEditorViewportClient.cpp

#include "ScenecapsEditorViewportClient.h"
#include "ScenecapsEditorToolkit.h"
#include "Engine/World.h"
#include "Engine/TextureCube.h"
#include "PreviewScene.h"
#include "SceneView.h"
#include "CollisionQueryParams.h"
#include "Framework/Application/SlateApplication.h"
#include "ScenecapsAsset.h"
#include "ScenecapsViewportConfig.h"

FScenecapsEditorViewportClient::FScenecapsEditorViewportClient(
    FPreviewScene* InPreviewScene,
    const TSharedRef<SEditorViewport>& InViewport,
    const TSharedPtr<FScenecapsEditorToolkit>& InToolkit)
    : FEditorViewportClient(nullptr, InPreviewScene, InViewport)
    , ToolkitPtr(InToolkit)
{
    SetViewMode(VMI_Lit);

    // 与蓝图/材质编辑器一致：关闭 TAA / ScreenPercentage / EyeAdaptation 等高级特性，
    // 避免非实时视口下 temporal history 与自动曝光交替导致的白闪
    EngineShowFlags.DisableAdvancedFeatures();

    // Grid settings using DrawHelper (like the old working version)
    DrawHelper.bDrawGrid = true;
    DrawHelper.bDrawPivot = false;
    DrawHelper.bDrawWorldBox = false;
    DrawHelper.GridColorAxis = FColor(80, 80, 80);
    DrawHelper.GridColorMajor = FColor(55, 55, 55);
    DrawHelper.GridColorMinor = FColor(35, 35, 35);

    SetRealtime(false);

    // HDRI 曝光锁定：通过引擎 ViewModifier 注入手动曝光后处理覆盖。
    // 直接读取 config CDO；取消勾选或 HDRI 失效时不再注入，视口自动恢复原有曝光。
    ViewModifiers.AddLambda([](FEditorViewportViewModifierParams& Params)
    {
        const UScenecapsViewportSettings* Settings = GetMutableDefault<UScenecapsViewportSettings>();
        if (!Settings || !Settings->bLockExposureForHDRI || !Settings->bEnableHDRISkybox
            || Settings->HDRISkyboxIntensity <= 0.f)
        {
            return;
        }

        // IsNull() 只表示软引用没有路径；有路径但资源加载失败时它仍为 false。
        // 这里必须实际同步加载并检查产物，避免 HDRI 不可见却仍锁定视口曝光。
        if (!Settings->HDRISkyboxTexture.LoadSynchronous())
        {
            return;
        }

        FPostProcessSettings LockedExposure;
        LockedExposure.bOverride_AutoExposureMethod = true;
        LockedExposure.AutoExposureMethod = AEM_Manual;
        LockedExposure.bOverride_AutoExposureBias = true;
        LockedExposure.AutoExposureBias = 0.0f; // 手动曝光下锁定 EV100 补偿
        LockedExposure.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        LockedExposure.AutoExposureApplyPhysicalCameraExposure = false;
        Params.AddPostProcessBlend(LockedExposure, 1.0f);
    });

    // SkyLighting 保持引擎默认的 ON（只影响 IBL），可见天空由天空球控制，不在运行时翻转此 flag

    // Frame the default scene bounds (like old version)
    FocusViewportOnBox(FBox(FVector(-100.f), FVector(100.f)));
}

void FScenecapsEditorViewportClient::Tick(float DeltaSeconds)
{
    FEditorViewportClient::Tick(DeltaSeconds);

    // 与 FAdvancedPreviewScene 一致：持续驱动天空捕获，避免 HDRI dirty 状态导致帧间闪烁
    if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = ToolkitPtr.Pin())
    {
        if (FPreviewScene* Scene = Toolkit->GetPreviewScene())
        {
            Scene->UpdateCaptureContents();
        }
    }
}

FLinearColor FScenecapsEditorViewportClient::GetBackgroundColor() const
{
    return FLinearColor(0.035f, 0.035f, 0.035f, 1.0f); // Dark gray like old version
}

bool FScenecapsEditorViewportClient::InputKey(const FInputKeyEventArgs& EventArgs)
{
    const bool bHandled = FEditorViewportClient::InputKey(EventArgs);

    // Left mouse click selection (like old version)
    if (EventArgs.Key == EKeys::LeftMouseButton &&
        EventArgs.Event == IE_Pressed &&
        EventArgs.Viewport)
    {
        const FModifierKeysState ModifierKeys = FSlateApplication::Get().GetModifierKeys();
        if (!ModifierKeys.IsShiftDown() && !ModifierKeys.IsControlDown() && !ModifierKeys.IsAltDown())
        {
            if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = ToolkitPtr.Pin())
            {
                if (FPreviewScene* Scene = Toolkit->GetPreviewScene())
                {
                    if (UWorld* World = Scene->GetWorld())
                    {
                        FSceneViewFamily::ConstructionValues CVS(EventArgs.Viewport, World->Scene, *GetEngineShowFlagsPublic());
                        FSceneViewFamilyContext ViewFamily(CVS);
                        FSceneView* View = CalcSceneView(&ViewFamily);

                        if (View)
                        {
                            FIntPoint MousePos(0, 0);
                            EventArgs.Viewport->GetMousePos(MousePos, true);

                            FVector RayOrigin = FVector::ZeroVector;
                            FVector RayDirection = FVector::ForwardVector;
                            View->DeprojectFVector2D(FVector2D(MousePos), RayOrigin, RayDirection);

                            FHitResult HitResult;
                            FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ScenecapsSelect), true);

                            if (World->LineTraceSingleByChannel(HitResult, RayOrigin, RayOrigin + RayDirection * 100000.f, ECC_Visibility, QueryParams))
                            {
                                SetSelectedActors({ HitResult.GetActor() });
                                Toolkit->HandleViewportActorSelected(HitResult.GetActor());
                            }
                            else
                            {
                                SetSelectedActors({});
                                Toolkit->ShowAssetDetails();
                            }
                        }
                    }
                }
            }
        }
    }
    // Delete key
    else if (EventArgs.Key == EKeys::Delete && EventArgs.Event == IE_Pressed)
    {
        if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = ToolkitPtr.Pin())
        {
            if (SelectedActors.Num() > 0)
            {
                Toolkit->DeleteSelectedViewportActors(SelectedActors);
                SetSelectedActors({});
                return true;
            }
        }
    }

    return bHandled;
}

void FScenecapsEditorViewportClient::TrackingStarted(const struct FInputEventState& InInputState, bool bIsDragging, bool bNudge)
{
    FEditorViewportClient::TrackingStarted(InInputState, bIsDragging, bNudge);
    if (bIsDragging && SelectedActors.Num() > 0)
    {
        if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = ToolkitPtr.Pin())
        {
            Toolkit->BeginTransaction();
            bIsTransacting = true;
        }
    }
}

void FScenecapsEditorViewportClient::TrackingStopped()
{
    FEditorViewportClient::TrackingStopped();
    if (bIsTransacting)
    {
        if (TSharedPtr<FScenecapsEditorToolkit> Toolkit = ToolkitPtr.Pin())
        {
            Toolkit->EndTransactionAndUpdateTransforms(SelectedActors);
        }
        bIsTransacting = false;
    }
}

void FScenecapsEditorViewportClient::RequestRedraw()
{
    Invalidate();
}

void FScenecapsEditorViewportClient::FocusViewportOnBox(const FBox& Box, bool bInstant)
{
    FEditorViewportClient::FocusViewportOnBox(Box, bInstant);
}

void FScenecapsEditorViewportClient::SetSelectedActors(const TArray<AActor*>& InActors)
{
    SelectedActors.Empty();
    for (AActor* Actor : InActors)
    {
        if (Actor)
        {
            SelectedActors.Add(Actor);
        }
    }
}