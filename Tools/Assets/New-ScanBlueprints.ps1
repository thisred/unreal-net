#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = 'C:\Program Files\Epic Games\UE_5.7',
    [switch] $Replace
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$target = "$root/Content/Orbit/Blueprints"
$names = 'BP_ScanTarget.uasset', 'BP_ScanRelay.uasset'
if (!$Replace) {
    foreach ($name in $names) {
        if (Test-Path -LiteralPath "$target/$name") {
            throw "$name already exists. Use -Replace to recreate both sample assets."
        }
    }
}

$work = "$root/out/Assets-$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
New-Item -ItemType Directory -Path "$work/Content" -Force | Out-Null
$project = "$work/AssetTool.uproject"
@'
{
    "FileVersion": 3,
    "EngineAssociation": "5.7",
    "Plugins": [
        { "Name": "PythonScriptPlugin", "Enabled": true },
        { "Name": "EditorScriptingUtilities", "Enabled": true }
    ]
}
'@ | Set-Content -LiteralPath $project -Encoding utf8NoBOM

# Reload the saved blueprints in a fresh editor process before installing either file.
foreach ($step in 'Create', 'Reload') {
    $log = "$work/$step.log"
    & $editor $project -run=pythonscript "-script=$PSScriptRoot/scan_blueprints.py" -unattended -NoSplash -nosound -NullRHI -NoP4 -NoShaderCompile -stdout -FullStdOutLogOutput *> $log
    if ($LASTEXITCODE -or (Select-String -Path $log -SimpleMatch 'Verified /Game/Orbit/Blueprints/').Count -ne $names.Count) {
        throw "$step failed. See $log"
    }
    Select-String -Path $log -SimpleMatch 'Verified /Game/Orbit/Blueprints/' | ForEach-Object { Write-Host $_.Line }
}
New-Item -ItemType Directory -Path $target -Force | Out-Null
foreach ($name in $names) {
    Copy-Item -LiteralPath "$work/Content/Orbit/Blueprints/$name" -Destination $target
}
