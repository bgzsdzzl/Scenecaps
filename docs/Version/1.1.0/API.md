# API 参考（1.1.0）

1.1.0 在 1.0.x 基础上新增多项功能，既有 API 全部保留。完整旧 API 见 [1.0.0 的 API 文档](../1.0.0/API.md)。

## 模块与导出

- `Scenecaps`（Runtime）：`SCENECAPS_API`，Game 目标可用
- `ScenecapsEditor`（Editor）：`SCENECAPSEDITOR_API`，仅编辑器

## 本版本新增 API

### 变体继承 / 组合

| 成员 | 说明 |
| --- | --- |
| `FScenecapsVariant::ParentVariant` | 父变体名，子变体稀疏覆盖父变体 |
| `UScenecapsAsset::GetVariantChain(FName)` | 返回从根到指定变体的继承链（含自身，带环路检测） |

### 分帧 / 异步生成

| 成员 | 说明 |
| --- | --- |
| `UScenecapsAsyncSpawn*::BeginAsyncSpawn(...)` | 启动分帧生成，指定每帧条目数 |
| `UScenecapsAsyncSpawn*::CancelAsyncSpawn()` | 取消生成 |
| `UScenecapsAsyncSpawn*::IsSpawnInProgress()` | 查询是否进行中 |
| `OnAsyncSpawnCompleted` | 完成事件委托 |

### 运行时 Data Layer 流式处理

| 成员 | 说明 |
| --- | --- |
| `AScenecapsActor::IsTargetDataLayerActiveRuntime()` | Game 目标可用的 DataLayer 状态查询 |
| `AScenecapsActor::SetTargetDataLayerRuntimeState(bool)` | 运行时切换 DataLayer 状态 |
| `UScenecapsWorldPartitionIntegration::ActivateDataLayersByDistance(...)` | 按距离批量激活 DataLayer |

### 资产 Diff / Merge（Editor）

| 成员 | 说明 |
| --- | --- |
| `UAssetDefinition_Scenecaps::PerformAssetDiff(...)` | 编辑器资产对比接入 |
| `FScenecapsAssetDiffUtils::BuildTextDiff(...)` | 生成条目/变体差异文本 |
| `FScenecapsAssetDiffUtils::MergeInto(...)` | 按 EntryId / 变体名合并 |
| `FScenecapsAssetDiffUtils::ExportDiffToJson / ApplyDiffFromJson` | JSON 差异导入导出 |

### Python API（Editor）

通过 `unreal.ScenecapsPythonLibrary` 调用：`create_scene_collection_asset` / `spawn_collection` / `spawn_collection_as_ism` / `add_entry_from_asset` / `add_variant` / `save_asset` / `get_variant_names`。

### 视口 HDRI 增强

- `UScenecapsViewportSettings::HDRISkyboxRotation`、`bLockExposureForHDRI`、`bShowSkySphereInReflection`
- `FScenecapsEditorViewportClient::SetLockedExposure(bool, float)`

### 编辑器内教程

- `SScenecapsOnboarding`（Slate 引导页），`FScenecapsEditorModule::OpenOnboardingTab()`

> 各 API 的精确签名以源码公开头文件为准；本页为索引摘要。
