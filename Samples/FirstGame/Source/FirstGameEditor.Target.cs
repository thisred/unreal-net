using UnrealBuildTool;

public class FirstGameEditorTarget : TargetRules
{
    public FirstGameEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V6;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_7;
        ExtraModuleNames.Add("FirstGame");
    }
}
