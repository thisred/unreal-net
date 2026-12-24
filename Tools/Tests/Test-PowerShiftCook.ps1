#requires -Version 7.2
[CmdletBinding()]
param([Parameter(Mandatory)][string] $Project, [switch] $Player, [switch] $Picker, [switch] $References)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/../CLI/Build.ps1"

# Check the real editor output first. Mutate only isolated copies of the manifest
# so a negative case can never leave a saved Blueprint or project DLL out of sync.
$root = (Resolve-Path -LiteralPath $Project).Path
$live = "$root/Binaries/UnrealNet/Win64/Managed"
$work = $live
$factories = @(Assert-UnrealNetBlueprints)
$target = if ($References) { 'AShiftReferencesProbe' } elseif ($Picker) { 'AShiftPickerProbe' }
          elseif ($Player) { 'AShiftPlayerProbe' } else { 'ADefaultsProbe' }
if ($target -cnotin $factories.nativeName) { throw "Missing saved $target factory." }
$manifest = Get-Content -Raw -LiteralPath "$live/EditorTypes.json"
$work = Join-Path "$root/Intermediate/UnrealNet" "CookCheck-$([guid]::NewGuid().ToString('N'))"
[IO.Directory]::CreateDirectory($work) | Out-Null

function Test-RejectedLayout([string] $Reason, [scriptblock] $Edit) {
    $snapshot = $manifest | ConvertFrom-Json
    $actor = $snapshot.actors | Where-Object nativeName -CEQ $target
    & $Edit $actor
    $snapshot | ConvertTo-Json -Depth 64 | Set-Content -LiteralPath "$work/EditorTypes.json"
    try { $null = Assert-UnrealNetBlueprints } catch {
        if (!$_.Exception.Message.Contains($Reason, [StringComparison]::Ordinal)) { throw }
        return
    }
    throw "Cook incorrectly accepted a change to $Reason."
}

try {
    if ($References) {
        Test-RejectedLayout 'native class references have changed' { param($a) $a.nativeReferences[0] = 'PowerShiftManaged.AOther' }
        Test-RejectedLayout 'native class references have changed' { param($a) $a.PSObject.Properties.Remove('nativeReferences') }
        Test-RejectedLayout 'duplicate class reference' { param($a) $a | Add-Member references $a.nativeReferences }
    } elseif ($Picker) {
        Test-RejectedLayout 'differs in baseType' { param($a) $a.actorClasses[0].baseType = 'PowerShiftManaged.AWrong' }
        Test-RejectedLayout 'differs in name' { param($a) $a.actorClasses[0].name = 'WrongPicker' }
        Test-RejectedLayout 'Actor class selectors have changed' { param($a) $a.PSObject.Properties.Remove('actorClasses') }
    } elseif ($Player) {
        Test-RejectedLayout 'differs in canJump' { param($a) $a.characterDefaults.canJump = $false }
        Test-RejectedLayout 'differs in maxWalkSpeed' { param($a) $a.characterDefaults.maxWalkSpeed = 400 }
        Test-RejectedLayout 'characterDefaults has changed' { param($a) $a.PSObject.Properties.Remove('characterDefaults') }
        Test-RejectedLayout 'differs in fieldOfView' { param($a) $a.defaultComponents[0].cameraDefaults.fieldOfView = 90 }
        Test-RejectedLayout 'differs in exposureBias' { param($a) $a.defaultComponents[0].cameraDefaults.exposureBias = 1 }
    } else {
        Test-RejectedLayout 'differs in tags[0]' { param($a) $a.actorDefaults.tags[0] = 'Unexpected' }
        Test-RejectedLayout 'differs in tags' { param($a) $a.actorDefaults.tags = @() }
        Test-RejectedLayout 'differs in rootName' { param($a) $a.actorDefaults.rootName = 'WrongRoot' }
        Test-RejectedLayout 'differs in tickGroup' { param($a) $a.actorDefaults.tickGroup = 'PrePhysics' }
        Test-RejectedLayout 'actorDefaults has changed' { param($a) $a.PSObject.Properties.Remove('actorDefaults') }
    }
} finally {
    [IO.File]::Delete("$work/EditorTypes.json")
    [IO.Directory]::Delete($work)
}
Write-Host "PASS saved $target factory and stale layout rejection."
