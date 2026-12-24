using UnrealBuildTool;

public class PowerShiftNative : ModuleRules
{
    public PowerShiftNative(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "InputCore", "ApplicationCore", "EnhancedInput",
            "PhysicsCore", "UMG", "Slate", "SlateCore"
        });
        PrivateDefinitions.Add("POWER_MANAGED=0");
    }
}
