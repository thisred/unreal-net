#requires -Version 7.2
[CmdletBinding()]
param([string] $Sdk = "$PSScriptRoot/../..", [string] $Artifacts)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdkRoot = (Get-Item -LiteralPath $Sdk).FullName
$root = "$sdkRoot/out/BlueprintSnapshot-$([guid]::NewGuid().ToString('N'))"
$work = "$root/Intermediate/UnrealNet"
$editorMode = $true
if (!$Artifacts) {
    $Artifacts = "$work/Build"
    & dotnet build "$sdkRoot/Tools/Generator" -c Release --artifacts-path $Artifacts --nologo -v:q
    if ($LASTEXITCODE) { throw 'Could not build the standalone generator.' }
}
. "$sdkRoot/Tools/CLI/Generate.ps1"
$generator = "$artifacts/bin/Orbit.Generator/release/Orbit.Generator.dll"
[void][IO.Directory]::CreateDirectory("$root/Managed")
[void][IO.Directory]::CreateDirectory("$root/Intermediate/Bindings")
[void][IO.Directory]::CreateDirectory($work)
[IO.File]::WriteAllText("$root/Intermediate/Bindings/surface.json", '{"components":[]}')
$scan = "$work/Live.json"
$record = '{"path":"/Game/Parts/Stock.Stock","kind":"struct","layout":"11111111111111111111111111111111","fields":[{"name":"Amount","type":"int32"}]}'
$actor = '{"path":"/Game/Parts/BP_Store.BP_Store_C","kind":"actor","members":[{"name":"Count","type":"struct:/Game/Parts/Stock.Stock","writable":true}]}'

# Use exactly the arguments passed by the editor, without a separate CLI write.
function Invoke-EditorRefresh([switch] $ExpectFailure) {
    $message = (& dotnet $generator $root --blueprints $scan 2>&1 | Out-String)
    if (($LASTEXITCODE -ne 0) -ne [bool]$ExpectFailure) { throw "Unexpected editor refresh result. $message" }
}
function Assert-UnchangedPair([string] $SourceHash, [string] $SnapshotHash) {
    if ($SourceHash -cne (Get-FileHash -LiteralPath $blueprintSource).Hash -or
        $SnapshotHash -cne (Get-FileHash -LiteralPath $blueprintSnapshot).Hash) {
        throw 'A failed or unnecessary refresh modified one of the tracked files.'
    }
    if ((Get-ChildItem -LiteralPath "$root/Managed" -Force | Measure-Object).Count -ne 2) {
        throw 'Unexpected staging or backup file after refresh.'
    }
}

[IO.File]::WriteAllText($scan, "[$record,$actor]")
Sync-UnrealNetBlueprintSnapshot
if ([IO.File]::Exists($blueprintSource)) { throw 'Generated code for a project without a snapshot.' }
Invoke-EditorRefresh
if (![IO.File]::Exists($blueprintSource) -or [IO.File]::Exists($blueprintSnapshot)) { throw 'Editor changed snapshot opt-in.' }
if ($IsWindows) {
    $lock = [IO.File]::OpenRead($blueprintSource)
    try {
        [IO.File]::WriteAllText($scan, "[$actor,$($record.Replace('1111','2222'))]")
        $message = (& dotnet $generator $root --blueprints $scan --snapshot 2>&1 | Out-String)
        if (!$LASTEXITCODE -or [IO.File]::Exists($blueprintSnapshot)) { throw "Failed opt-in left a snapshot. $message" }
    } finally { $lock.Dispose() }
    [IO.File]::WriteAllText($scan, "[$record,$actor]")
}
Publish-UnrealNetBlueprints $scan -SaveSnapshot
$snapshot = (Get-FileHash -LiteralPath $blueprintSnapshot).Hash
[IO.File]::Delete($blueprintSnapshot)
[IO.File]::WriteAllText($scan, "[ $actor, $record ]")
Publish-UnrealNetBlueprints $scan -SaveSnapshot
if ($snapshot -cne (Get-FileHash -LiteralPath $blueprintSnapshot).Hash) { throw 'Unstable snapshot order.' }
[IO.File]::Delete($blueprintSource)
Sync-UnrealNetBlueprintSnapshot
$generated = [IO.File]::ReadAllText($blueprintSource)
if (!$generated.Contains('struct @Stock') -or !$generated.Contains('class BP_StoreProxy')) { throw 'Incomplete clean restore.' }
# Git on Windows can check out the same generated source with CRLF.
[IO.File]::WriteAllText($blueprintSource, $generated.ReplaceLineEndings("`r`n"))
$source = (Get-FileHash -LiteralPath $blueprintSource).Hash
Invoke-EditorRefresh
Assert-UnchangedPair $source $snapshot
Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
[IO.File]::WriteAllText($scan, "[$actor,$($record.Replace('1111','2222'))]")
try {
    Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
    throw 'Accepted an outdated live layout.'
} catch { if ($_.Exception.Message -notlike '*live Blueprint assets*') { throw } }
# Reject manual changes without replacing the tracked snapshot.
$old = [IO.File]::ReadAllText($blueprintSource)
[IO.File]::AppendAllText($blueprintSource, '// manual edit')
$edited = (Get-FileHash -LiteralPath $blueprintSource).Hash
Invoke-EditorRefresh -ExpectFailure
Assert-UnchangedPair $edited $snapshot
[IO.File]::WriteAllText($blueprintSource, $old)
if ($IsWindows) {
    # Read-sharing permits validation while preventing replacement. Locking the
    # second destination forces rollback after publishing the first one.
    foreach ($file in $blueprintSnapshot, $blueprintSource) {
        $lock = [IO.File]::OpenRead($file)
        try { Invoke-EditorRefresh -ExpectFailure } finally { $lock.Dispose() }
        Assert-UnchangedPair $source $snapshot
    }
}
$lease = [IO.File]::Open("$root/Intermediate/Bindings/BlueprintPublish.lock", 'CreateNew', 'Write', 'None')
try {
    Invoke-EditorRefresh -ExpectFailure
    try {
        Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
        throw 'Verified a snapshot during publication.'
    } catch { if ($_.Exception.Message -notlike '*BlueprintPublish.lock*') { throw } }
} finally { $lease.Dispose(); [IO.File]::Delete($lease.Name) }
Assert-UnchangedPair $source $snapshot
Invoke-EditorRefresh
if ($snapshot -ceq (Get-FileHash -LiteralPath $blueprintSnapshot).Hash -or
    $source -ceq (Get-FileHash -LiteralPath $blueprintSource).Hash) { throw 'Editor did not refresh both files.' }
Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
[IO.File]::WriteAllText($blueprintSource, $old)
try {
    Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
    throw 'Accepted an outdated proxy.'
} catch { if ($_.Exception.Message -notlike '*tracked snapshot and*') { throw } }
if ($source -cne (Get-FileHash -LiteralPath $blueprintSource).Hash) { throw 'Verification rewrote project source.' }
# An ordinary CLI update should preserve the opt-in, even if only the scan changed.
[IO.File]::WriteAllText($scan, "[$actor,$record]")
Publish-UnrealNetBlueprints $scan
Assert-UnchangedPair $source $snapshot
$archive = [IO.Compression.ZipFile]::Open($blueprintSnapshot, [IO.Compression.ZipArchiveMode]::Update)
try {
    $stream = $archive.GetEntry('UnrealNet.v1.sha256').Open()
    try { $stream.WriteByte(33) } finally { $stream.Dispose() }
} finally { $archive.Dispose() }
$damaged = (Get-FileHash -LiteralPath $blueprintSnapshot).Hash
[IO.File]::WriteAllText($scan, "[$actor,$($record.Replace('1111','3333'))]")
Invoke-EditorRefresh -ExpectFailure
Assert-UnchangedPair $source $damaged
[IO.File]::Delete($blueprintSource)
try {
    Sync-UnrealNetBlueprintSnapshot
    throw 'Accepted a damaged snapshot.'
} catch { if ($_.Exception.Message -notlike '*checksum failed*') { throw } }
if ([IO.File]::Exists($blueprintSource)) { throw 'A damaged snapshot produced game source.' }
Write-Host 'PASS Blueprint editor and CLI publication, rollback, deterministic snapshot, clean restore, read-only comparison and checksum failure.'
