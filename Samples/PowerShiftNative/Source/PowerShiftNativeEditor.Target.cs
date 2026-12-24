using UnrealBuildTool;

public class PowerShiftNativeEditorTarget : TargetRules
{
    public PowerShiftNativeEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("PowerShiftNative");
    }
}
