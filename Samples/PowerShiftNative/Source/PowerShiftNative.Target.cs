using UnrealBuildTool;

public class PowerShiftNativeTarget : TargetRules
{
    public PowerShiftNativeTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("PowerShiftNative");
    }
}
