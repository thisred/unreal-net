using UnrealBuildTool;

public class PowerShiftManaged : ModuleRules
{
    public PowerShiftManaged(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "OrbitBridge"
        });
    }
}
