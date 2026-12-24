#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Test')] [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
$seed = "$game/Managed/AShiftNativeAnchor.cs"
if ($SeedOnly) {
    # Add just the native-only component selector before prepare. Never change the sample.
    if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
        throw 'Use a temporary PowerShiftManaged project under out/.'
    }
    $anchor = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed class AShiftNativeAnchor : AActor
{
    [UProperty] public USceneComponent? Anchor { get; private set; }
}
'@
    if (![IO.File]::Exists($seed)) { [IO.File]::WriteAllText($seed, $anchor) }
    elseif ([IO.File]::ReadAllText($seed) -cne $anchor) { throw "Refusing to replace $seed." }
    return
}

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftReferences ShiftReferencesProbe ShiftReferencesDefaults
if (![IO.File]::Exists($seed) -or ![IO.File]::ReadAllText($header).Contains('AShiftNativeAnchor')) {
    throw 'Run Test-ShiftReferences.ps1 -SeedOnly before prepare.'
}
function Assert-NativeAnchor {
    foreach ($path in "$assets/Generated/CS_ShiftNativeAnchor.json", "$assets/Generated/CS_ShiftNativeAnchor.uasset",
        "$assets/BP_ShiftNativeAnchor.uasset") {
        if (Test-Path -LiteralPath $path) { throw "Unexpected duplicate asset for a native class: $path" }
    }
}
Assert-NativeAnchor
$saved += "$assets/Generated/Structs/UE_FShiftAnchorLink.uasset"
if (!$ReopenOnly) {
    foreach ($path in $saved) {
        if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite the existing probe: $path" }
    }
    $source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UStruct]
public struct FShiftAnchorLink
{
    [UProperty] public AShiftNativeAnchor? Target { get; set; }
}

[UClass]
public sealed partial class AShiftReferencesProbe : AActor
{
    [UProperty(BlueprintReadWrite = true)]
    public partial AShiftNativeAnchor? Link { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FShiftAnchorLink SavedLink { get; set; }

    [UFunction]
    public AShiftNativeAnchor? ResolveAnchor(AShiftNativeAnchor? candidate) => candidate ?? Link;

    // NEXT: [UProperty(23, BlueprintReadWrite = true)] public partial int ReferenceRevision { get; set; }
}
'@
    [IO.File]::WriteAllText($file, $source)
    Invoke-PowerShiftProbe References
    Assert-NativeAnchor
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
if ($actor.managedName -cne 'PowerShiftManaged.AShiftReferencesProbe' -or
    ($actor.nativeReferences -join ',') -cne 'PowerShiftManaged.AShiftNativeAnchor' -or
    $actor.PSObject.Properties['references']) {
    throw "Incorrect native reference list in $snapshot."
}
$saved += $seed
$before = (Get-FileHash -LiteralPath $saved).Hash
Invoke-PowerShiftProbe ReferencesReopen
Assert-NativeAnchor
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening changed the saved probe.' }
Write-Host "Verified strong native references and cold reopen. Reports: $reports"
