// Plugins/Scenecaps/Source/ScenecapsEditor/Private/ScenecapsAssetDiff.cpp

#include "ScenecapsAssetDiff.h"

#include "ScenecapsAsset.h"
#include "ScenecapsTypes.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

namespace
{
    // 用带分隔符的文本格式导出属性，保证 Transform / Map / 自定义参数等可往返导入
    constexpr int32 DiffPortFlags = PPF_Delimited;

    FString ExportPropertyText(const FProperty* Property, const void* Container)
    {
        FString Text;
        Property->ExportText_InContainer(0, Text, Container, nullptr, nullptr, DiffPortFlags);
        return Text;
    }

    bool ImportPropertyText(FProperty* Property, void* Container, const FString& Text, UObject* Owner)
    {
        return Property->ImportText_InContainer(*Text, Container, Owner, DiffPortFlags, nullptr) != nullptr;
    }

    FString ShortenText(const FString& Text, int32 MaxChars = 120)
    {
        return Text.Len() <= MaxChars ? Text : Text.Left(MaxChars) + TEXT("...");
    }

    /** 比较两个 UStruct 实例的每个 UPROPERTY，返回可读的字段差异列表 */
    TArray<FString> CollectChangedFields(const UScriptStruct* Struct, const void* OldValue,
        const void* NewValue, const TSet<FName>& SkippedFields = TSet<FName>())
    {
        TArray<FString> Changes;
        for (TFieldIterator<FProperty> It(Struct); It; ++It)
        {
            FProperty* Property = *It;
            if (SkippedFields.Contains(Property->GetFName()))
            {
                continue;
            }

            const FString OldText = ExportPropertyText(Property, OldValue);
            const FString NewText = ExportPropertyText(Property, NewValue);
            if (OldText != NewText)
            {
                Changes.Add(FString::Printf(TEXT("%s: \"%s\" -> \"%s\""),
                    *Property->GetName(), *ShortenText(OldText), *ShortenText(NewText)));
            }
        }
        return Changes;
    }

    bool StructsEqual(const UScriptStruct* Struct, const void* A, const void* B)
    {
        for (TFieldIterator<FProperty> It(Struct); It; ++It)
        {
            if (ExportPropertyText(*It, A) != ExportPropertyText(*It, B))
            {
                return false;
            }
        }
        return true;
    }

    /** 通过反射把 UStruct 的所有字段导出为 JSON 字符串表 */
    TSharedPtr<FJsonObject> SerializeStruct(const UScriptStruct* Struct, const void* Value)
    {
        TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
        for (TFieldIterator<FProperty> It(Struct); It; ++It)
        {
            FProperty* Property = *It;
            Object->SetStringField(Property->GetName(), ExportPropertyText(Property, Value));
        }
        return Object;
    }

    /** 从 JSON 字符串表还原 UStruct 字段；缺失字段保留目标原值 */
    bool DeserializeStruct(const TSharedPtr<FJsonObject>& Object, const UScriptStruct* Struct,
        void* Value, UObject* Owner)
    {
        if (!Object.IsValid())
        {
            return false;
        }

        bool bAllSucceeded = true;
        for (TFieldIterator<FProperty> It(Struct); It; ++It)
        {
            FProperty* Property = *It;
            FString Text;
            if (Object->TryGetStringField(Property->GetName(), Text))
            {
                bAllSucceeded = ImportPropertyText(Property, Value, Text, Owner) && bAllSucceeded;
            }
        }
        return bAllSucceeded;
    }

    /** 条目 ParentId 指向源资产根节点时重映射到目标资产根节点，避免顶层条目变成孤儿 */
    void RemapRootParent(FScenecapsEntry& Entry, const FGuid& SourceRootId, const FGuid& TargetRootId)
    {
        if (SourceRootId.IsValid() && SourceRootId != TargetRootId && Entry.ParentId == SourceRootId)
        {
            Entry.ParentId = TargetRootId;
        }
    }

    void AppendEntryList(FString& Lines, const TCHAR* Label,
        const TMap<FGuid, const FScenecapsEntry*>& Entries, bool& bAnyDifference)
    {
        for (const TPair<FGuid, const FScenecapsEntry*>& Pair : Entries)
        {
            Lines += FString::Printf(TEXT("  [%s] 条目 %s  \"%s\"\n"),
                Label, *Pair.Key.ToString(), *Pair.Value->DisplayName);
            bAnyDifference = true;
        }
    }

    void AppendOverrideList(FString& Lines, const TCHAR* Label,
        const TMap<FGuid, const FScenecapsEntryOverride*>& Overrides, bool& bAnyDifference)
    {
        for (const TPair<FGuid, const FScenecapsEntryOverride*>& Pair : Overrides)
        {
            Lines += FString::Printf(TEXT("      [%s] 覆盖 %s  \"%s\"\n"),
                Label, *Pair.Key.ToString(), *Pair.Value->DisplayName);
            bAnyDifference = true;
        }
    }

    /** 把 JSON 条目记录应用到 Target 的 Entries；bOnlyExisting=true 时仅修改已存在条目 */
    void ApplyEntryRecords(UScenecapsAsset* Target, const TArray<TSharedPtr<FJsonValue>>& Records,
        bool bOnlyExisting, const FGuid& SourceRootId, bool& bChanged)
    {
        const UScriptStruct* EntryStruct = FScenecapsEntry::StaticStruct();
        for (const TSharedPtr<FJsonValue>& Value : Records)
        {
            const TSharedPtr<FJsonObject> Object = Value->AsObject();
            if (!Object.IsValid())
            {
                continue;
            }

            FString IdText;
            FGuid EntryId;
            if (!Object->TryGetStringField(TEXT("EntryId"), IdText)
                || !FGuid::Parse(IdText, EntryId) || !EntryId.IsValid())
            {
                continue;
            }

            int32 FoundIndex = INDEX_NONE;
            for (int32 Index = 0; Index < Target->Entries.Num(); ++Index)
            {
                if (Target->Entries[Index].EntryId == EntryId)
                {
                    FoundIndex = Index;
                    break;
                }
            }

            if (FoundIndex == INDEX_NONE)
            {
                if (bOnlyExisting)
                {
                    continue;
                }
                FScenecapsEntry NewEntry;
                NewEntry.EntryId = EntryId;
                // 反序列化失败时跳过该记录，不追加不完整条目
                if (!DeserializeStruct(Object, EntryStruct, &NewEntry, Target))
                {
                    continue;
                }
                RemapRootParent(NewEntry, SourceRootId, Target->RootId);
                Target->Entries.Add(MoveTemp(NewEntry));
                bChanged = true;
            }
            else if (bOnlyExisting)
            {
                FScenecapsEntry Patched = Target->Entries[FoundIndex];
                if (DeserializeStruct(Object, EntryStruct, &Patched, Target))
                {
                    RemapRootParent(Patched, SourceRootId, Target->RootId);
                    if (!StructsEqual(EntryStruct, &Target->Entries[FoundIndex], &Patched))
                    {
                        Target->Entries[FoundIndex] = MoveTemp(Patched);
                        bChanged = true;
                    }
                }
            }
        }
    }

    /** 把 JSON 变体记录应用到 Target 的 Variants；bOnlyExisting=true 时仅修改已存在变体 */
    void ApplyVariantRecords(UScenecapsAsset* Target, const TArray<TSharedPtr<FJsonValue>>& Records,
        bool bOnlyExisting, bool& bChanged)
    {
        const UScriptStruct* VariantStruct = FScenecapsVariant::StaticStruct();
        for (const TSharedPtr<FJsonValue>& Value : Records)
        {
            const TSharedPtr<FJsonObject> Object = Value->AsObject();
            if (!Object.IsValid())
            {
                continue;
            }

            FString NameText;
            if (!Object->TryGetStringField(TEXT("Name"), NameText) || NameText.IsEmpty())
            {
                continue;
            }
            const FName VariantName(*NameText);

            int32 FoundIndex = INDEX_NONE;
            for (int32 Index = 0; Index < Target->Variants.Num(); ++Index)
            {
                if (Target->Variants[Index].Name == VariantName)
                {
                    FoundIndex = Index;
                    break;
                }
            }

            if (FoundIndex == INDEX_NONE)
            {
                if (bOnlyExisting)
                {
                    continue;
                }
                FScenecapsVariant NewVariant;
                NewVariant.Name = VariantName;
                // 反序列化失败时跳过该记录，不追加不完整变体
                if (!DeserializeStruct(Object, VariantStruct, &NewVariant, Target))
                {
                    continue;
                }
                Target->Variants.Add(MoveTemp(NewVariant));
                bChanged = true;
            }
            else if (bOnlyExisting)
            {
                FScenecapsVariant Patched = Target->Variants[FoundIndex];
                if (DeserializeStruct(Object, VariantStruct, &Patched, Target)
                    && !StructsEqual(VariantStruct, &Target->Variants[FoundIndex], &Patched))
                {
                    Target->Variants[FoundIndex] = MoveTemp(Patched);
                    bChanged = true;
                }
            }
        }
    }
}

FString FScenecapsAssetDiffUtils::BuildTextDiff(const UScenecapsAsset* A, const UScenecapsAsset* B)
{
    FString Lines = TEXT("=== Scenecaps 资产结构化差异 ===\n");
    Lines += FString::Printf(TEXT("旧: %s\n新: %s\n"),
        A ? *A->GetPathName() : TEXT("<空>"), B ? *B->GetPathName() : TEXT("<空>"));

    TMap<FGuid, const FScenecapsEntry*> OldEntries;
    TMap<FGuid, const FScenecapsEntry*> NewEntries;
    if (A)
    {
        for (const FScenecapsEntry& Entry : A->Entries)
        {
            OldEntries.Add(Entry.EntryId, &Entry);
        }
    }
    if (B)
    {
        for (const FScenecapsEntry& Entry : B->Entries)
        {
            NewEntries.Add(Entry.EntryId, &Entry);
        }
    }

    bool bAnyDifference = false;
    Lines += TEXT("\n[条目]\n");
    TMap<FGuid, const FScenecapsEntry*> AddedEntries;
    TMap<FGuid, const FScenecapsEntry*> RemovedEntries;
    for (const TPair<FGuid, const FScenecapsEntry*>& Pair : NewEntries)
    {
        if (!OldEntries.Contains(Pair.Key))
        {
            AddedEntries.Add(Pair.Key, Pair.Value);
        }
    }
    for (const TPair<FGuid, const FScenecapsEntry*>& Pair : OldEntries)
    {
        if (!NewEntries.Contains(Pair.Key))
        {
            RemovedEntries.Add(Pair.Key, Pair.Value);
        }
    }
    AppendEntryList(Lines, TEXT("+"), AddedEntries, bAnyDifference);
    AppendEntryList(Lines, TEXT("-"), RemovedEntries, bAnyDifference);

    // Overrides 是变体的嵌套字段，单独比较以便列出更细粒度的覆盖差异
    static const TSet<FName> VariantSkippedFields { FName(TEXT("Overrides")) };
    for (const TPair<FGuid, const FScenecapsEntry*>& Pair : NewEntries)
    {
        const FScenecapsEntry* OldEntry = OldEntries.FindRef(Pair.Key);
        if (!OldEntry)
        {
            continue;
        }

        const TArray<FString> Changes = CollectChangedFields(
            FScenecapsEntry::StaticStruct(), OldEntry, Pair.Value);
        if (Changes.Num() > 0)
        {
            Lines += FString::Printf(TEXT("  [~] 条目 %s  \"%s\"\n"),
                *Pair.Key.ToString(), *Pair.Value->DisplayName);
            for (const FString& Change : Changes)
            {
                Lines += TEXT("      ") + Change + TEXT("\n");
            }
            bAnyDifference = true;
        }
    }

    Lines += TEXT("\n[变体]\n");
    TMap<FName, const FScenecapsVariant*> OldVariants;
    TMap<FName, const FScenecapsVariant*> NewVariants;
    if (A)
    {
        for (const FScenecapsVariant& Variant : A->Variants)
        {
            OldVariants.Add(Variant.Name, &Variant);
        }
    }
    if (B)
    {
        for (const FScenecapsVariant& Variant : B->Variants)
        {
            NewVariants.Add(Variant.Name, &Variant);
        }
    }

    for (const TPair<FName, const FScenecapsVariant*>& Pair : NewVariants)
    {
        if (!OldVariants.Contains(Pair.Key))
        {
            Lines += FString::Printf(TEXT("  [+] 变体 %s\n"), *Pair.Key.ToString());
            bAnyDifference = true;
        }
    }
    for (const TPair<FName, const FScenecapsVariant*>& Pair : OldVariants)
    {
        if (!NewVariants.Contains(Pair.Key))
        {
            Lines += FString::Printf(TEXT("  [-] 变体 %s\n"), *Pair.Key.ToString());
            bAnyDifference = true;
        }
    }

    for (const TPair<FName, const FScenecapsVariant*>& Pair : NewVariants)
    {
        const FScenecapsVariant* OldVariant = OldVariants.FindRef(Pair.Key);
        if (!OldVariant)
        {
            continue;
        }

        const TArray<FString> FieldChanges = CollectChangedFields(
            FScenecapsVariant::StaticStruct(), OldVariant, Pair.Value, VariantSkippedFields);
        if (FieldChanges.Num() > 0)
        {
            Lines += FString::Printf(TEXT("  [~] 变体 %s\n"), *Pair.Key.ToString());
            for (const FString& Change : FieldChanges)
            {
                Lines += TEXT("      ") + Change + TEXT("\n");
            }
            bAnyDifference = true;
        }

        TMap<FGuid, const FScenecapsEntryOverride*> OldOverrides;
        TMap<FGuid, const FScenecapsEntryOverride*> NewOverrides;
        for (const FScenecapsEntryOverride& Override : OldVariant->Overrides)
        {
            OldOverrides.Add(Override.EntryId, &Override);
        }
        for (const FScenecapsEntryOverride& Override : Pair.Value->Overrides)
        {
            NewOverrides.Add(Override.EntryId, &Override);
        }

        TMap<FGuid, const FScenecapsEntryOverride*> AddedOverrides;
        TMap<FGuid, const FScenecapsEntryOverride*> RemovedOverrides;
        for (const TPair<FGuid, const FScenecapsEntryOverride*>& OverridePair : NewOverrides)
        {
            if (!OldOverrides.Contains(OverridePair.Key))
            {
                AddedOverrides.Add(OverridePair.Key, OverridePair.Value);
            }
        }
        for (const TPair<FGuid, const FScenecapsEntryOverride*>& OverridePair : OldOverrides)
        {
            if (!NewOverrides.Contains(OverridePair.Key))
            {
                RemovedOverrides.Add(OverridePair.Key, OverridePair.Value);
            }
        }
        AppendOverrideList(Lines, TEXT("+"), AddedOverrides, bAnyDifference);
        AppendOverrideList(Lines, TEXT("-"), RemovedOverrides, bAnyDifference);

        for (const TPair<FGuid, const FScenecapsEntryOverride*>& OverridePair : NewOverrides)
        {
            const FScenecapsEntryOverride* OldOverride = OldOverrides.FindRef(OverridePair.Key);
            if (!OldOverride)
            {
                continue;
            }

            const TArray<FString> OverrideChanges = CollectChangedFields(
                FScenecapsEntryOverride::StaticStruct(), OldOverride, OverridePair.Value);
            if (OverrideChanges.Num() > 0)
            {
                Lines += FString::Printf(TEXT("      [~] 覆盖 %s  \"%s\"\n"),
                    *OverridePair.Key.ToString(), *OverridePair.Value->DisplayName);
                for (const FString& Change : OverrideChanges)
                {
                    Lines += TEXT("          ") + Change + TEXT("\n");
                }
                bAnyDifference = true;
            }
        }
    }

    if (!bAnyDifference)
    {
        Lines += TEXT("  (无差异)\n");
    }
    return Lines;
}

bool FScenecapsAssetDiffUtils::MergeInto(UScenecapsAsset* Target, const UScenecapsAsset* Source, bool bPreferSource)
{
    if (!Target || !Source || Target == Source)
    {
        return false;
    }

    bool bChanged = false;
    const UScriptStruct* EntryStruct = FScenecapsEntry::StaticStruct();

    // 条目：按 EntryId 匹配，Source 独有则追加
    TMap<FGuid, int32> TargetEntries;
    for (int32 Index = 0; Index < Target->Entries.Num(); ++Index)
    {
        TargetEntries.Add(Target->Entries[Index].EntryId, Index);
    }
    for (const FScenecapsEntry& SourceEntry : Source->Entries)
    {
        const int32* FoundIndex = TargetEntries.Find(SourceEntry.EntryId);
        if (!FoundIndex)
        {
            FScenecapsEntry MergedEntry = SourceEntry;
            // 源根节点与目标根节点不同时，顶层条目的父级改挂到目标根节点
            RemapRootParent(MergedEntry, Source->RootId, Target->RootId);
            Target->Entries.Add(MoveTemp(MergedEntry));
            TargetEntries.Add(SourceEntry.EntryId, Target->Entries.Num() - 1);
            bChanged = true;
        }
        else if (bPreferSource && !StructsEqual(EntryStruct, &Target->Entries[*FoundIndex], &SourceEntry))
        {
            FScenecapsEntry MergedEntry = SourceEntry;
            RemapRootParent(MergedEntry, Source->RootId, Target->RootId);
            Target->Entries[*FoundIndex] = MoveTemp(MergedEntry);
            bChanged = true;
        }
    }

    // 变体：按 Name 匹配；已有变体再按 EntryId 合并稀疏覆盖，保留 Target 独有的覆盖
    const UScriptStruct* VariantStruct = FScenecapsVariant::StaticStruct();
    const UScriptStruct* OverrideStruct = FScenecapsEntryOverride::StaticStruct();
    TMap<FName, int32> TargetVariants;
    for (int32 Index = 0; Index < Target->Variants.Num(); ++Index)
    {
        TargetVariants.Add(Target->Variants[Index].Name, Index);
    }
    for (const FScenecapsVariant& SourceVariant : Source->Variants)
    {
        const int32* FoundIndex = TargetVariants.Find(SourceVariant.Name);
        if (!FoundIndex)
        {
            Target->Variants.Add(SourceVariant);
            TargetVariants.Add(SourceVariant.Name, Target->Variants.Num() - 1);
            bChanged = true;
            continue;
        }
        FScenecapsVariant& TargetVariant = Target->Variants[*FoundIndex];
        if (bPreferSource && !StructsEqual(VariantStruct, &TargetVariant, &SourceVariant))
        {
            // 描述与父变体等简单字段以 Source 为准，Overrides 另行合并
            if (!TargetVariant.Description.EqualTo(SourceVariant.Description))
            {
                TargetVariant.Description = SourceVariant.Description;
                bChanged = true;
            }
            if (TargetVariant.ParentVariant != SourceVariant.ParentVariant)
            {
                TargetVariant.ParentVariant = SourceVariant.ParentVariant;
                bChanged = true;
            }
        }

        TMap<FGuid, int32> TargetOverrides;
        for (int32 Index = 0; Index < TargetVariant.Overrides.Num(); ++Index)
        {
            TargetOverrides.Add(TargetVariant.Overrides[Index].EntryId, Index);
        }
        for (const FScenecapsEntryOverride& SourceOverride : SourceVariant.Overrides)
        {
            const int32* OverrideIndex = TargetOverrides.Find(SourceOverride.EntryId);
            if (!OverrideIndex)
            {
                TargetVariant.Overrides.Add(SourceOverride);
                TargetOverrides.Add(SourceOverride.EntryId, TargetVariant.Overrides.Num() - 1);
                bChanged = true;
            }
            // 仅 bPreferSource 时覆盖已有项；无论偏好如何，源独有覆盖都要追加
            else if (bPreferSource && !StructsEqual(OverrideStruct, &TargetVariant.Overrides[*OverrideIndex], &SourceOverride))
            {
                TargetVariant.Overrides[*OverrideIndex] = SourceOverride;
                bChanged = true;
            }
        }
    }

    if (bChanged)
    {
        Target->MarkPackageDirty();
    }
    return bChanged;
}

bool FScenecapsAssetDiffUtils::ExportDiffToJson(const UScenecapsAsset* A, const UScenecapsAsset* B, const FString& OutPath)
{
    if (OutPath.IsEmpty())
    {
        return false;
    }

    TMap<FGuid, const FScenecapsEntry*> OldEntries;
    TMap<FGuid, const FScenecapsEntry*> NewEntries;
    if (A)
    {
        for (const FScenecapsEntry& Entry : A->Entries)
        {
            OldEntries.Add(Entry.EntryId, &Entry);
        }
    }
    if (B)
    {
        for (const FScenecapsEntry& Entry : B->Entries)
        {
            NewEntries.Add(Entry.EntryId, &Entry);
        }
    }

    const UScriptStruct* EntryStruct = FScenecapsEntry::StaticStruct();
    const UScriptStruct* VariantStruct = FScenecapsVariant::StaticStruct();
    TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("Format"), TEXT("ScenecapsDiff"));
    Root->SetNumberField(TEXT("Version"), 1);
    Root->SetStringField(TEXT("OldAsset"), A ? A->GetPathName() : FString());
    Root->SetStringField(TEXT("NewAsset"), B ? B->GetPathName() : FString());
    // 记录差异来源（NewAsset）的根节点 Id，供应用时把顶层条目的父级重映射到目标根节点
    Root->SetStringField(TEXT("RootId"), B ? B->RootId.ToString() : FString());

    TArray<TSharedPtr<FJsonValue>> AddedEntries;
    TArray<TSharedPtr<FJsonValue>> RemovedEntries;
    TArray<TSharedPtr<FJsonValue>> ModifiedEntries;
    for (const TPair<FGuid, const FScenecapsEntry*>& Pair : NewEntries)
    {
        const FScenecapsEntry* OldEntry = OldEntries.FindRef(Pair.Key);
        if (!OldEntry)
        {
            AddedEntries.Add(MakeShared<FJsonValueObject>(SerializeStruct(EntryStruct, Pair.Value)));
        }
        else if (!StructsEqual(EntryStruct, OldEntry, Pair.Value))
        {
            ModifiedEntries.Add(MakeShared<FJsonValueObject>(SerializeStruct(EntryStruct, Pair.Value)));
        }
    }
    for (const TPair<FGuid, const FScenecapsEntry*>& Pair : OldEntries)
    {
        if (!NewEntries.Contains(Pair.Key))
        {
            RemovedEntries.Add(MakeShared<FJsonValueString>(Pair.Key.ToString()));
        }
    }

    TSharedPtr<FJsonObject> EntryDiff = MakeShared<FJsonObject>();
    EntryDiff->SetArrayField(TEXT("Added"), AddedEntries);
    EntryDiff->SetArrayField(TEXT("Removed"), RemovedEntries);
    EntryDiff->SetArrayField(TEXT("Modified"), ModifiedEntries);
    Root->SetObjectField(TEXT("Entries"), EntryDiff);

    TMap<FName, const FScenecapsVariant*> OldVariants;
    TMap<FName, const FScenecapsVariant*> NewVariants;
    if (A)
    {
        for (const FScenecapsVariant& Variant : A->Variants)
        {
            OldVariants.Add(Variant.Name, &Variant);
        }
    }
    if (B)
    {
        for (const FScenecapsVariant& Variant : B->Variants)
        {
            NewVariants.Add(Variant.Name, &Variant);
        }
    }

    TArray<TSharedPtr<FJsonValue>> AddedVariants;
    TArray<TSharedPtr<FJsonValue>> RemovedVariants;
    TArray<TSharedPtr<FJsonValue>> ModifiedVariants;
    for (const TPair<FName, const FScenecapsVariant*>& Pair : NewVariants)
    {
        const FScenecapsVariant* OldVariant = OldVariants.FindRef(Pair.Key);
        if (!OldVariant)
        {
            AddedVariants.Add(MakeShared<FJsonValueObject>(SerializeStruct(VariantStruct, Pair.Value)));
        }
        else if (!StructsEqual(VariantStruct, OldVariant, Pair.Value))
        {
            ModifiedVariants.Add(MakeShared<FJsonValueObject>(SerializeStruct(VariantStruct, Pair.Value)));
        }
    }
    for (const TPair<FName, const FScenecapsVariant*>& Pair : OldVariants)
    {
        if (!NewVariants.Contains(Pair.Key))
        {
            RemovedVariants.Add(MakeShared<FJsonValueString>(Pair.Key.ToString()));
        }
    }

    TSharedPtr<FJsonObject> VariantDiff = MakeShared<FJsonObject>();
    VariantDiff->SetArrayField(TEXT("Added"), AddedVariants);
    VariantDiff->SetArrayField(TEXT("Removed"), RemovedVariants);
    VariantDiff->SetArrayField(TEXT("Modified"), ModifiedVariants);
    Root->SetObjectField(TEXT("Variants"), VariantDiff);

    FString JsonText;
    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonText);
    if (!FJsonSerializer::Serialize(Root, Writer))
    {
        return false;
    }

    const FString Directory = FPaths::GetPath(OutPath);
    if (!Directory.IsEmpty())
    {
        IFileManager::Get().MakeDirectory(*Directory, true);
    }
    return FFileHelper::SaveStringToFile(JsonText, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool FScenecapsAssetDiffUtils::ApplyDiffFromJson(UScenecapsAsset* Target, const FString& InPath)
{
    if (!Target || InPath.IsEmpty())
    {
        return false;
    }

    FString JsonText;
    if (!FFileHelper::LoadFileToString(JsonText, *InPath))
    {
        return false;
    }

    TSharedPtr<FJsonObject> Root;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
    {
        return false;
    }

    FString Format;
    int32 Version = 0;
    if (!Root->TryGetStringField(TEXT("Format"), Format) || Format != TEXT("ScenecapsDiff")
        || !Root->TryGetNumberField(TEXT("Version"), Version) || Version != 1)
    {
        return false;
    }

    bool bChanged = false;
    TSet<FGuid> DeletedEntryIds;

    // 导出端写入的是差异来源（NewAsset）的 RootId；旧版 JSON 无此字段时跳过父级重映射
    FGuid SourceRootId;
    FString SourceRootIdText;
    if (Root->TryGetStringField(TEXT("RootId"), SourceRootIdText))
    {
        FGuid::Parse(SourceRootIdText, SourceRootId);
    }

    const TSharedPtr<FJsonObject>* EntryDiff = nullptr;
    if (Root->TryGetObjectField(TEXT("Entries"), EntryDiff) && EntryDiff && EntryDiff->IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* Removed = nullptr;
        if ((*EntryDiff)->TryGetArrayField(TEXT("Removed"), Removed) && Removed)
        {
            for (const TSharedPtr<FJsonValue>& Value : *Removed)
            {
                FGuid EntryId;
                if (!FGuid::Parse(Value->AsString(), EntryId))
                {
                    continue;
                }
                DeletedEntryIds.Add(EntryId);
                for (int32 Index = Target->Entries.Num() - 1; Index >= 0; --Index)
                {
                    if (Target->Entries[Index].EntryId == EntryId)
                    {
                        Target->Entries.RemoveAt(Index);
                        bChanged = true;
                    }
                }
            }
        }

        const TArray<TSharedPtr<FJsonValue>>* Added = nullptr;
        if ((*EntryDiff)->TryGetArrayField(TEXT("Added"), Added) && Added)
        {
            ApplyEntryRecords(Target, *Added, false, SourceRootId, bChanged);
        }
        const TArray<TSharedPtr<FJsonValue>>* Modified = nullptr;
        if ((*EntryDiff)->TryGetArrayField(TEXT("Modified"), Modified) && Modified)
        {
            ApplyEntryRecords(Target, *Modified, true, SourceRootId, bChanged);
        }
    }

    const TSharedPtr<FJsonObject>* VariantDiff = nullptr;
    if (Root->TryGetObjectField(TEXT("Variants"), VariantDiff) && VariantDiff && VariantDiff->IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* Removed = nullptr;
        if ((*VariantDiff)->TryGetArrayField(TEXT("Removed"), Removed) && Removed)
        {
            for (const TSharedPtr<FJsonValue>& Value : *Removed)
            {
                const FName VariantName(*Value->AsString());
                for (int32 Index = Target->Variants.Num() - 1; Index >= 0; --Index)
                {
                    if (Target->Variants[Index].Name == VariantName)
                    {
                        Target->Variants.RemoveAt(Index);
                        bChanged = true;
                    }
                }
            }
        }

        const TArray<TSharedPtr<FJsonValue>>* Added = nullptr;
        if ((*VariantDiff)->TryGetArrayField(TEXT("Added"), Added) && Added)
        {
            ApplyVariantRecords(Target, *Added, false, bChanged);
        }
        const TArray<TSharedPtr<FJsonValue>>* Modified = nullptr;
        if ((*VariantDiff)->TryGetArrayField(TEXT("Modified"), Modified) && Modified)
        {
            ApplyVariantRecords(Target, *Modified, true, bChanged);
        }
    }

    // 删除条目后，清理所有变体中引用该 EntryId 的过时覆盖
    if (DeletedEntryIds.Num() > 0)
    {
        for (FScenecapsVariant& Variant : Target->Variants)
        {
            const int32 OldNum = Variant.Overrides.Num();
            Variant.Overrides.RemoveAll([&DeletedEntryIds](const FScenecapsEntryOverride& Override)
            {
                return DeletedEntryIds.Contains(Override.EntryId);
            });
            if (Variant.Overrides.Num() != OldNum)
            {
                bChanged = true;
            }
        }
    }

    if (bChanged)
    {
        Target->MarkPackageDirty();
    }
    return bChanged;
}
