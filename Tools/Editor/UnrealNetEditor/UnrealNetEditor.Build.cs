using UnrealBuildTool;

public class UnrealNetEditor : ModuleRules
{
    public UnrealNetEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "OrbitBridge", "Slate", "SlateCore",
            "ToolMenus", "ToolWidgets", "UnrealEd", "BlueprintGraph", "Json", "Kismet", "KismetCompiler", "AssetRegistry"
        });
    }
}
