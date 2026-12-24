#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/Tools/CLI/DefaultEngine.ps1"),
    [switch] $SkipUE,
    [switch] $SkipTest
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$package = "$root\out\Package\Windows"
$bin = "$package\Orbit\Binaries\Win64"
$player = "$bin\Orbit-Win64-Shipping.exe"
$stamp = "$root\out\Shipping.json"
$logs = "$root\out\logs"
New-Item -ItemType Directory -Path $logs -Force | Out-Null

& "$root\Generate.ps1" -Engine $Engine
$native = "$root\Plugins\OrbitBridge\Source\OrbitBridge\Private\OrbitGenerated.inl"
$nativeHash = (Get-FileHash -LiteralPath $native -Algorithm SHA256).Hash
$scriptTypes = "$root\Plugins\OrbitBridge\Source\OrbitBridge\Public\OrbitScriptTypes.h"
$scriptHash = (Get-FileHash -LiteralPath $scriptTypes -Algorithm SHA256).Hash
if ($SkipUE) {
    if (!(Test-Path -LiteralPath $player -PathType Leaf) -or !(Test-Path -LiteralPath $stamp -PathType Leaf)) {
        throw 'Missing Shipping executable or build record. Run Build.ps1 without -SkipUE first.'
    }
    $previous = Get-Content -LiteralPath $stamp -Raw | ConvertFrom-Json
    if ($previous.Bindings -ne $nativeHash -or $previous.ScriptTypes -ne $scriptHash -or
        $previous.Player -ne (Get-FileHash -LiteralPath $player -Algorithm SHA256).Hash) {
        throw 'Native bindings or Shipping executable changed. Run Build.ps1 without -SkipUE.'
    }
}

$dotnet = (Get-Command dotnet.exe).Source
$install = Split-Path -Parent $dotnet
$version = Get-ChildItem -LiteralPath "$install\shared\Microsoft.NETCore.App" -Directory |
    Where-Object {
        $_.Name -match '^11\.0\.\d+$' -and (Test-Path -LiteralPath "$($_.FullName)\coreclr.dll") -and
        (Test-Path -LiteralPath "$install\host\fxr\$($_.Name)\hostfxr.dll")
    } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1 -ExpandProperty Name
if (!$version) { throw 'Install the .NET 11 x64 SDK and runtime.' }
$stream = [IO.File]::OpenRead("$install\shared\Microsoft.NETCore.App\$version\coreclr.dll")
try {
    $reader = [System.Reflection.PortableExecutable.PEReader]::new($stream)
    try {
        if ($reader.PEHeaders.CoffHeader.Machine -ne 'Amd64') { throw 'Use the Windows x64 dotnet.exe.' }
    } finally {
        $reader.Dispose()
    }
} finally {
    $stream.Dispose()
}

& $dotnet build "$root\UnrealBindings.slnx" -c Release
if ($LASTEXITCODE) { throw 'Managed Release build failed.' }

if (!$SkipUE) {
    $uat = "$Engine\Engine\Build\BatchFiles\RunUAT.bat"
    $options = @('BuildCookRun', "-project=$root\Orbit.uproject", '-nop4', '-unattended', '-utf8output',
        '-platform=Win64', '-clientconfig=Shipping', '-build', '-cook', '-map=/Engine/Maps/Entry+/Game/Orbit/Maps/MonsterLab',
        '-SkipCookingEditorContent', '-stage', '-pak', '-iostore', '-package', '-archive',
        "-archivedirectory=$root\out\Package", '-nodebuginfo')
    & $uat @options 2>&1 | Tee-Object -FilePath "$logs\uat.log"
    if ($LASTEXITCODE) { throw "UE packaging failed. See $logs\uat.log" }
    if (!(Test-Path -LiteralPath $player -PathType Leaf)) { throw "Missing $player" }
    if ((Get-FileHash -LiteralPath $native -Algorithm SHA256).Hash -ne $nativeHash -or
        (Get-FileHash -LiteralPath $scriptTypes -Algorithm SHA256).Hash -ne $scriptHash) {
        throw 'Bindings changed during packaging. Run Build.ps1 again.'
    }
    [ordered]@{
        Bindings = $nativeHash
        ScriptTypes = $scriptHash
        Player = (Get-FileHash -LiteralPath $player -Algorithm SHA256).Hash
    } | ConvertTo-Json | Set-Content -LiteralPath $stamp
}

& $dotnet publish "$root\Managed\Host\Orbit.Host.csproj" -c Release --no-build -o "$bin\Managed"
if ($LASTEXITCODE) { throw 'Publishing Orbit.Host failed.' }
Copy-Item -LiteralPath "$root\Managed\Game\bin\Release\net11.0\Orbit.Game.dll" -Destination "$bin\Managed" -Force
foreach ($folder in "shared\Microsoft.NETCore.App\$version", "host\fxr\$version") {
    $target = "$bin\DotNet\$folder"
    New-Item -ItemType Directory -Path $target -Force | Out-Null
    Get-ChildItem -LiteralPath "$install\$folder" -Force | Copy-Item -Destination $target -Recurse -Force
}
Copy-Item -LiteralPath "$install\LICENSE.txt", "$install\ThirdPartyNotices.txt" -Destination "$bin\DotNet" -Force

if (!$SkipTest) {
    & "$root\Verify.ps1" -Package $package -PublishPatch
    & "$root\Verify-Monster.ps1" -Package $package
} else {
    & "$root\Build-Patch.ps1" -Destination "$bin\Managed"
}
Write-Host "Ready: $package\Orbit.exe"
