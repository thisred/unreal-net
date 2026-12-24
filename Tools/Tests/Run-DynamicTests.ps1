#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [Parameter(Mandatory)] [ValidateSet('Components','Objects','Hierarchy','References','Players')] [string] $Kind,
    [Parameter(Mandatory)] [string] $Source,
    [Parameter(Mandatory)] [string] $Probe,
    [string] $Baseline,
    [string] $ShippingProbe,
    [string] $RevisedSource
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdk = (Get-Item -LiteralPath $SdkRoot).FullName
$cli = "$sdk/unreal-net.ps1"
if (!$Engine) { $Engine = & "$sdk/Tools/CLI/DefaultEngine.ps1" }
if (!$Destination) { $Destination = "$sdk/out/Dynamic-$([guid]::NewGuid().ToString('N').Substring(0,8))/DynamicLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
& $cli init $game -Engine $Engine
$file = "$game/Managed/Dynamic$Kind.cs"
if ($Baseline) { [IO.File]::WriteAllText($file, $Baseline.Replace('__GAME__', $name)) }
& $cli prepare $game -Engine $Engine
$plugin = "$game/Plugins/OrbitBridge"
$native = @("$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll", "$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll",
    "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h")
$hashes = (Get-FileHash -LiteralPath $native).Hash
if ($Kind -eq 'Players') {
    $settings = "$game/Config/DefaultEngine.ini"
    $config = [IO.File]::ReadAllText($settings)
    $maps = '[/Script/EngineSettings.GameMapsSettings]'
    if (!$config.Contains($maps) -or $config.Contains('GlobalDefaultGameMode=')) { throw "Unexpected GameMapsSettings in $settings." }
    [IO.File]::WriteAllText($settings, $config.Replace($maps, "$maps`nGlobalDefaultGameMode=/Script/OrbitBridge.OrbitPlayerGameMode"))
}

# Register the new classes and then change the layout in the same editor session.
$Source = $Source.Replace('__GAME__', $name)
[IO.File]::WriteAllText($file, $Source)
$added = '[UProperty(30, BlueprintReadWrite = true)] public partial int Capacity { get; set; }'
if ($Kind -eq 'Hierarchy') { $added += "`n    [UFunction] public int Available() => Capacity - Points;" }
$nextSource = if ($RevisedSource) { $RevisedSource.Replace('__GAME__', $name) } else { $Source }
$nextSource = $nextSource.Replace('// NEW_FIELD', $added)
if ($Kind -eq 'Hierarchy') { $nextSource = $nextSource.Replace('// NEXT: ', '') }
if ($Kind -eq 'References') {
    $nextSource = $nextSource.Replace('// NEW_STRUCT_FIELD', '[UProperty] public int Bonus { get; set; }')
}
[IO.File]::WriteAllText("$file.next", $nextSource)
$beacon = "$game/Managed/A${name}Beacon.cs"
$before = 'var before = GetActorLocation();'
$actor = [IO.File]::ReadAllText($beacon)
$retainsObject = $Kind -in 'Objects','Hierarchy','References'
if ($retainsObject) {
    $actor = $actor.Replace('public override void BeginPlay()', @'
[UProperty(BlueprintReadWrite = true)] public partial UObject? RetainedState { get; set; }

    public override void BeginPlay()
'@)
}
if ($Kind -in 'Hierarchy','References') {
    $actor = $actor.Replace('public override void BeginPlay()', @'
[UProperty(BlueprintReadWrite = true)] public partial AActor? ActiveUnit { get; set; }

    public override void BeginPlay()
'@)
}
[IO.File]::WriteAllText($beacon, $actor.Replace($before, $Probe))

function Invoke-DynamicTest([string]$Test, [string]$ReportName, [switch]$Reopen) {
    $report = "$game/out/$ReportName"
    $flags = @("$game/$name.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
        "-ExecCmds=Automation RunTests $Test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
        '-stdout', '-FullStdOutLogOutput', "-UnrealNetDynamic$Kind")
    if ($retainsObject) { $flags += '-UnrealNetObjectGC' }
    if ($ShippingProbe -and $Test -eq 'UnrealNet.Editor.SavedReferences') { $flags += '-UnrealNetUnitChild' }
    if ($Test -eq 'UnrealNet.Editor.NativeReferenceGuard') { $flags += "-UnrealNetGuardCandidate=$candidate" }
    if ($Reopen) { $flags += "-UnrealNetReopen$Kind" }
    & "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> "$report.log"
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "Editor did not complete. Inspect $report.log." }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $Test)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
        throw "$Kind test failed. Inspect $report.log."
    }
    $run[0].entries.event.message
}

if ($Kind -eq 'References' -and $Baseline) {
    $candidate = [guid]::NewGuid().ToString('N')
    & $cli compile $game -Engine $Engine -Candidate $candidate
    $guard = Invoke-DynamicTest 'UnrealNet.Editor.NativeReferenceGuard' 'NativeReferenceGuard'
    if ($guard -cnotcontains 'Protected the existing native target.') { throw 'Missing native class protection.' }
}
$messages = Invoke-DynamicTest 'UnrealNet.Editor.PlayReload' "Dynamic$Kind"
$subject = if ($Kind -eq 'Objects') { 'UObject' } else { $Kind.ToLowerInvariant() }
$calls = @($messages | ForEach-Object {
    if ($_ -match "^Dynamic $subject V(\d+) visit (\d+)$") { "$($Matches[1])/$($Matches[2])" }
})
if (($calls -join ',') -cne '1/1,2/2,1/3,1/1') { throw "Missing $subject ProcessEvent coverage." }
if ($retainsObject -and @($messages -match '^Collected unowned objects').Count -ne 2) {
    throw 'Missing UObject garbage collection coverage.'
}
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1' -or
    ($rows.Phase -join ',') -cne 'BeginPlay,OnReload,OnReload,BeginPlay') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
$saved = Invoke-DynamicTest "UnrealNet.Editor.Saved$Kind" "Save$Kind"
$restored = Invoke-DynamicTest "UnrealNet.Editor.Saved$Kind" "Reopen$Kind" -Reopen
$expected = switch ($Kind) {
    Objects { 'Verified saved UObject BP_OdWallet.' }
    Components { 'Verified component menu BP_DcBattery and BP_DcMount.' }
    Hierarchy { 'Verified saved C# hierarchies.' }
    Players { 'Verified saved C# player classes.' }
    References { 'Verified saved typed references on BP_DrHub.' }
}
if ($saved -cnotcontains $expected -or $restored -cnotcontains $expected) { throw "Missing $subject Blueprint coverage." }
if (Compare-Object $hashes (Get-FileHash -LiteralPath $native).Hash) { throw 'A native module or UHT header changed during dynamic registration.' }

$managed = "$game/Binaries/UnrealNet/Win64/Managed"
if ($Kind -eq 'References') {
    # Run the actual cook guard on copies. Drop both files for one dependency
    # so a check confined to file pairs would miss the broken edge.
    & {
        . "$sdk/Tools/CLI/Build.ps1"
        $root = "$game/out/ReferenceCheck"
        $work = $managed
        $folder = "$root/Content/UnrealNet/Generated"
        [IO.Directory]::CreateDirectory($folder) | Out-Null
        Copy-Item -LiteralPath "$game/Content/UnrealNet/Generated/Structs" -Destination "$folder/Structs" -Recurse
        $files = Get-ChildItem "$game/Content/UnrealNet/Generated/CS_Dr*" -File
        $files | Where-Object BaseName -NotIn 'CS_DrRecord','CS_DrObserver','CS_DrMonitor' | Copy-Item -Destination $folder
        try {
            Assert-UnrealNetBlueprints
            throw 'Cook accepted a missing referenced Blueprint.'
        } catch {
            if ($_.Exception.Message -notlike '*Missing generated Blueprint or saved layout for referenced class *UDrRecord.*') { throw }
        }
        $files | Where-Object BaseName -EQ 'CS_DrRecord' | Copy-Item -Destination $folder
        try {
            Assert-UnrealNetBlueprints
            throw 'Cook accepted a native holder for a saved target.'
        } catch {
            if ($_.Exception.Message -notlike 'Cannot cook * as native while *UDrHub uses a generated Blueprint.*') { throw }
        }
        $files | Where-Object BaseName -In 'CS_DrObserver','CS_DrMonitor' | Copy-Item -Destination $folder
        $factories = @(Assert-UnrealNetBlueprints)
        if ($factories.Count -ne 7) { throw 'Unexpected number of generated factories.' }
        $table = "$root/OrbitCookedFactories.inl"
        Write-UnrealNetCookedFactories $table $factories
        $rows = Get-Content -LiteralPath $table
        if ($rows.Count -ne 7 -or $rows -match 'Beacon|BP_' -or !($rows -match 'ADrUnit::StaticClass')) {
            throw 'Incorrect native to cooked factory table.'
        }
        Write-UnrealNetCookedFactories $table @()
        if ((Get-Item -LiteralPath $table).Length) { throw 'An empty build kept stale factories.' }
        $path = "$folder/CS_DrRecord.json"
        $data = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
        $data.objects[0].references = @("$name.ADrUnit")
        $data | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath $path -Encoding utf8NoBOM
        try {
            Assert-UnrealNetBlueprints
            throw 'Cook accepted a changed reference target.'
        } catch {
            if ($_.Exception.Message -notlike '*Missing or changed managed reference *UDrHub.*') { throw }
        }
    }
}

# Both rejection paths must leave the last working pair of DLLs and the active reflection layout intact.
$outputs = @("$managed/EditorTypes.json", "$managed/Orbit.Game.dll", "$managed/Patch/Orbit.Game.dll")
$active = (Get-FileHash -LiteralPath $outputs).Hash
$original = [IO.File]::ReadAllText($file)
$selector = @'

[UClass]
public sealed class ANativeClassPicker : AActor
{
    [ActorClassProperty] public ActorClass? Selection { get; private set; }
}
'@
try {
    [IO.File]::WriteAllText($file, $original + $selector)
    try {
        & $cli compile $game -Engine $Engine -Candidate ([guid]::NewGuid().ToString('N'))
        throw 'Dynamic compilation accepted a native-only Actor class selector.'
    } catch {
        if ($_.Exception.Message -notlike 'Static UE declarations changed*') { throw }
    }
    [IO.File]::WriteAllText($file, $original.Replace('UProperty(17,', 'UProperty(18,'))
    try {
        & $cli patch $game -Engine $Engine
        throw 'PIE patching accepted a change to the class layout.'
    } catch {
        if ($_.Exception.Message -notlike 'UE reflection types changed*') { throw }
    }
} finally {
    [IO.File]::WriteAllText($file, $original)
}
if (Compare-Object $active (Get-FileHash -LiteralPath $outputs).Hash) { throw 'An invalid change replaced active outputs.' }
Write-Host "PASS dynamic $subject, layout migration, PIE reload, saved Blueprints and cold restart. Reports at $game/out"

if ($ShippingProbe) {
    [IO.File]::WriteAllText($beacon, $actor.Replace($before, $ShippingProbe))
    Add-Content -LiteralPath "$game/Config/DefaultGame.ini" -Value @'

[/Script/UnrealEd.ProjectPackagingSettings]
+DirectoriesToAlwaysCook=(Path="/Game/UnrealNet")
'@
    & $cli build $game -Engine $Engine
    & $cli verify $game -Engine $Engine
    Write-Host "PASS Shipping $subject, cooked Blueprint and V1 -> V2 -> V1. Report at $game/out/Verify.json"
}
