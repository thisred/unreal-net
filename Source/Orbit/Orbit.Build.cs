using UnrealBuildTool;

public class Orbit : ModuleRules
{
    public Orbit(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UMG" });
        PrivateDependencyModuleNames.AddRange(new[] { "OrbitBridge", "Slate", "SlateCore", "InputCore", "EngineSettings" });
    }
}
