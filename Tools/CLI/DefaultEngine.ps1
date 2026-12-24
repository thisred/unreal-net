# Keep the SDK portable between Epic Launcher and per-user UE installations.
$registered = Get-ItemPropertyValue -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -Name '5.9' -ErrorAction SilentlyContinue
if (!$registered) {
    $registered = Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.9' -Name InstalledDirectory -ErrorAction SilentlyContinue
}
foreach ($candidate in $registered, "$HOME\Epic Games\UE_5.9", "$env:ProgramFiles\Epic Games\UE_5.9") {
    if ($candidate -and [IO.File]::Exists("$candidate\Engine\Build\Build.version")) {
        return [IO.Path]::TrimEndingDirectorySeparator($candidate)
    }
}
# init, compile and hotfix can run without a local engine installation.
return "$env:ProgramFiles\Epic Games\UE_5.9"
