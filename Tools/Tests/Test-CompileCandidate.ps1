#requires -Version 7.2
[CmdletBinding()]
param([string] $Bindings)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Exercise the actual CLI, C# compiler and script exporter without launching UE. Only
# the native module is a stand-in for the file hashed by prepare.
$sdk = (Resolve-Path "$PSScriptRoot/../..").Path
$cli = "$sdk/unreal-net.ps1"
$game = "$sdk/out/Candidate-$([guid]::NewGuid().ToString('N').Substring(0,8))/CandidateLab"
& $cli init $game
$work = "$game/Intermediate/UnrealNet"
& {
    # Reproduce a pinned SDK extracted inside a project's build directory.
    . "$sdk/Tools/CLI/Editor.ps1"
    $root = $game
    $uproject = Get-Item -LiteralPath "$root/CandidateLab.uproject"
    $sdkRoot = "$root/Intermediate/SDK/CacheTest"
    $Engine = "$root/Intermediate/MockEngine"
    foreach ($dir in 'Managed/Bindings','Managed/Contracts','Managed/Host','Tools/BehaviorGenerator',
        'Tools/CLI','Tools/Editor','Tools/Generator','Tools/UhtExport','Tools/ScriptExport',
        'Plugins/OrbitBridge/Source/OrbitBridge/Private','Managed/Host/obj','Managed/Host/Intermediate') {
        [void][IO.Directory]::CreateDirectory("$sdkRoot/$dir")
    }
    [void][IO.Directory]::CreateDirectory("$Engine/Engine/Build")
    [IO.File]::WriteAllText("$Engine/Engine/Build/Build.version",'{}')
    [IO.File]::WriteAllText("$sdkRoot/unreal-net.ps1",'# test')
    $cpp = "$sdkRoot/Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitManagedActor.cpp"
    [IO.File]::WriteAllText($cpp,'original')
    $stamp = Get-UnrealNetEditorInputs
    [IO.File]::WriteAllText($cpp,'patched')
    $updated = Get-UnrealNetEditorInputs
    if ($stamp -ceq $updated) { throw 'SDK patch under Intermediate was ignored.' }
    [IO.File]::WriteAllText("$sdkRoot/Managed/Host/obj/Auto.cs",'ignored')
    [IO.File]::WriteAllText("$sdkRoot/Managed/Host/Intermediate/Auto.cs",'ignored')
    if ($updated -cne (Get-UnrealNetEditorInputs)) { throw 'Compiler intermediates affected the editor stamp.' }
    Write-Host 'PASS SDK source stamp under Intermediate and build output exclusions.'
}
$artifacts = & "$sdk/Tools/CLI/BuildCache.ps1" "$work/Build"
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$player = "$game/Plugins/OrbitBridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll"
$header = "$game/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h"
foreach ($dir in "$work/References", "$managed/Patch", (Split-Path -Parent $player)) {
    [IO.Directory]::CreateDirectory($dir) | Out-Null
}
$options = @('-c', 'Release', '--nologo', '-v:q', '--artifacts-path', $artifacts)
if ($Bindings) { $options += "-p:OrbitBindingsFile=$((Resolve-Path -LiteralPath $Bindings).Path)" }
& dotnet build "$sdk/Tools/ScriptExport" -p:OrbitStandalone=true @options
if ($LASTEXITCODE) { throw 'Script exporter build failed.' }
& dotnet build "$sdk/Tools/BehaviorGenerator" @options
if ($LASTEXITCODE) { throw 'Source generator build failed.' }
$export = "$artifacts/bin/Orbit.ScriptExport/release"
Copy-Item -LiteralPath "$artifacts/bin/Orbit.BehaviorGenerator/release/Orbit.BehaviorGenerator.dll" -Destination "$work/References"
foreach ($dir in "$work/References", $managed) {
    Copy-Item -LiteralPath "$export/Orbit.Bindings.dll","$export/Orbit.Contracts.dll" -Destination $dir
}
& dotnet build "$game/Managed" -c Release -p:DebugType=embedded -p:EmbedAllSources=true --artifacts-path "$work/EditorGame1" --nologo -v:q
if ($LASTEXITCODE) { throw 'Game build failed.' }
Copy-Item -LiteralPath "$work/EditorGame1/bin/CandidateLab/release/Orbit.Game.dll" -Destination $managed
& dotnet "$export/Orbit.ScriptExport.dll" --assembly "$managed/Orbit.Game.dll" $game
if ($LASTEXITCODE) { throw 'Script export failed.' }
if (Test-Path -LiteralPath "$work/EditorIndex.json") { throw 'Normal assembly export produced an editor-only index.' }
$layout = (Get-FileHash -LiteralPath "$work/EditorTypes.json",$header).Hash
& dotnet "$export/Orbit.ScriptExport.dll" --assembly "$managed/Orbit.Game.dll" $game --index $game
if ($LASTEXITCODE -or (Compare-Object $layout (Get-FileHash -LiteralPath "$work/EditorTypes.json",$header).Hash)) {
    throw 'Generating an editor index changed reflection or the native header.'
}
Copy-Item -LiteralPath "$work/EditorTypes.json" -Destination "$managed/NativeTypes.json"
Copy-Item -LiteralPath "$work/EditorTypes.json","$work/EditorIndex.json" -Destination $managed
[IO.File]::WriteAllText($player, 'native module')
[IO.File]::WriteAllText("$managed/Patch/Orbit.Game.dll", 'previous patch')
& {
    $sdkRoot = $sdk
    $root = $game
    $uproject = Get-Item -LiteralPath "$root/CandidateLab.uproject"
    $name = $uproject.BaseName
    $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
    $bridge = "$root/Plugins/OrbitBridge"
    $bin = Split-Path -Parent $managed
    $editorMode = $true
    $features = @()
    $api = "$sdkRoot/Tools/Generator/Api.json"
    $automaticComponents = $true
    $stateFile = "$work/Editor.json"
    . "$sdkRoot/Tools/CLI/Project.ps1"
    . "$sdkRoot/Tools/CLI/Build.ps1"
    . "$sdkRoot/Tools/CLI/Features.ps1"
    . "$sdkRoot/Tools/CLI/Generate.ps1"
    . "$sdkRoot/Tools/CLI/Session.ps1"
    [IO.File]::WriteAllText("$bridge/.unreal-net", 'Test project')
    Install-UnrealNetBridge
    Install-UnrealNetHost
    $prepared = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json -AsHashtable
    $prepared.Remove('EditorIndexVersion')
    $prepared | ConvertTo-Json | Set-Content -LiteralPath $stateFile

    # Standard Package Project must build a release game and never ship Roslyn.
    $descriptor = Get-Content -LiteralPath "$bridge/OrbitBridge.uplugin" -Raw | ConvertFrom-Json
    if ($descriptor.PreBuildSteps.Win64[0] -notlike '*Stage.ps1*') { throw 'No Win64 pre-build step.' }
    & "$PSHOME/pwsh.exe" -NoProfile -NonInteractive -File "$bridge/Stage.ps1" -Project $uproject.FullName -Kind Game
    if ($LASTEXITCODE) { throw 'Failed to stage the game host.' }
    $folder = "$work/Runtime/Game/Managed"
    foreach ($path in (Get-UnrealNetHostFiles $folder).Values) {
        if (![IO.File]::Exists($path)) { throw "Missing $path" }
    }
    if ([IO.File]::Exists("$folder/Microsoft.CodeAnalysis.dll") -or
        (Get-FileHash -LiteralPath "$folder/Orbit.Host.dll").Hash -eq $prepared.Host -or
        (Get-FileHash -LiteralPath "$folder/Orbit.Game.dll").Hash -ne
            (Get-FileHash -LiteralPath "$work/Game1/bin/CandidateLab/release/Orbit.Game.dll").Hash) {
        throw 'Player staging reused the editor binaries.'
    }
    Write-Host 'PASS Win64 pre-build step, non-editor host and standalone runtime.'
}

function Test-Candidate([string] $Mode, [string] $Expected, [string] $Id = [guid]::NewGuid().ToString('N')) {
    $live = @("$managed/Orbit.Game.dll","$managed/Patch/Orbit.Game.dll","$managed/NativeTypes.json",
        "$managed/EditorTypes.json","$managed/EditorIndex.json")
    $before = (Get-FileHash -LiteralPath $live).Hash
    $stage = "$managed/Stage/$Id"
    $log = & "$PSHOME/pwsh.exe" -NoProfile -NonInteractive -File $cli $Mode $game -Candidate $Id 2>&1
    $status = $LASTEXITCODE
    $hints = @($log | Where-Object { "$_".StartsWith('[UnrealNet:') })
    if (Compare-Object $before (Get-FileHash -LiteralPath $live).Hash -SyncWindow 0) { throw 'Candidate touched active files.' }
    if ($Expected -eq 'CompilerError') {
        if (!$status -or $hints.Count -or (Test-Path -LiteralPath $stage) -or !($log -match 'CS\d{4}')) {
            throw "Expected ordinary C# diagnostics. Received $log"
        }
        return
    }
    if ($Expected) {
        if (!$status -or $hints.Count -ne 1 -or $hints[0] -cne $Expected -or (Test-Path -LiteralPath $stage)) {
            throw "Expected $Expected. Received $log"
        }
        return
    }
    $version = if ($Mode -eq 'compile') { 1 } else { 2 }
    if ($status -or $hints.Count -or
        (Get-FileHash "$stage/Orbit.Game.dll").Hash -ne (Get-FileHash "$work/EditorGame$version/bin/CandidateLab/release/Orbit.Game.dll").Hash -or
        (Get-FileHash "$stage/EditorIndex.json").Hash -ne (Get-FileHash "$work/Check/Intermediate/UnrealNet/EditorIndex.json").Hash -or
        (Get-FileHash "$stage/EditorTypes.json").Hash -ne (Get-FileHash "$work/Check/Intermediate/UnrealNet/EditorTypes.json").Hash) {
        throw "Bad staged $Mode. $log"
    }
}

function Publish-TestLayout {
    $id = [guid]::NewGuid().ToString('N')
    Test-Candidate compile '' $id
    # Simulate editor publication. PIE must compare with the active dynamic layout.
    Copy-Item -LiteralPath "$managed/Stage/$id/EditorTypes.json","$managed/Stage/$id/EditorIndex.json" -Destination $managed -Force
}

# A pre-index prepare cache must suggest the upgrade step instead of treating --index as a DLL.
Test-Candidate compile '[UnrealNet:Prepare] Editor tools changed. Close the editor and run prepare.'
$prepared = Get-Content -LiteralPath "$work/Editor.json" -Raw | ConvertFrom-Json -AsHashtable
$prepared.EditorIndexVersion = 1
$prepared.Remove('BlueprintContractVersion')
$prepared | ConvertTo-Json | Set-Content -LiteralPath "$work/Editor.json"
Test-Candidate patch '[UnrealNet:Prepare] Blueprint member compatibility information is missing or outdated. Close the editor and run prepare.'
$prepared.BlueprintContractVersion = 1
$prepared | ConvertTo-Json | Set-Content -LiteralPath "$work/Editor.json"
$config = "$managed/Orbit.Host.runtimeconfig.json"
$prior = [IO.File]::ReadAllBytes($config)
try {
    [IO.File]::WriteAllText($config,'{}')
    Test-Candidate patch '[UnrealNet:Prepare] Package mismatch (HostConfig). Close the editor and run prepare.'
} finally { [IO.File]::WriteAllBytes($config, $prior) }
$fxr = (Get-ChildItem -Path "$managed/../DotNet/host/fxr/*/hostfxr.dll" -File | Select-Object -First 1).FullName
[IO.File]::Move($fxr,"$fxr.off")
try {
    Test-Candidate compile '[UnrealNet:Prepare] Missing local .NET 11 hostfxr.dll. Run prepare for the editor or rebuild the game.'
} finally { [IO.File]::Move("$fxr.off",$fxr) }
Test-Candidate patch
$source = "$game/Managed/ACandidateLabBeacon.cs"
$original = [IO.File]::ReadAllText($source)
# A view changes neither the native actor nor a UDS. Editor prepare must
# still reject it against the old package before touching the live files.
$view = @'
[BlueprintProxy("/Game/Probe/BP_Worker.BP_Worker_C")]
public sealed partial class WorkerView : BlueprintProxy
{
    [BlueprintMember("Count")] public partial int Count { get; }
}
'@
[IO.File]::WriteAllText($source, "$original`n$view")
Test-Candidate patch '[UnrealNet:Prepare] Blueprint contracts'
[IO.File]::WriteAllText($source, $original)
# A source-only move leaves the schema intact. The staged patch must choose the active conditional declaration.
$declaration = 'public sealed partial class ACandidateLabBeacon : AActor'
$conditional = @"
#if GAME_PATCH
$declaration
#else
$declaration
#endif
"@
$patch = [guid]::NewGuid().ToString('N')
[IO.File]::WriteAllText($source, $original.Replace($declaration, $conditional))
Test-Candidate patch '' $patch
$staged = (Get-Content -Raw -LiteralPath "$managed/Stage/$patch/EditorIndex.json" | ConvertFrom-Json).types
$line = [Array]::IndexOf([IO.File]::ReadAllLines($source), '#if GAME_PATCH') + 2
if ($staged.Count -ne 1 -or $staged[0].name -cne 'CandidateLab.ACandidateLabBeacon' -or
    $staged[0].file -cne 'Managed/ACandidateLabBeacon.cs' -or $line -lt 2 -or $staged[0].line -ne $line) {
    throw 'The editor index did not track the patch declaration in the original project.'
}
[IO.File]::WriteAllText($source, "$original`n#error invalid source")
Test-Candidate patch CompilerError
$defaults = '[ActorDefaults(RootName = "BeaconRoot", Tags = new[] { "Beacon.Scan" }, TickGroup = ScriptTickGroup.PrePhysics)]'
[IO.File]::WriteAllText($source, $original.Replace($declaration, "$defaults`n$declaration"))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.ActorDefaults'
Test-Candidate compile
[IO.File]::WriteAllText($source, $original.Replace('UProperty(0,', 'UProperty(20,'))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.DistanceMoved'
Publish-TestLayout
Test-Candidate patch
# Metadata alone must stop PIE but can be staged without a native rebuild.
[IO.File]::WriteAllText($source, $original.Replace('UProperty(0,', 'UProperty(20, ClampMin = 0,'))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.DistanceMoved'
Test-Candidate compile
$extra = '[ActorClassProperty] public ActorClass? ExtraValue { get; private set; }'
$active = $original.Replace('UProperty(0,', 'UProperty(20,')
[IO.File]::WriteAllText($source, $active.Replace('public override void BeginPlay()', "$extra`n    public override void BeginPlay()"))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.ExtraValue'
Test-Candidate compile
$extra = '[UProperty] public USceneComponent? ExtraValue { get; private set; }'
[IO.File]::WriteAllText($source, $original.Replace('public override void BeginPlay()', "$extra`n    public override void BeginPlay()"))
Test-Candidate patch '[UnrealNet:Prepare] ACandidateLabBeacon.ExtraValue'
Test-Candidate compile '[UnrealNet:Prepare] ACandidateLabBeacon.ExtraValue'

$preview = '[EditorPreview("BeaconScene")] private static ScenePreview Preview() => new("Beacon");'
[IO.File]::WriteAllText($source, $active.Replace('public override void BeginPlay()', "$preview`n    public override void BeginPlay()"))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.EditorPreview'
$id = [guid]::NewGuid().ToString('N')
Test-Candidate compile '' $id
if (![IO.File]::Exists("$managed/Stage/$id/Previews/BeaconScene.preview") -or
    [IO.File]::Exists("$work/BeaconScene.preview")) { throw 'Candidate failed to isolate preview data.' }

# A change inside an array of structs in a map leaves the owner's property
# declaration unchanged. Stage each edit, then simulate editor publication.
$bags = '[UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, FBag> Bags { get; set; }'
$owner = $original.Replace('public override void BeginPlay()', "$bags`n    public override void BeginPlay()")
function Test-StructLayout([string[]] $Fields, [string] $Changed, [switch] $Reordered) {
    $members = foreach ($field in $Fields) { "[UProperty] public int $field { get; set; }" }
    [IO.File]::WriteAllText($source, @"
$owner
[UStruct] public struct FBag { [UProperty] public FItem[] Items { get; set; } }
[UStruct] public struct FItem { $members }
"@)
    if ($Reordered) { Test-Candidate patch; return }
    if ($Changed) { Test-Candidate patch "[UnrealNet:StopPIE] FItem.$Changed" }
    Publish-TestLayout
}
Test-StructLayout @('Count','Price')
Test-StructLayout @('Amount','Count','Price') Amount
Test-StructLayout @('Amount','Price') Count
# The exporter canonicalizes source order, so a pure reorder is safe during PIE.
Test-StructLayout @('Price','Amount') -Reordered

# The enum is reached only through a struct nested in containers. Entries sort
# by their explicit byte values, independent of the order of the source lines.
function Set-CandidateEnum([string] $Entries) {
    [IO.File]::WriteAllText($source, @"
$owner
[UStruct] public struct FBag { [UProperty] public FItem[] Items { get; set; } }
[UStruct] public struct FItem { [UProperty] public ECandidateTier Tier { get; set; } }
[UEnum] public enum ECandidateTier : byte { $Entries }
"@)
}
Set-CandidateEnum 'Rare = 7, Common = 0'
Publish-TestLayout
$entries = (Get-Content -Raw -LiteralPath "$managed/EditorIndex.json" | ConvertFrom-Json).types
$lines = [IO.File]::ReadAllLines($source)
if ($entries.Count -ne 4) { throw 'Missing types in published editor index.' }
foreach ($row in 'ACandidateLabBeacon Actor FBag','FBag Struct FItem','FItem Struct ECandidateTier','ECandidateTier Enum') {
    $type, $kind, $target = $row.Split(' ')
    $match = @($entries | Where-Object name -CEQ "CandidateLab.$type")
    $expectedDependency = if ($target) { "CandidateLab.$target" } else { '' }
    if ($match.Count -ne 1 -or $match[0].kind -cne $kind -or $match[0].file -cne 'Managed/ACandidateLabBeacon.cs' -or
        $match[0].line -lt 1 -or $match[0].line -gt $lines.Count -or !$lines[$match[0].line - 1].Contains(" $type ") -or
        ($match[0].dependencies -join ',') -cne $expectedDependency) {
        throw "Wrong source or dependency for $type."
    }
}
Set-CandidateEnum 'Legendary = 254, Common = 0, Rare = 7'
Test-Candidate patch '[UnrealNet:StopPIE] ECandidateTier.Legendary'
Publish-TestLayout
Set-CandidateEnum 'Common = 0, Rare = 7, Legendary = 254'
Test-Candidate patch
Set-CandidateEnum 'Common = 0, Rare = 8, Legendary = 254'
Test-Candidate patch '[UnrealNet:StopPIE] ECandidateTier.Rare'

[IO.File]::WriteAllText("$managed/Orbit.Features.json", '{}')
Test-Candidate patch '[UnrealNet:Feature] Orbit.Features.json'
Write-Host 'PASS staged compile and patch, nested struct and enum edits, active vs native schemas, feature guard and no writes to active outputs.'

# Verify the packaged analyzer, slot accessors and native parent metadata together.
$bound = @'
    [BindComponent(Name = "OrbitRoot")] public partial USceneComponent Anchor { get; }
    [BindComponent(Optional = true)] public partial UPhysicsHandleComponent? Handle { get; }
    [UProperty(0.0, BlueprintReadWrite = true)] public partial double Progress { get; set; }
    [UFunction] public double SetProgress(double input) => Progress = input;
'@
$fixture = $original.Replace('public override void BeginPlay()', "$bound`n    public override void BeginPlay()")
$probe = "$work/BoundComponents"
[IO.File]::WriteAllText($source, $fixture.Replace('UPhysicsHandleComponent?', 'UPhysicsHandleComponent'))
$diagnostic = & dotnet build "$game/Managed" -c Release --artifacts-path "$probe" --nologo -v:q 2>&1
if (!$LASTEXITCODE -or !($diagnostic -match 'ORBIT001.*BindComponent')) {
    throw "Expected a non-nullable optional component diagnostic. Received $diagnostic"
}
[IO.File]::WriteAllText($source, $fixture)
& dotnet build "$game/Managed" -c Release --artifacts-path "$probe" --nologo -v:q
if ($LASTEXITCODE) { throw 'Generated component or double accessors failed to build.' }
& dotnet "$export/Orbit.ScriptExport.dll" --assembly "$probe/bin/CandidateLab/release/Orbit.Game.dll" $probe
if ($LASTEXITCODE -or ![IO.File]::ReadAllText("$probe/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h").Contains(
    'OrbitBoundComponents="OrbitRoot:/Script/Engine.SceneComponent|?Handle:/Script/Engine.PhysicsHandleComponent"')) {
    throw 'Missing editor validation metadata for existing components.'
}
[IO.File]::WriteAllText($source, $original)
Write-Host 'PASS named component accessors, optional nullability diagnostics, double slots and editor metadata.'
