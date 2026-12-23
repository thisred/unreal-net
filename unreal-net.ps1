#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)]
    [ValidateSet('init','generate','build','run','hotfix','verify','stop')] [string] $Command,
    [Parameter(Position=1)] [string] $Project = '.',
    [string] $Engine = 'C:\Program Files\Epic Games\UE_5.7',
    [switch] $Restore
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdkRoot = $PSScriptRoot
. "$sdkRoot/Tools/CLI/Project.ps1"
if ($Restore -and $Command -ne 'hotfix') { throw '-Restore applies to hotfix only.' }
if ($Command -eq 'init') {
    New-UnrealNetProject $Project
    return
}
$uproject = Get-UnrealNetProject $Project
$root = $uproject.DirectoryName
$name = $uproject.BaseName
$gameProject = "$root/Managed/$name.csproj"
$api = "$root/Managed/Api.json"
if (!(Test-Path -LiteralPath $api -PathType Leaf)) { $api = "$sdkRoot/Tools/Generator/Api.json" }
$work = "$root/Intermediate/UnrealNet"
$bindings = "$root/Intermediate/Bindings/OrbitBindings.g.cs"
$bridge = "$root/Plugins/OrbitBridge"
$header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
$bin = "$root/out/Package/Windows/$name/Binaries/Win64"
$managed = "$bin/Managed"
$player = "$bin/$name-Win64-Shipping.exe"
$artifacts = "$work/Build"
$exporter = "$artifacts/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
$properties = @('-p:OrbitStandalone=true', "-p:OrbitBindingsFile=$bindings")
if (!(Test-Path -LiteralPath $gameProject -PathType Leaf)) { throw "Missing $gameProject. Use init to create a project." }
. "$sdkRoot/Tools/CLI/Generate.ps1"
. "$sdkRoot/Tools/CLI/Session.ps1"
[IO.Directory]::CreateDirectory($work) | Out-Null
$lock = [IO.File]::Open("$work/Command.lock", 'OpenOrCreate', 'ReadWrite', 'None')
try {
    switch ($Command) {
        generate { New-UnrealNetBindings }
        build {
            if (Get-UnrealNetSession) { throw 'Stop the running game before rebuilding.' }
            . "$sdkRoot/Tools/CLI/Build.ps1"
            New-UnrealNetBindings
            Build-UnrealNetGame
        }
        run { Start-UnrealNetGame | Out-Null }
        hotfix { Update-UnrealNetGame -UseOriginal:$Restore }
        verify { & "$sdkRoot/Tools/CLI/Verify.ps1" }
        stop { Stop-UnrealNetGame (Get-UnrealNetSession) }
    }
} finally { $lock.Dispose() }
