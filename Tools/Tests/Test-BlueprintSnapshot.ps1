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
[void][IO.Directory]::CreateDirectory("$root/Managed")
[void][IO.Directory]::CreateDirectory("$root/Intermediate/Bindings")
[void][IO.Directory]::CreateDirectory($work)
[IO.File]::WriteAllText("$root/Intermediate/Bindings/surface.json", '{"components":[]}')
$scan = "$work/Live.json"
$record = '{"path":"/Game/Parts/Stock.Stock","kind":"struct","layout":"11111111111111111111111111111111","fields":[{"name":"Amount","type":"int32"}]}'
$actor = '{"path":"/Game/Parts/BP_Store.BP_Store_C","kind":"actor","members":[{"name":"Count","type":"struct:/Game/Parts/Stock.Stock","writable":true}]}'
[IO.File]::WriteAllText($scan, "[$record,$actor]")
Sync-UnrealNetBlueprintSnapshot
if ([IO.File]::Exists($blueprintSource)) { throw 'Generated code for a project without a snapshot.' }
Write-UnrealNetBlueprintSnapshot $scan
$snapshot = (Get-FileHash -LiteralPath $blueprintSnapshot).Hash
[IO.File]::WriteAllText($scan, "[ $actor, $record ]")
Write-UnrealNetBlueprintSnapshot $scan
if ($snapshot -cne (Get-FileHash -LiteralPath $blueprintSnapshot).Hash) { throw 'Unstable snapshot order.' }
Sync-UnrealNetBlueprintSnapshot
$generated = [IO.File]::ReadAllText($blueprintSource)
if (!$generated.Contains('struct @Stock') -or !$generated.Contains('class BP_StoreProxy')) { throw 'Incomplete clean restore.' }
# Git on Windows can check out the same generated source with CRLF.
[IO.File]::WriteAllText($blueprintSource, $generated.ReplaceLineEndings("`r`n"))
$source = (Get-FileHash -LiteralPath $blueprintSource).Hash
Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
[IO.File]::WriteAllText($scan, "[$actor,$($record.Replace('1111','2222'))]")
try {
    Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
    throw 'Accepted an outdated live layout.'
} catch { if ($_.Exception.Message -notlike '*live Blueprint assets*') { throw } }
Write-UnrealNetBlueprintSnapshot $scan
try {
    Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
    throw 'Accepted an outdated proxy.'
} catch { if ($_.Exception.Message -notlike '*tracked snapshot and*') { throw } }
if ($source -cne (Get-FileHash -LiteralPath $blueprintSource).Hash) { throw 'Verification rewrote project source.' }
$archive = [IO.Compression.ZipFile]::Open($blueprintSnapshot, [IO.Compression.ZipArchiveMode]::Update)
try {
    $stream = $archive.GetEntry('UnrealNet.v1.sha256').Open()
    try { $stream.WriteByte(33) } finally { $stream.Dispose() }
} finally { $archive.Dispose() }
[IO.File]::Delete($blueprintSource)
try {
    Sync-UnrealNetBlueprintSnapshot
    throw 'Accepted a damaged snapshot.'
} catch { if ($_.Exception.Message -notlike '*checksum failed*') { throw } }
if ([IO.File]::Exists($blueprintSource)) { throw 'A damaged snapshot produced game source.' }
Write-Host 'PASS deterministic Blueprint snapshot, clean restore, read-only live comparison and checksum failure.'
