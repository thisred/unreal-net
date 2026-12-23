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

function Invoke-EditorTest([string] $Phase, [string] $Parameter) {
    $report = "$folder/$Phase"
    $log = "$folder/$Phase.log"
    $options = @("$game/PlayLab.uproject",'-unattended','-nop4','-nosound','-NullRHI','-NoSplash',
        '-NoAutoSave','-NoLiveCoding', "-$Parameter=$name", "-ExecCmds=Automation RunTests $test",
        '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",'-stdout','-FullStdOutLogOutput')
    & $editor @options *> $log
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) {
        throw "Editor test did not finish. Inspect $log."
    }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $test)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors) {
        throw "Editor test failed. Inspect $log."
    }
    $messages = @($run[0].entries | ForEach-Object { $_.event.message })
    if ($messages -notcontains 'Found all five C# actions in the Tools menu.') {
        throw "The Tools menu was not verified. Inspect $log."
    }
    $messages | Write-Host
}

& $cli init $game
& $cli prepare $game -Engine $Engine
Invoke-EditorTest 'Create' 'UnrealNetCreateActor'
if (![IO.File]::Exists("$game/Managed/$name.cs")) { throw 'No Actor was created.' }

# A new reflected type must not replace the DLL of a previously built editor.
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
& $cli prepare $game -Engine $Engine
Invoke-EditorTest 'Reload' 'UnrealNetTestActor'
Write-Host "PASS: C# editor actions, reflected Actor and two PIE sessions per test. Reports: $folder"
