// Plugins/Scenecaps/Source/ScenecapsEditor/Public/ScenecapsViewportConfig.h

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Engine/EngineTypes.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Commands/UIAction.h"
#include "InputCoreTypes.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Commands/UICommandList.h"
#include "Textures/SlateIcon.h"
#include "ScenecapsViewportConfig.generated.h"

class UWorld;
class AActor;
class UMaterialInterface;
class UTextureRenderTarget2D;
class UTextureCube;

// Viewport render mode
UENUM(BlueprintType)
enum class EScenecapsViewportRenderMode : uint8
{
    Lit,
    Unlit,
    Wireframe,
    DetailLighting,
    LightingOnly,
    LightComplexity,
    ShaderComplexity,
    StationaryLightOverlap,
    Custom
};

// Viewport show flags preset
UENUM(BlueprintType)
enum class EScenecapsViewportShowFlagsPreset : uint8
{
    Default,
    Game,
    Editor,
    Custom
};

// Camera bookmark
USTRUCT()
struct FScenecapsCameraBookmark
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "CameraBookmark")
    FName Name;

    UPROPERTY(EditAnywhere, Category = "CameraBookmark")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category = "CameraBookmark")
    FRotator Rotation = FRotator::ZeroRotator;

    UPROPERTY(EditAnywhere, Category = "CameraBookmark")
    float OrthoZoom = 1.0f;

    UPROPERTY(EditAnywhere, Category = "CameraBookmark")
    bool bIsOrthographic = false;
};

// Viewport toolbar button
USTRUCT()
struct FScenecapsViewportToolbarButton
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "ToolbarButton")
    FName ActionName;

    UPROPERTY(EditAnywhere, Category = "ToolbarButton")
    FText Label;

    UPROPERTY(EditAnywhere, Category = "ToolbarButton")
    FText ToolTip;

    // FSlateIcon and FUIAction are not USTRUCTs, so they can't be UPROPERTY
    FSlateIcon Icon;
    FUIAction Action;
};

// Viewport gizmo/widget overlay
UENUM(BlueprintType)
enum class EScenecapsViewportOverlayType : uint8
{
    None,
    Grid,
    Axes,
    Bounds,
    Pivot,
    Custom
};

// Viewport overlay config
USTRUCT()
struct FScenecapsViewportOverlayConfig
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Overlay")
    EScenecapsViewportOverlayType Type = EScenecapsViewportOverlayType::None;

    UPROPERTY(EditAnywhere, Category = "Overlay")
    bool bEnabled = true;

    UPROPERTY(EditAnywhere, Category = "Overlay")
    FLinearColor Color = FLinearColor::White;

    UPROPERTY(EditAnywhere, Category = "Overlay")
    float Scale = 1.0f;

    UPROPERTY(EditAnywhere, Category = "Overlay")
    TMap<FName, FString> CustomParams;
};

// Viewport layout section
USTRUCT()
struct FScenecapsViewportLayoutSection
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Layout")
    FName SectionName;

    UPROPERTY(EditAnywhere, Category = "Layout")
    TArray<FName> TabIds;

    UPROPERTY(EditAnywhere, Category = "Layout")
    float SizeCoefficient = 1.0f;

    UPROPERTY(EditAnywhere, Category = "Layout")
    TEnumAsByte<EOrientation> Orientation = Orient_Horizontal;
};

// Per-asset viewport settings
UCLASS(BlueprintType, Blueprintable, config = EditorPerProjectUserSettings, meta = (DisplayName = "Scenecaps Viewport Settings"))
class UScenecapsViewportSettings : public UObject
{
    GENERATED_BODY()

public:
    // ---- Render ----

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    EScenecapsViewportRenderMode DefaultRenderMode = EScenecapsViewportRenderMode::Lit;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    EScenecapsViewportShowFlagsPreset ShowFlagsPreset = EScenecapsViewportShowFlagsPreset::Default;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    bool bShowGrid = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    bool bShowBounds = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    bool bShowPivot = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    bool bShowAxes = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render", config)
    FLinearColor BackgroundColor = FLinearColor(0.15f, 0.15f, 0.15f, 1.0f);

    // ---- HDRI Skybox（默认关闭，必须手动选择 HDRI 贴图后才会启用）----

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config)
    bool bEnableHDRISkybox = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config)
    TSoftObjectPtr<UTextureCube> HDRISkyboxTexture;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config,
        meta = (ClampMin = "0.0", UIMin = "0.0"))
    float HDRISkyboxIntensity = 1.0f;

    /** HDRI 背景旋转（度）。映射到 M_SkyBox 的 CubemapRotation（引擎语义：度数 / 360） */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config,
        meta = (ClampMin = "-360.0", ClampMax = "360.0", UIMin = "-360.0", UIMax = "360.0"))
    float HDRISkyboxRotation = 0.0f;

    /** HDRI 生效时锁定视口自动曝光，避免 HDRI 亮度导致曝光漂移 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config)
    bool bLockExposureForHDRI = true;

    /** 是否让 HDRI 同时作为反射/IBL 来源（关闭时仅作为可见背景） */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|HDRI Skybox", config)
    bool bShowSkySphereInReflection = true;

    // ---- Camera ----

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera", config)
    float DefaultFOV = 90.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera", config)
    float DefaultOrthoZoom = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera", config)
    float CameraSpeed = 1.0f;

UPROPERTY(EditAnywhere, config, Category = "Camera")
    TArray<FScenecapsCameraBookmark> CameraBookmarks;

    // ---- Overlays ----

    UPROPERTY(EditAnywhere, config, Category = "Overlays")
    TArray<FScenecapsViewportOverlayConfig> OverlayConfigs;

    // ---- Layout ----

    UPROPERTY(EditAnywhere, config, Category = "Layout")
    TArray<FScenecapsViewportLayoutSection> LayoutSections;

    // ---- Toolbar ----

UPROPERTY(EditAnywhere, config, Category = "Toolbar")
    TArray<FScenecapsViewportToolbarButton> CustomToolbarButtons;

    // ---- Onboarding（初次使用引导）----

    // 首次启动编辑器时是否自动显示「Scenecaps 使用教程」；用户勾选「不再显示」后会写回 false。
    UPROPERTY(EditAnywhere, config, Category = "Onboarding")
    bool bShowOnboardingOnOpen = true;

    // ---- Advanced ----

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", config)
    bool bEnableRealtime = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", config)
    bool bAllowCinematicControl = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", config)
    float ExposureCompensation = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", config)
    TMap<FName, FString> CustomSettings;
};
