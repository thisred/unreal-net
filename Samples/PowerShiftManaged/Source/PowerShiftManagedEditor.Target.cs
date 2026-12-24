using UnrealBuildTool;

public class PowerShiftManagedEditorTarget : TargetRules
{
    public PowerShiftManagedEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("PowerShiftManaged");
    }
}
