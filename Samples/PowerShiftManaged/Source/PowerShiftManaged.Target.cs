using UnrealBuildTool;

public class PowerShiftManagedTarget : TargetRules
{
    public PowerShiftManagedTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("PowerShiftManaged");
    }
}
