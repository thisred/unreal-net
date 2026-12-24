using UnrealBuildTool;

public class FirstGameTarget : TargetRules
{
    public FirstGameTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("FirstGame");
    }
}
