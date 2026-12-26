#requires -Version 7.2
# Copied next to the generated OrbitBridge.uplugin. UBT executes this in a child
# process for game builds before it expands the module's runtime dependencies.
[CmdletBinding()]
param([Parameter(Mandatory)][string] $Project, [Parameter(Mandatory)][string] $Kind)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if ($Kind -notin 'Game','Client','Server' -or $env:ORBIT_UHT_RUN) { return }
$uproject = Get-Item -LiteralPath $Project
$root = $uproject.DirectoryName
$name = $uproject.BaseName
$work = "$root/Intermediate/UnrealNet"
$stage = [IO.Path]::GetFullPath("$work/Runtime/$Kind")
if ($env:UNREALNET_PREPARED_RUNTIME -eq $stage) { return }

$config = "$work/Stage.json"
if (![IO.File]::Exists($config)) { throw 'Missing UnrealNet build tools. Close the editor and run prepare.' }
$tools = Get-Content -LiteralPath $config -Raw | ConvertFrom-Json
$sdkRoot = $tools.Sdk
if (![IO.File]::Exists("$sdkRoot/unreal-net.ps1") -or ![IO.File]::Exists($tools.DotNet)) {
    throw 'UnrealNet or .NET 11 moved. Close the editor and run prepare with the current SDK.'
}
# UBT can place its own .NET 10 SDK at the head of PATH and set DOTNET_ROOT.
$env:DOTNET_ROOT_X64 = $env:DOTNET_ROOT = [IO.Path]::GetDirectoryName($tools.DotNet)
$env:PATH = "$env:DOTNET_ROOT;$env:PATH"
$env:MSBuildSDKsPath = $null
$env:MSBUILD_EXE_PATH = $null
Push-Location -LiteralPath $root
try {
    $lock = [IO.File]::Open("$work/Command.lock", 'OpenOrCreate', 'ReadWrite', 'None')
    try {
        $editorMode = $false
        $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
        $gameProject = "$root/Managed/$name.csproj"
        $artifacts = & "$sdkRoot/Tools/CLI/BuildCache.ps1" "$work/Build"
        $exporter = "$artifacts/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
        if (![IO.File]::Exists($exporter) -or ![IO.File]::Exists("$work/References/Orbit.Bindings.dll")) {
            throw 'Missing UnrealNet reference assemblies. Close the editor and run prepare.'
        }
        . "$sdkRoot/Tools/CLI/Build.ps1"
        . "$sdkRoot/Tools/CLI/Features.ps1"
        . "$sdkRoot/Tools/CLI/Generate.ps1"
        $features = @(Get-UnrealNetFeatureGraph)
        $generated = "$root/Content/UnrealNet/Generated"
        if ($features.Count -or ([IO.Directory]::Exists($generated) -and
            (Get-ChildItem -LiteralPath $generated -File -Filter 'CS_*'))) {
            throw 'Feature chunks and generated Blueprint factories require the UnrealNet cook step. Use unreal-net.ps1 build (or server).'
        }
        # Do not invoke UBT recursively. Method-only edits can ship immediately,
        # but new reflection declarations require another generation pass first.
        Build-UnrealNetModule 1
        Export-UnrealNetScripts 1 "$work/StageCheck"
        if ((Get-FileHash -LiteralPath "$work/StageCheck/$header").Hash -cne (Get-FileHash -LiteralPath "$root/$header").Hash) {
            throw 'C# reflection declarations changed. Close the editor and run prepare, or use unreal-net.ps1 build.'
        }
        Publish-UnrealNetRuntimeFiles -OutputDir $stage -Server:($Kind -eq 'Server')
    } finally { $lock.Dispose() }
} finally { Pop-Location }
