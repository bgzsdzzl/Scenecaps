# ABI 与二进制兼容性（1.1.0）

## 基线

| 项目 | 约定 |
| --- | --- |
| 引擎 | Unreal Engine 5.8+ |
| 语言标准 | C++20（随 UE 5.8） |
| 导出宏 | Runtime `SCENECAPS_API`，Editor `SCENECAPSEDITOR_API` |
| 模块依赖 | Runtime 不依赖 Editor；Editor 依赖 Runtime |
| 版本标识 | `VersionName = 1.1.0`，`Version = 110` |

## 兼容性结论

- **1.1.0 是 MINOR 版本**：新增功能均以追加 API / 追加字段方式提供，不删除既有公开类型、函数签名与反射名称，**源码兼容**。
- **ABI 不向后兼容**：`FScenecapsVariant` 新增 `ParentVariant` 字段会改变该 USTRUCT 的布局与大小，针对 1.0.x 布局编译的下游二进制必须**重新编译**才能配 1.1.0。请勿混用不同版本的 DLL / `.lib`。
- 新增 UPROPERTY 字段均带默认值，旧资产 / 旧配置反序列化安全（数据兼容，但二进制布局不兼容）。

## 新增 API（摘要）

- 变体继承：`FScenecapsVariant::ParentVariant`、`UScenecapsAsset::GetVariantChain`
- 异步生成：`UScenecapsAsyncSpawn*`（分帧生成 + 完成委托）
- 运行时 Data Layer：Runtime 可用的状态查询/设置 API
- 资产 Diff/Merge：`UAssetDefinition_Scenecaps::PerformAssetDiff`、`FScenecapsAssetDiffUtils`
- Python API：`unreal.ScenecapsPythonLibrary.*`

## 通用注意事项

1. Runtime 与 Editor 模块必须来自同一次构建，不得混用不同版本 DLL / `.lib`。
2. 升级 UE 小版本或切换编译配置后必须完整重编译插件。
3. 新增字段均有默认值，旧资产升级后行为与 1.0.x 一致（除非主动使用新功能）。
