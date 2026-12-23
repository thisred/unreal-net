using UnrealBuildTool;

public class OrbitBridgeEditor : ModuleRules
{
    public OrbitBridgeEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "OrbitBridge", "Slate", "SlateCore", "PropertyEditor",
            "EditorWidgets", "Kismet", "UnrealEd", "GraphEditor", "BlueprintGraph", "InputCore"
        });
    }
}
