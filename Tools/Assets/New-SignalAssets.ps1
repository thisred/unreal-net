#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
    [switch] $Replace
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$target = "$root/Content/Orbit/Signals"
$names = 'T_SignalA.uasset', 'T_SignalB.uasset', 'M_Signal.uasset', 'M_SignalPreview.uasset'
if (!$Replace) {
    foreach ($name in $names) {
        if (Test-Path -LiteralPath "$target/$name") {
            throw "$name already exists. Use -Replace to rebuild the sample textures and material."
        }
    }
}

$work = "$root/out/Signals-$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
New-Item -ItemType Directory -Path "$work/Content" -Force | Out-Null
$project = "$work/SignalTool.uproject"
@'
{
    "FileVersion": 3,
    "EngineAssociation": "5.9",
    "Plugins": [
        { "Name": "PythonScriptPlugin", "Enabled": true },
        { "Name": "EditorScriptingUtilities", "Enabled": true }
    ]
}
'@ | Set-Content -LiteralPath $project -Encoding utf8NoBOM

# A fresh process proves the saved parameters resolve without the in-memory material graph.
foreach ($step in 'Create', 'Reload') {
    $log = "$work/$step.log"
    & $editor $project -run=pythonscript '-ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.Texture=False' "-script=$PSScriptRoot/signal_assets.py" "-OrbitAssets=$step" -unattended -NoSplash -nosound -NullRHI -NoP4 -NoShaderCompile -stdout -FullStdOutLogOutput *> $log
    if ($LASTEXITCODE -or (Select-String -LiteralPath $log -SimpleMatch 'Verified /Game/Orbit/Signals/').Count -ne $names.Count) {
        throw "$step failed. See $log"
    }
    Select-String -LiteralPath $log -SimpleMatch 'Verified /Game/Orbit/Signals/' | ForEach-Object { Write-Host $_.Line }
}
New-Item -ItemType Directory -Path $target -Force | Out-Null
foreach ($name in $names) {
    Copy-Item -LiteralPath "$work/Content/Orbit/Signals/$name" -Destination $target
}
