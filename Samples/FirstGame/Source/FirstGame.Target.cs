using UnrealBuildTool;

public class FirstGameTarget : TargetRules
{
    public FirstGameTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V6;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_7;
        ExtraModuleNames.Add("FirstGame");
    }
}
