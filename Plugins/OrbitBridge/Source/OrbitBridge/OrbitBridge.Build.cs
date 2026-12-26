using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

public class OrbitBridge : ModuleRules
{
    public OrbitBridge(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags", "UMG", "MovieScene", "NetCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "SlateCore", "PhysicsCore", "InputCore", "EnhancedInput", "ApplicationCore", "AIModule", "GameplayTasks", "NavigationSystem" });

        string header = Path.Combine(ModuleDirectory, "Public", "OrbitScriptTypes.h");
        if (File.Exists(header))
        {
            ExternalDependencies.Add(header);
            const string prefix = "// OrbitBaseModule ";
            foreach (string line in File.ReadLines(header))
            {
                if (line.StartsWith("#include \"OrbitScriptTypes.generated.h\"", StringComparison.Ordinal)) break;
                if (!line.StartsWith(prefix, StringComparison.Ordinal)) continue;
                string module = line.Substring(prefix.Length);
                if (module.Length == 0 || !module.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
                    throw new BuildException("Invalid generated native base module.");
                if (!PublicDependencyModuleNames.Contains(module)) PublicDependencyModuleNames.Add(module);
            }
        }

        PrivateDefinitions.Add("ORBIT_WITH_COMMONUI=" + (PublicDependencyModuleNames.Contains("CommonUI") ? "1" : "0"));
        bool viewModels = PublicDependencyModuleNames.Contains("ModelViewViewModel");
        if (viewModels) PublicDependencyModuleNames.Add("FieldNotification");
        PrivateDefinitions.Add("ORBIT_WITH_MVVM=" + (viewModels ? "1" : "0"));
        PrivateDefinitions.Add("ORBIT_WITH_GAS=" + (PublicDependencyModuleNames.Contains("GameplayAbilities") ? "1" : "0"));

        if (target.Platform == UnrealTargetPlatform.IOS)
        {
            if (target.Architecture != UnrealArch.Arm64)
            {
                throw new BuildException("Orbit's UE runtime is staged for ios-arm64 devices only.");
            }
            AddIosRuntime();
        }
        else if (target.Platform == UnrealTargetPlatform.Win64)
        {
            if (File.Exists(Path.Combine(PluginDirectory, ".unreal-net")))
            {
                if (target.bBuildEditor)
                {
                    PrivateDefinitions.Add("UNREALNET_EDITOR_HOST=1");
                }
                else if (target.Type == TargetType.Game || target.Type == TargetType.Client || target.Type == TargetType.Server)
                {
                    // The generated plugin's pre-build step publishes a player host into this
                    // target-specific directory. Never stage editor code, PDBs or PIE patches.
                    string source = "$(ProjectDir)/Intermediate/UnrealNet/Runtime/" + target.Type + "/";
                    foreach (string file in new[] { "Orbit.Host.dll", "Orbit.Host.deps.json", "Orbit.Host.runtimeconfig.json",
                        "Orbit.Bindings.dll", "Orbit.Contracts.dll", "Orbit.Game.dll" })
                    {
                        RuntimeDependencies.Add("$(TargetOutputDir)/Managed/" + file, source + "Managed/" + file, StagedFileType.NonUFS);
                    }
                    RuntimeDependencies.Add("$(TargetOutputDir)/DotNet/...", source + "DotNet/...", StagedFileType.NonUFS);
                }
            }
            AddWindowsHost();
        }
    }

    private void AddIosRuntime()
    {
        string root = Path.Combine(PluginDirectory, "ThirdParty", "IOS");
        string managed = Path.Combine(root, "Managed");
        string frameworks = Path.Combine(root, "Frameworks");
        if (!File.Exists(Path.Combine(managed, "Orbit.Host.dll")) || !Directory.Exists(frameworks))
        {
            throw new BuildException("Missing Orbit iOS runtime. Run bash iOS/build-ue.sh first.");
        }

        PublicFrameworks.Add("Foundation");
        // Modern Xcode copies folder references outside UE's pak, preserving the host's bundle-relative paths.
        AdditionalBundleResources.Add(new BundleResource(managed));
        string[] paths = Directory.GetDirectories(frameworks, "*.framework");
        if (!File.Exists(Path.Combine(frameworks, "libcoreclr.framework", "libcoreclr"))
            || !File.Exists(Path.Combine(frameworks, "libcoreclr.framework", "System.Private.CoreLib.dll")))
        {
            throw new BuildException("Orbit requires libcoreclr.framework in {0}.", frameworks);
        }
        foreach (string path in paths.OrderBy(path => path, StringComparer.Ordinal))
        {
            string name = Path.GetFileNameWithoutExtension(path);
            PublicAdditionalFrameworks.Add(new Framework(name, path, Framework.FrameworkMode.Copy));
        }
    }

    private void AddWindowsHost()
    {
        // UAT can set DOTNET_ROOT to UE's own build SDK.
        string[] installs =
        {
            Environment.GetEnvironmentVariable("DOTNET_ROOT_X64"),
            Environment.GetEnvironmentVariable("DOTNET_ROOT"),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "dotnet")
        };
        string native = installs.Where(root => !string.IsNullOrWhiteSpace(root))
            .Select(root => Path.Combine(root, "packs", "Microsoft.NETCore.App.Host.win-x64"))
            .Where(Directory.Exists)
            .SelectMany(pack => Directory.EnumerateDirectories(pack, "11.0.*"))
            .Where(dir => Version.TryParse(Path.GetFileName(dir), out _))
            .OrderByDescending(dir => Version.Parse(Path.GetFileName(dir)))
            .Select(dir => Path.Combine(dir, "runtimes", "win-x64", "native"))
            .FirstOrDefault(dir => File.Exists(Path.Combine(dir, "hostfxr.h")));
        PrivateIncludePaths.Add(native ?? throw new BuildException("Orbit requires the .NET 11 x64 host pack."));
    }
}
