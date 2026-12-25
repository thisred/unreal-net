# Shared by the editor checks in Test-PowerShift.ps1 and Test-Shift*.ps1.
param([string] $Suite, [string] $Probe, [string] $Level, [switch] $Prepared)

# This is an already-prepared copy. The probe must first appear in C# after UHT has finished.
$game = (Get-Item -LiteralPath $Project).FullName
$uproject = "$game/PowerShiftManaged.uproject"
if ($game -notmatch '[/\\]out[/\\]' -or !(Test-Path -LiteralPath $uproject -PathType Leaf)) {
    throw 'Use a prepared temporary PowerShiftManaged project under out/.'
}
if (!$Engine) { $Engine = & "$PSScriptRoot/../CLI/DefaultEngine.ps1" }
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$plugin = "$game/Plugins/OrbitBridge"
$header = "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h"
$native = @($header, "$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll",
    "$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll")
$hashes = (Get-FileHash -LiteralPath $native).Hash
if (![IO.File]::Exists($editor) -or [IO.File]::ReadAllText($header).Contains("A$Probe") -ne [bool]$Prepared) {
    throw "Check the UE editor and native declaration of A$Probe (expected prepared = $Prepared)."
}
$file = "$game/Managed/A$Probe.cs"
$assets = "$game/Content/UnrealNet"
$snapshot = "$assets/Generated/CS_$Probe.json"
$saved = @($file, $snapshot, "$assets/Generated/CS_$Probe.uasset", "$assets/BP_$Probe.uasset",
    "$assets/Tests/$Level.umap")
$reports = "$game/out/$Suite-$([guid]::NewGuid().ToString('N'))"
[void][IO.Directory]::CreateDirectory($reports)

function Invoke-PowerShiftProbe([string] $Mode, [switch] $Capture, [switch] $Watch) {
    $test = "UnrealNet.Editor.$Suite"
    $report = "$reports/$Mode"
    $flags = @($uproject, '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
        "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
        '-stdout', '-FullStdOutLogOutput', "-UnrealNet$Suite=$Mode")
    if ($Suite -in 'ShiftAI','ShiftAbility','ShiftAssets','ShiftAsync') { $flags += '-ShiftChallenge' }
    if ($Watch) { $flags += '-OrbitWatchTest' }
    if ($Capture) {
        $flags = @($flags | Where-Object { $_ -ne '-NullRHI' }) + @('-RenderOffscreen', '-ShiftCapture', '-NoVSync')
    }
    if ($Suite -in 'ShiftWorlds','ShiftNet','ShiftReplication') { $flags += '-MULTIHOME=127.0.0.1' }
    & $editor @flags *> "$report.log"
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "Editor did not complete. Inspect $report.log." }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $test)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings -or
        $run[0].entries.event.message -cnotcontains "Verified $Suite $Mode.") {
        throw "$Suite $Mode failed. Inspect $report.log."
    }
    if (Compare-Object $hashes (Get-FileHash -LiteralPath $native).Hash) {
        throw "A native module or UHT header changed during $Suite $Mode."
    }
}
