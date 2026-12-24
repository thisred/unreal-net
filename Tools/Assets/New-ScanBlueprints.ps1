#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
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
$plugin = "$root/Plugins/OrbitBridge"
$staged = "$work/Plugins/OrbitBridge"
$manifest = "$plugin/Binaries/Win64/UnrealEditor.modules"
if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) {
    throw 'Build OrbitEditor Win64 Development before generating the sample Blueprints.'
}
$modules = (Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json).Modules
New-Item -ItemType Directory -Path "$staged/Binaries/Win64" -Force | Out-Null
Copy-Item -LiteralPath "$plugin/OrbitBridge.uplugin" -Destination $staged
Copy-Item -LiteralPath $manifest -Destination "$staged/Binaries/Win64"
foreach ($name in 'OrbitBridge', 'OrbitBridgeEditor') {
    $binary = $modules.$name
    if (!$binary -or !(Test-Path -LiteralPath "$plugin/Binaries/Win64/$binary" -PathType Leaf)) {
        throw "Rebuild OrbitEditor Win64 Development to produce the $name module."
    }
    Copy-Item -LiteralPath "$plugin/Binaries/Win64/$binary" -Destination "$staged/Binaries/Win64"
}
$project = "$work/AssetTool.uproject"
@'
{
    "FileVersion": 3,
    "EngineAssociation": "5.9",
    "Plugins": [
        { "Name": "OrbitBridge", "Enabled": true },
        { "Name": "PythonScriptPlugin", "Enabled": true },
        { "Name": "EditorScriptingUtilities", "Enabled": true }
    ]
}
'@ | Set-Content -LiteralPath $project -Encoding utf8NoBOM

# Reload the saved blueprints in a fresh editor process before installing either file.
foreach ($step in 'Create', 'Reload') {
    $log = "$work/$step.log"
    & $editor $project -run=pythonscript "-script=$PSScriptRoot/scan_blueprints.py" "-OrbitAssets=$step" -unattended -NoSplash -nosound -NullRHI -NoP4 -NoShaderCompile -stdout -FullStdOutLogOutput *> $log
    if ($LASTEXITCODE -or (Select-String -Path $log -SimpleMatch 'Verified /Game/Orbit/Blueprints/').Count -ne $names.Count) {
        throw "$step failed. See $log"
    }
    Select-String -Path $log -SimpleMatch 'Verified /Game/Orbit/Blueprints/' | ForEach-Object { Write-Host $_.Line }
}
New-Item -ItemType Directory -Path $target -Force | Out-Null
foreach ($name in $names) {
    Copy-Item -LiteralPath "$work/Content/Orbit/Blueprints/$name" -Destination $target
}
