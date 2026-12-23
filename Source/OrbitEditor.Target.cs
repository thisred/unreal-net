using UnrealBuildTool;

public class OrbitEditorTarget : TargetRules
{
    public OrbitEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V6;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_7;
        ExtraModuleNames.Add("Orbit");
    }
}
