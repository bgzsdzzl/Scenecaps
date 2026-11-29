# 使用说明（1.1.0）

1.1.0 在 1.0.x 基础上新增功能，原有用法见 [1.0.0 使用文档](../1.0.0/Usage.md)。

## 变体继承 / 组合

- `FScenecapsVariant::ParentVariant` 指定父变体；应用时先父后子，子覆盖父，未覆盖字段沿用基础条目。
- 多代继承形成链，`GetVariantChain` 返回根→自身顺序；检测到循环继承时跳过并打日志。
- 变体过渡插值自动感知继承结果，无需额外配置。

## 分帧 / 异步生成

- `BeginAsyncSpawn(WorldContext, Asset, Transform, VariantName, EntriesPerFrame)` 启动；每帧处理指定数量条目。
- `CancelAsyncSpawn()` 安全取消；World/Asset 失效时自动中止。
- 适合程序化生物群系等大批量条目场景，避免单帧卡顿。

## 运行时 Data Layer 流式处理

- 1.0.x 中 Data Layer 触发重建仅编辑器生效；1.1.0 在 Game 目标也提供状态查询/设置与按距离激活 API。
- `ActivateDataLayersByDistance` 按参考点与半径批量切换 DataLayer 状态，配合 `AScenecapsActor` 的运行时检测实现分块加载。
- 非编辑器构建下若引擎 DataLayer API 不可用，会走条件编译的 fallback。

## 资产 Diff / Merge（协作）

- 内容浏览器中对比两个场景集合资产，会调用 `PerformAssetDiff` 生成结构化差异。
- `FScenecapsAssetDiffUtils` 提供文本 diff、按 EntryId/变体名合并、JSON 导入导出，供脚本与工具使用。

## HISM LOD

- `SpawnCollectionAsHISM` 的 `NumLODs` / `LODScreenSize` 参数现在真实生效，映射到剔除距离与 LOD 距离缩放（UE 5.8 无组件级 SetNumLODs API，采用等效设置）。

## HDRI 天空盒增强

- 视口设置里可调 `HDRISkyboxRotation`、`HDRISkyboxIntensity`、`bLockExposureForHDRI`。
- 锁定曝光后拖拽 HDRI 不会引起自动曝光漂移；关闭 HDRI 时天空球、IBL 与曝光覆盖全部还原。

## 编辑器内教程

- 首次打开自动弹出引导页；勾选「不再显示」后通过菜单重新打开。
- 配置存于 `EditorPerProjectUserSettings`，属用户级设置。

## Python API

- `unreal.ScenecapsPythonLibrary` 暴露创建资产、生成集合、添加条目/变体、保存、查询变体等函数。
- 所有函数带空值保护与日志；适合批处理与自动化关卡搭建。

## 兼容性

1.1.0 为 MINOR 版本，API/ABI 向后兼容 1.0.x；新增字段带默认值，旧资产打开后行为不变。
