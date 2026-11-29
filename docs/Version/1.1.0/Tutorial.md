# 快速教程（1.1.0）

1.1.0 的完整流程与 1.0.0 一致，并新增了编辑器内引导页、变体继承、异步生成、Python API 等能力。基础步骤见 [1.0.0 教程](../1.0.0/Tutorial.md)。

## 编辑器内引导

编辑器启动后约 1 秒会自动弹出「欢迎使用 Scenecaps」引导页（由 ScenecapsEditor 模块在启动时安排，与是否打开资产无关），包含创建集合 → 添加条目 → 变体 → 放入关卡 → HDRI 的 5 步流程。可在引导页勾选「不再显示」，此后通过菜单「Scenecaps 使用教程」重新打开。

## 变体继承（新）

1. 在资产的 `Variants` 里创建基础变体（如 `Snow`）。
2. 再建一个变体（如 `Snow_Night`），把 `ParentVariant` 设为 `Snow`。
3. 只在 `Snow_Night` 里覆盖夜间才不同的字段；其余自动继承 `Snow`。
4. 运行时切换 `Snow_Night` 即为两套覆盖叠加的结果。环路继承会被自动检测并跳过。

## 分帧生成（新）

大量条目一次生成可能卡帧。用 `UScenecapsAsyncSpawnSubsystem`（或组件）的 `BeginAsyncSpawn` 指定每帧条目数，生成完成后触发 `OnAsyncSpawnCompleted`。可随时 `CancelAsyncSpawn`。

## Python API（新）

在编辑器 Python 控制台：

```python
import unreal
asset = unreal.ScenecapsPythonLibrary.create_scene_collection_asset("/Game/Scenecaps", "SC_Test")
unreal.ScenecapsPythonLibrary.add_entry_from_asset(asset, some_static_mesh, unreal.Transform())
unreal.ScenecapsPythonLibrary.add_variant(asset, "Snow", "")
unreal.ScenecapsPythonLibrary.save_asset(asset)
```

具体函数名以 Python 中 `dir(unreal.ScenecapsPythonLibrary)` 为准。

## 其余

Data Layer 运行时流式、资产 Diff、HISM LOD、HDRI 增强等见 [Usage.md](Usage.md)。
