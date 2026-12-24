#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
    [switch] $Replace
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$assets = 'Blueprints/BP_Monster.uasset', 'Maps/MonsterLab.umap'
$target = "$root/Content/Orbit"
foreach ($asset in $assets) {
    if (!$Replace -and (Test-Path -LiteralPath "$target/$asset")) {
        throw "$asset already exists. Use -Replace to recreate both sample assets."
    }
}

$work = "$root/out/Monster-$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
$plugin = "$root/Plugins/OrbitBridge"
$staged = "$work/Plugins/OrbitBridge"
$manifest = "$plugin/Binaries/Win64/UnrealEditor.modules"
if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) {
    throw 'Build OrbitEditor Win64 Development before generating the monster Blueprint.'
}
$modules = (Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json).Modules
New-Item -ItemType Directory -Path "$work/Content", "$staged/Binaries/Win64" -Force | Out-Null
Copy-Item -LiteralPath "$plugin/OrbitBridge.uplugin" -Destination $staged
Copy-Item -LiteralPath $manifest -Destination "$staged/Binaries/Win64"
foreach ($name in 'OrbitBridge', 'OrbitBridgeEditor') {
    $binary = $modules.$name
    if (!$binary -or !(Test-Path -LiteralPath "$plugin/Binaries/Win64/$binary" -PathType Leaf)) {
        throw "Build OrbitEditor Win64 Development to produce the $name module."
    }
    Copy-Item -LiteralPath "$plugin/Binaries/Win64/$binary" -Destination "$staged/Binaries/Win64"
}

$project = "$work/MonsterAssets.uproject"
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

foreach ($step in 'Create', 'Reload') {
    $log = "$work/$step.log"
    & $editor $project -run=pythonscript "-script=$PSScriptRoot/monster_blueprint.py" "-OrbitMonster=$step" -unattended -NoSplash -nosound -NullRHI -NoP4 -NoShaderCompile -stdout -FullStdOutLogOutput *> $log
    if ($LASTEXITCODE -or !(Select-String -LiteralPath $log -SimpleMatch 'Verified /Game/Orbit/Maps/MonsterLab ')) {
        throw "$step failed. See $log"
    }
    Select-String -LiteralPath $log -SimpleMatch 'Verified /Game/Orbit/Maps/MonsterLab ' | ForEach-Object { Write-Host $_.Line }
}

$files = @(Get-ChildItem "$work/Content" -Recurse -File | Where-Object Extension -In '.uasset', '.umap')
if ($files.Count -ne 2) { throw "Expected two standalone assets in $work/Content. Check for external actors." }
foreach ($asset in $assets) {
    if (!(Test-Path -LiteralPath "$work/Content/Orbit/$asset" -PathType Leaf)) {
        throw "Missing $asset in $work."
    }
}
foreach ($asset in $assets) {
    New-Item -ItemType Directory -Path (Split-Path -Parent "$target/$asset") -Force | Out-Null
    Copy-Item -LiteralPath "$work/Content/Orbit/$asset" -Destination "$target/$asset"
}
