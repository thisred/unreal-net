#requires -Version 7.2
[CmdletBinding()]
param([string] $Engine = 'C:\Program Files\Epic Games\UE_5.7')

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$cli = "$PSScriptRoot/unreal-net.ps1"
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$folder = "$PSScriptRoot/out/Editor-$([guid]::NewGuid().ToString('N').Substring(0,8))"
$game = "$folder/PlayLab"
$name = 'ACreatedFromMenu'
$test = 'UnrealNet.Editor.PlayReload'

function Invoke-EditorTest([string] $Phase, [string[]] $Flags, [string] $TestName = $test) {
    $report = "$folder/$Phase"
    $log = "$folder/$Phase.log"
    $options = @("$game/PlayLab.uproject",'-unattended','-nop4','-nosound','-NullRHI','-NoSplash',
        '-NoAutoSave','-NoLiveCoding', "-ExecCmds=Automation RunTests $TestName",
        '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",'-stdout','-FullStdOutLogOutput') + $Flags
    & $editor @options *> $log
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) {
        throw "Editor test did not finish. Inspect $log."
    }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $TestName)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
        throw "Editor test failed. Inspect $log."
    }
    $messages = @($run[0].entries | ForEach-Object { $_.event.message })
    if ($TestName -eq $test -and $messages -notcontains 'Found all six C# actions in the Tools menu.') {
        throw "The Tools menu was not verified. Inspect $log."
    }
    if ($TestName -ne $test -and !($messages -match 'PID \d+ verified new and changed C# Actor layouts')) {
        throw "The no-restart test did not complete. Inspect $log."
    }
    $messages | Write-Host
}

& $cli init $game
& $cli prepare $game -Engine $Engine
$plugin = "$game/Plugins/OrbitBridge"
$files = @("$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll","$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll",
    "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h")
$native = (Get-FileHash -LiteralPath $files).Hash
Invoke-EditorTest 'Create' "-UnrealNetCreateActor=$name"
if (![IO.File]::Exists("$game/Managed/$name.cs")) { throw 'No Actor was created.' }
Invoke-EditorTest 'Dynamic' '-UnrealNetDynamicFixture' 'UnrealNet.Editor.DynamicActor'

# A new schema needs an idle editor to perform the instance migration.
$entry = "$game/Managed/GameEntry.cs"
$spawn = "world.SpawnActor<$name>(new FVector(400, 500, 600));"
[IO.File]::WriteAllText($entry,[IO.File]::ReadAllText($entry).Replace('world.SpawnActor<APlayLabBeacon>',"$spawn`n        world.SpawnActor<APlayLabBeacon>"))
$beacon = "$game/Managed/APlayLabBeacon.cs"
$method = '    public override void BeginPlay()'
$field = "    [UProperty(13, BlueprintReadWrite = true)]`n    public partial int EditorEnergy { get; set; }`n`n"
[IO.File]::WriteAllText($beacon,[IO.File]::ReadAllText($beacon).Replace($method,$field+$method))
foreach ($command in 'compile','patch') {
    $module = "$game/Binaries/UnrealNet/Win64/Managed"
    if ($command -eq 'patch') { $module += '/Patch' }
    $dll = "$module/Orbit.Game.dll"
    $hash = (Get-FileHash -LiteralPath $dll).Hash
    try {
        & $cli $command $game
        throw "Unexpected success running $command with an unregistered Actor."
    } catch {
        if ($_.Exception.Message -notlike '*reflection types changed*') { throw }
    }
    if ((Get-FileHash -LiteralPath $dll).Hash -ne $hash) { throw "The $command failure modified $dll." }
}
Invoke-EditorTest 'Reload' @("-UnrealNetTestActor=$name",'-UnrealNetManagedSpawn')
if (Compare-Object $native (Get-FileHash -LiteralPath $files).Hash) { throw 'Native modules or header changed.' }
Write-Host "PASS: Dynamic classes, property migration and PIE reload without a native rebuild. Reports: $folder"
