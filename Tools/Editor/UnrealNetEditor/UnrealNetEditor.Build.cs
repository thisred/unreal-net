using UnrealBuildTool;

public class UnrealNetEditor : ModuleRules
{
    public UnrealNetEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "GameplayTags", "OrbitBridge", "Slate", "SlateCore", "DirectoryWatcher", "InputCore",
            "ToolMenus", "ToolWidgets", "UnrealEd", "BlueprintGraph", "Json", "Kismet", "KismetCompiler", "AssetRegistry",
            "UMG", "UMGEditor", "MovieScene", "AIModule", "NavigationSystem", "GameplayTasks"
        });
    }
}
