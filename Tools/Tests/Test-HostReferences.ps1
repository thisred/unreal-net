#requires -Version 7.2
# Exercise standalone publishing across a revision change without modifying git.
$ErrorActionPreference = 'Stop'
$sdk = (Resolve-Path "$PSScriptRoot/../..").Path
$testRoot = "$sdk/out/HostRefs-$([guid]::NewGuid().ToString('N').Substring(0,8))"
$build = "$testRoot/Build"
$references = "$testRoot/Game References"
[IO.Directory]::CreateDirectory($references) | Out-Null
$assemblies = 'Orbit.Bindings.dll','Orbit.Contracts.dll'
& dotnet build "$sdk/Managed/Contracts/Orbit.Contracts.csproj" -c Release --artifacts-path $build `
    -p:OrbitStandalone=true -p:SourceRevisionId=1111111111111111111111111111111111111111 --nologo -v:q
if ($LASTEXITCODE) { throw 'Failed to compile standalone game references.' }
foreach ($assembly in $assemblies) {
    Copy-Item -LiteralPath "$build/bin/Orbit.Contracts/release/$assembly" -Destination $references
}
foreach ($editor in $false,$true) {
    $destination = "$testRoot/Host-$editor"
    & dotnet publish "$sdk/Managed/Host/Orbit.Host.csproj" -c Release --artifacts-path $build -o $destination `
        -p:OrbitStandalone=true "-p:OrbitEditor=$editor" "-p:OrbitHostReferences=$references" `
        -p:SourceRevisionId=2222222222222222222222222222222222222222 --nologo -v:q
    if ($LASTEXITCODE) { throw "Failed to publish host (editor=$editor)." }
    $hostVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo("$destination/Orbit.Host.dll").ProductVersion
    foreach ($assembly in $assemblies) {
        $version = [Diagnostics.FileVersionInfo]::GetVersionInfo("$references/$assembly").ProductVersion
        if ($version -eq $hostVersion) { throw 'The test did not exercise different revisions.' }
        if ((Get-FileHash -LiteralPath "$references/$assembly").Hash -ne
            (Get-FileHash -LiteralPath "$destination/$assembly").Hash) {
            throw "$assembly changed during publish (editor=$editor)."
        }
    }
}
Write-Host 'PASS  Editor and Shipping hosts use the exact game reference DLLs across a revision change.'
