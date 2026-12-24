#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
    [switch] $Replace
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$folder = "$root/Content/Orbit/Blueprints"
$name = 'BP_ArmoredMonster.uasset'
if (!$Replace -and (Test-Path -LiteralPath "$folder/$name")) {
    throw "$name already exists. Use -Replace to regenerate it."
}

$work = "$root/out/Armored-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
$plugin = "$root/Plugins/OrbitBridge"
$staged = "$work/Plugins/OrbitBridge"
$manifest = "$plugin/Binaries/Win64/UnrealEditor.modules"
if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) {
    throw 'Build OrbitEditor Win64 Development before generating the armored monster.'
}
$assets = "$work/Content/Orbit/Blueprints"
New-Item -ItemType Directory -Path $assets, "$staged/Binaries/Win64" -Force | Out-Null
$original = $null
if (Test-Path -LiteralPath "$folder/$name" -PathType Leaf) {
    $original = (Get-FileHash -LiteralPath "$folder/$name").Hash
    Copy-Item -LiteralPath "$folder/$name" -Destination "$work/Previous-$name"
}
Copy-Item -LiteralPath "$folder/BP_Monster.uasset" -Destination $assets
Copy-Item -LiteralPath "$plugin/OrbitBridge.uplugin" -Destination $staged
Copy-Item -LiteralPath $manifest -Destination "$staged/Binaries/Win64"
$modules = (Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json).Modules
foreach ($module in 'OrbitBridge', 'OrbitBridgeEditor') {
    $binary = $modules.$module
    if (!$binary -or !(Test-Path -LiteralPath "$plugin/Binaries/Win64/$binary" -PathType Leaf)) {
        throw "Build OrbitEditor Win64 Development to produce the $module module."
    }
    Copy-Item -LiteralPath "$plugin/Binaries/Win64/$binary" -Destination "$staged/Binaries/Win64"
}

$project = "$work/ArmorAssets.uproject"
@'
{
    "FileVersion": 3,
    "EngineAssociation": "5.9",
    "Plugins": [{ "Name": "OrbitBridge", "Enabled": true }]
}
'@ | Set-Content -LiteralPath $project -Encoding utf8NoBOM

foreach ($step in 'Create', 'Reload') {
    $log = "$work/$step.log"
    & $editor $project '/Engine/Maps/Entry' -unattended -NoSplash -nosound -NullRHI -NoP4 -stdout -FullStdOutLogOutput "-OrbitArmored=$step" "-ExecCmds=Automation RunTests Orbit.Tools.BuildArmoredMonster" "-TestExit=Automation Test Queue Empty" *> $log
    if ($LASTEXITCODE -or !(Select-String -LiteralPath $log -SimpleMatch "Verified BP_ArmoredMonster $step graphs including DecorateLoot")) {
        throw "$step failed. See $log"
    }
    Write-Host "Verified BP_ArmoredMonster $step graphs including DecorateLoot. See $log"
}

if ((Get-FileHash -LiteralPath "$assets/BP_Monster.uasset").Hash -ne (Get-FileHash -LiteralPath "$folder/BP_Monster.uasset").Hash) {
    throw 'The original and staged parent Blueprints differ.'
}
$current = if (Test-Path -LiteralPath "$folder/$name" -PathType Leaf) { (Get-FileHash -LiteralPath "$folder/$name").Hash }
if ($current -ne $original) { throw "$name changed while the editor was running. The generated file is in $assets." }
Copy-Item -LiteralPath "$assets/$name" -Destination "$folder/$name"
