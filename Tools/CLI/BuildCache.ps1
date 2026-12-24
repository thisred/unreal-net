param([string] $Path)

# Source checkouts rely on normal incremental builds. Packed SDKs have fixed file dates.
$marker = "$PSScriptRoot/../BuildId.txt"
if (![IO.File]::Exists($marker)) { return $Path }
$id = [IO.File]::ReadAllText($marker).Trim()
if ($id -cnotmatch '^[0-9A-F]{16}$') { throw 'Invalid SDK build ID.' }
return [IO.Path]::Combine($Path, $id)
