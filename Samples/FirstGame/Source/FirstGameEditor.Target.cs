using UnrealBuildTool;

public class FirstGameEditorTarget : TargetRules
{
    public FirstGameEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("FirstGame");
    }
}
