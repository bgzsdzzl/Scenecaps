// Plugins/Scenecaps/Source/ScenecapsEditor/Public/ScenecapsAssetDiff.h

#pragma once

#include "CoreMinimal.h"

class UScenecapsAsset;

/**
 * Scenecaps 资产的结构化 Diff/Merge 工具。
 *
 * 差异以 EntryId（条目）和 FName（变体/变体内的覆盖）为标识，
 * 字段级比较通过 USTRUCT 反射完成，因此会覆盖自定义参数与程序化参数等所有 UPROPERTY。
 */
class SCENECAPSEDITOR_API FScenecapsAssetDiffUtils
{
public:
    /**
     * 生成 A -> B 的、人类可读的结构化差异文本（新增/删除/修改的条目、变体、字段）。
     * 任一侧为空时视作空资产。
     */
    static FString BuildTextDiff(const UScenecapsAsset* A, const UScenecapsAsset* B);

    /**
     * 按 EntryId 合并条目、按 FName 合并变体（变体内覆盖按 EntryId 合并）。
     * bPreferSource 为 true 时 Source 覆盖 Target 的同名字段；否则保留 Target 已有内容。
     * 缺失的条目/变体/覆盖一律追加。
     * @return Target 是否发生了修改。
     */
    static bool MergeInto(UScenecapsAsset* Target, const UScenecapsAsset* Source, bool bPreferSource);

    /**
     * 把 A -> B 的结构化差异导出为 JSON（记录 Added / Removed / Modified 的字段文本）。
     * @return 是否成功写入文件。
     */
    static bool ExportDiffToJson(const UScenecapsAsset* A, const UScenecapsAsset* B, const FString& OutPath);

    /**
     * 把 ExportDiffToJson 生成的差异应用到 Target。
     * @return Target 是否发生了修改（读取或格式错误时返回 false）。
     */
    static bool ApplyDiffFromJson(UScenecapsAsset* Target, const FString& InPath);
};
