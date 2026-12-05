using UnrealBuildTool;

public class ScenecapsEditor : ModuleRules
{
    public ScenecapsEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.NoPCHs;

        PublicDependencyModuleNames.AddRange(new string[] 
        { 
            "Core",
            "CoreUObject",
            "Engine",
            "Scenecaps",
            "AssetDefinition",
            "Slate",
            "SlateCore",
            "Renderer",
            "AssetRegistry"
        });

        PrivateDependencyModuleNames.AddRange(new string[] 
        { 
            "UnrealEd", 
            "EditorFramework", 
            "EditorWidgets", 
            "EditorStyle", 
            "AdvancedPreviewScene",
            "AssetTools",
            "PropertyEditor",
            "ToolMenus", 
            "LevelEditor", 
            "AppFramework", 
            "InputCore", 
            "ContentBrowser",
            "EditorScriptingUtilities",
            "Kismet",
            "Json",
            "Projects"
        });

        // PythonScriptPlugin 是可选插件：仅在编辑器构建且启用 Python 支持时才依赖，
        // 避免禁用该插件的工程项目因强依赖而无法构建。
        // Python API 层（UScenecapsPythonLibrary）不直接包含 Python 头文件，
        // 因此插件不可用时相关代码仍可正常编译。
        if (Target.bBuildEditor && Target.bCompilePython)
        {
            PrivateDependencyModuleNames.Add("PythonScriptPlugin");
        }
    }
}
