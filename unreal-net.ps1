#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)]
    [ValidateSet('init','generate','blueprints','build','server','run','hotfix','verify','stop','prepare','actor','compile','patch')] [string] $Command,
    [Parameter(Position=1)] [string] $Project = '.',
    [string] $Engine = (& "$PSScriptRoot/Tools/CLI/DefaultEngine.ps1"),
    [switch] $Restore,
    [string] $ActorName,
    [ValidatePattern('^[A-Fa-f0-9]{32}$')] [string] $Candidate,
    [switch] $Open,
    [switch] $Snapshot
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdkRoot = $PSScriptRoot
. "$sdkRoot/Tools/CLI/Project.ps1"
if ($Restore -and $Command -ne 'hotfix') { throw '-Restore applies to hotfix only.' }
if ($Snapshot -and $Command -ne 'blueprints') { throw '-Snapshot applies to blueprints only.' }
if ($Open -and ($Command -notin 'prepare','compile' -or $Candidate)) { throw '-Open applies to offline compile or prepare.' }
if ($ActorName -and $Command -ne 'actor') { throw '-ActorName applies to actor only.' }
if ($Candidate -and $Command -notin 'actor','compile','patch') { throw 'Only the editor compiler can stage candidates.' }
if ($Command -eq 'init') {
    if ($PSBoundParameters.ContainsKey('Engine')) {
        New-UnrealNetProject $Project -EngineRoot $Engine
    } else {
        New-UnrealNetProject $Project
    }
    return
}
$uproject = Get-UnrealNetProject $Project
$root = $uproject.DirectoryName
$name = $uproject.BaseName
$gameProject = "$root/Managed/$name.csproj"
$api = "$root/Managed/Api.json"
$automaticComponents = ![IO.File]::Exists($api)
if ($automaticComponents) { $api = "$sdkRoot/Tools/Generator/Api.json" }
$work = "$root/Intermediate/UnrealNet"
$bindings = "$root/Intermediate/Bindings/OrbitBindings.g.cs"
$bridge = "$root/Plugins/OrbitBridge"
$header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
$editorMode = $Command -in 'prepare','blueprints','compile','patch' -or $Candidate
if ($editorMode) {
    $bin = "$root/Binaries/UnrealNet/Win64"
    $player = "$bridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll"
    $stateFile = "$work/Editor.json"
} elseif ($Command -eq 'server') {
    $bin = "$root/out/Package/WindowsServer/$name/Binaries/Win64"
    $player = "$bin/${name}Server-Win64-Shipping.exe"
    $stateFile = "$work/Server.json"
} else {
    $bin = "$root/out/Package/Windows/$name/Binaries/Win64"
    $player = "$bin/$name-Win64-Shipping.exe"
    $stateFile = "$work/Shipping.json"
}
$managed = "$bin/Managed"
$artifacts = & "$sdkRoot/Tools/CLI/BuildCache.ps1" "$work/Build"
$exporter = "$artifacts/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
$properties = @('-p:OrbitStandalone=true', "-p:OrbitBindingsFile=$bindings")
if (!(Test-Path -LiteralPath $gameProject -PathType Leaf)) { throw "Missing $gameProject. Use init to create a project." }
if ($Command -eq 'server') {
    . "$sdkRoot/Tools/CLI/Build.ps1"
    Assert-UnrealNetServerEngine $Engine
}
. "$sdkRoot/Tools/CLI/Features.ps1"
. "$sdkRoot/Tools/CLI/Chunks.ps1"
. "$sdkRoot/Tools/CLI/Generate.ps1"
. "$sdkRoot/Tools/CLI/Session.ps1"
[IO.Directory]::CreateDirectory($work) | Out-Null
$lock = [IO.File]::Open("$work/Command.lock", 'OpenOrCreate', 'ReadWrite', 'None')
try {
    $features = @(if ($Command -notin 'run','stop') { Get-UnrealNetFeatureGraph })
    switch ($Command) {
        actor {
            if ($Candidate) { Assert-UnrealNetPackage }
            . "$sdkRoot/Tools/CLI/Actor.ps1"
            New-UnrealNetActor $ActorName
            if ($Candidate) { Publish-UnrealNetModule 1 $managed }
        }
        prepare {
            . "$sdkRoot/Tools/CLI/Build.ps1"
            . "$sdkRoot/Tools/CLI/Editor.ps1"
            Build-UnrealNetEditor
        }
        blueprints {
            try { Assert-UnrealNetPackage }
            catch {
                if ($_.Exception.Data['UnrealNetReason'] -ne 'Prepare' -or ![IO.File]::Exists($blueprintSnapshot)) { throw }
                . "$sdkRoot/Tools/CLI/Build.ps1"
                . "$sdkRoot/Tools/CLI/Editor.ps1"
                Build-UnrealNetEditor
            }
            Export-UnrealNetBlueprints -SaveSnapshot:$Snapshot
        }
        compile {
            if ($Candidate) {
                Assert-UnrealNetPackage
                Publish-UnrealNetModule 1 $managed
            } else {
                . "$sdkRoot/Tools/CLI/Build.ps1"
                . "$sdkRoot/Tools/CLI/Editor.ps1"
                Invoke-UnrealNetCompile
            }
        }
        patch {
            Assert-UnrealNetPackage
            Publish-UnrealNetModule 2 $patchDir
        }
        generate { New-UnrealNetBindings }
        server {
            if (Get-UnrealNetSession) { throw 'Stop the running dedicated server before rebuilding.' }
            New-UnrealNetServerTarget
            New-UnrealNetBindings
            Assert-UnrealNetBlueprintSnapshot
            Build-UnrealNetGame -Server
        }
        build {
            if (Get-UnrealNetSession) { throw 'Stop the running game before rebuilding.' }
            . "$sdkRoot/Tools/CLI/Build.ps1"
            New-UnrealNetBindings
            Assert-UnrealNetBlueprintSnapshot
            Build-UnrealNetGame
        }
        run { Start-UnrealNetGame | Out-Null }
        hotfix { Update-UnrealNetGame -UseOriginal:$Restore }
        verify { & "$sdkRoot/Tools/CLI/Verify.ps1" }
        stop { Stop-UnrealNetGame (Get-UnrealNetSession) }
    }
} finally { $lock.Dispose() }
