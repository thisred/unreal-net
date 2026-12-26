#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Managed,
    [Parameter(Mandatory)] [string] $Output,
    [Parameter(Mandatory)] [string] $Game,
    [Parameter(Mandatory)] [string] $PrivateKey,
    [Parameter(Mandatory)] [ValidateRange(2,2147483647)] [int] $Version,
    [Parameter(Mandatory)] [uri] $ManifestUrl,
    [ValidateRange(1,30)] [int] $TimeoutSeconds = 8,
    [switch] $GenerateKey
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Get-Item -LiteralPath $Managed).FullName
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$keyFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PrivateKey)
$config = Join-Path $root 'Orbit.Update.json'
$manifest = Join-Path $destination 'manifest.json'
if (!$ManifestUrl.IsAbsoluteUri -or $ManifestUrl.UserInfo -or $ManifestUrl.Fragment -or $ManifestUrl.Query -or
    !$ManifestUrl.AbsolutePath.EndsWith('/manifest.json', [StringComparison]::Ordinal) -or
    ($ManifestUrl.Scheme -cne 'https' -and !($ManifestUrl.Scheme -ceq 'http' -and $ManifestUrl.IsLoopback))) {
    throw 'Use HTTPS or local HTTP with a URL ending in /manifest.json.'
}
foreach ($folder in @($destination, $root)) {
    $relative = [IO.Path]::GetRelativePath($folder, $keyFile)
    if (![IO.Path]::IsPathRooted($relative) -and $relative -notmatch '^\.\.[\\/]') {
        throw 'Keep the private key outside the game and distribution directories.'
    }
}
foreach ($dll in 'Orbit.Host','Orbit.Bindings','Orbit.Contracts','Orbit.Game') {
    if (![IO.File]::Exists((Join-Path $root "$dll.dll"))) { throw "Missing $dll.dll in $root." }
}
$gameFile = Get-Item -LiteralPath $Game
if ($gameFile.Length -le 0 -or $gameFile.Length -gt 64MB -or
    [Reflection.AssemblyName]::GetAssemblyName($gameFile.FullName).Name -cne 'Orbit.Game') {
    throw 'Publish a compatible Orbit.Game assembly of at most 64 MiB.'
}

# Validate the very bytes that will be signed before creating any release files.
$image = [IO.File]::ReadAllBytes($gameFile.FullName)
$digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($image))
$checked = & dotnet run --file "$PSScriptRoot/CheckGameUpdate.cs" -- $root $gameFile.FullName
if ($LASTEXITCODE -or @($checked)[-1] -cne $digest) {
    throw 'Cannot confirm compatibility with the packaged Blueprint contracts. Rebuild the package or use a compatible update.'
}

function Write-ReleaseFile([string] $File, [byte[]] $Bytes) {
    $stream = [IO.File]::Open($File, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    try { $stream.Write($Bytes, 0, $Bytes.Length); $stream.Flush($true) } finally { $stream.Dispose() }
}
function ConvertTo-ReleaseBytes($Value) {
    return ,([Text.Encoding]::UTF8.GetBytes(($Value | ConvertTo-Json -Compress)))
}
$signer = [Security.Cryptography.ECDsa]::Create([Security.Cryptography.ECCurve+NamedCurves]::nistP256)
try {
    if ($GenerateKey) {
        if (Test-Path -LiteralPath $config) { throw 'The game is already configured. Reuse the signing key.' }
        $base64 = [Convert]::ToBase64String($signer.ExportPkcs8PrivateKey(), [Base64FormattingOptions]::InsertLineBreaks)
        $pem = "-----BEGIN PRIVATE KEY-----`n$base64`n-----END PRIVATE KEY-----`n"
        Write-ReleaseFile $keyFile ([Text.Encoding]::ASCII.GetBytes($pem))
    } else {
        $pem = [IO.File]::ReadAllText($keyFile)
        if ($pem -notmatch '(?s)^\s*-----BEGIN PRIVATE KEY-----\s*([a-zA-Z0-9+/=\s]+)-----END PRIVATE KEY-----\s*$') {
            throw 'Use an ECDSA P-256 PKCS#8 PEM key file.'
        }
        $bytes = [Convert]::FromBase64String($Matches[1])
        $used = 0
        $signer.ImportPkcs8PrivateKey($bytes, [ref]$used)
        if ($used -ne $bytes.Length -or $signer.ExportParameters($false).Curve.Oid.Value -ne '1.2.840.10045.3.1.7') {
            throw 'Use an ECDSA P-256 PKCS#8 PEM key file.'
        }
    }
    $public = [Convert]::ToBase64String($signer.ExportSubjectPublicKeyInfo())
    if (Test-Path -LiteralPath $config) {
        $settings = Get-Content -LiteralPath $config -Raw | ConvertFrom-Json
        if ($settings.Format -ne 1 -or $settings.BuildId -cnotmatch '^[a-f0-9]{32}$' -or
            $settings.ManifestUrl -cne $ManifestUrl.AbsoluteUri -or $settings.PublicKey -cne $public) {
            throw 'The signing key or URL does not match the packaged update configuration.'
        }
        $buildId = $settings.BuildId
    } else {
        if (Test-Path -LiteralPath $manifest) { throw 'A new client build needs its own publication directory.' }
        $buildId = [guid]::NewGuid().ToString('N')
        $settings = [ordered]@{Format=1; BuildId=$buildId; ManifestUrl=$ManifestUrl.AbsoluteUri
            PublicKey=$public; TimeoutSeconds=$TimeoutSeconds}
    }
    if (Test-Path -LiteralPath $manifest) {
        $last = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
        $previous = [Convert]::FromBase64String($last.Payload)
        if (!$signer.VerifyData($previous, [Convert]::FromBase64String($last.Signature), [Security.Cryptography.HashAlgorithmName]::SHA256)) {
            throw 'Existing release manifest has an invalid signature.'
        }
        $prior = [Text.Encoding]::UTF8.GetString($previous) | ConvertFrom-Json
        if ($prior.BuildId -cne $buildId -or $prior.Version -ge $Version) {
            throw 'Use a strictly newer version for the same client build.'
        }
    }
    $payload = ConvertTo-ReleaseBytes ([ordered]@{Format=1; BuildId=$buildId; Version=$Version; Size=$image.Length; Sha256=$digest})
    $signature = $signer.SignData($payload, [Security.Cryptography.HashAlgorithmName]::SHA256)
    $envelope = ConvertTo-ReleaseBytes ([ordered]@{Payload=[Convert]::ToBase64String($payload); Signature=[Convert]::ToBase64String($signature)})
    $folder = [IO.Directory]::CreateDirectory((Join-Path $destination $Version.ToString())).FullName
    $file = Join-Path $folder 'Orbit.Game.dll'
    if (Test-Path -LiteralPath $file) {
        if ((Get-FileHash -LiteralPath $file).Hash -cne $digest) { throw 'This version already contains a different binary.' }
    } else {
        Write-ReleaseFile $file $image
    }
    if (!(Test-Path -LiteralPath $config)) { Write-ReleaseFile $config (ConvertTo-ReleaseBytes $settings) }
    $staging = "$manifest.$([guid]::NewGuid().ToString('N')).tmp"
    Write-ReleaseFile $staging $envelope
    [IO.File]::Move($staging, $manifest, $true)
    Write-Host "Published Orbit.Game v$Version for build $buildId in $destination."
} finally {
    $signer.Dispose()
}
