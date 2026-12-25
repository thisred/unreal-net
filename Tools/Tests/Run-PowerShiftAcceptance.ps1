#requires -Version 7.2
# Run from a source checkout. Use a single disposable game for editor and Shipping checks.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Engine,
    [string] $Project,
    [ValidateSet('All','Editor','Shipping','ShippingClient','Dedicated','Inputs')] [string] $Phase = 'All'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repo = (Resolve-Path -LiteralPath "$PSScriptRoot/../..").ProviderPath
$Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath
$sample = 'Samples/PowerShiftManaged'
$owned = !$Project
$network = $Phase -in 'Dedicated','ShippingClient'
if ($Phase -eq 'Dedicated') {
    . "$repo/Tools/CLI/Build.ps1"
    Assert-UnrealNetServerEngine $Engine
    # The network fixture adds a partial player controller and a server target.
    if (!$owned) { throw 'Omit -Project for the separate Dedicated build and reconnect test.' }
}
$files = @(git -C $repo ls-files -- $sample)
if ($LASTEXITCODE -or $files -notcontains "$sample/PowerShiftManaged.uproject") { throw 'Use a full source checkout.' }
if ($owned) {
    $output = [IO.Directory]::CreateDirectory("$repo/out").FullName
    if ((Get-Item -LiteralPath $output).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Use an unlinked out directory.' }
    $id = [guid]::NewGuid().ToString('N')
    $parent = [IO.Path]::GetFullPath("$output/Acceptance-$id")
    if (Test-Path -LiteralPath $parent) { throw "Unexpected existing directory $parent." }
    [IO.Directory]::CreateDirectory($parent) | Out-Null
    [IO.File]::WriteAllText("$parent/.acceptance", $id)
    $Project = [IO.Directory]::CreateDirectory("$parent/PowerShiftManaged").FullName
    [IO.Directory]::CreateDirectory("$parent/PowerShiftShared") | Out-Null
    [IO.File]::Copy("$repo/Samples/PowerShiftShared/TestRules.py", "$parent/PowerShiftShared/TestRules.py")
    foreach ($file in $files) {
        $destination = Join-Path $Project $file.Substring($sample.Length + 1)
        [IO.Directory]::CreateDirectory((Split-Path -Parent $destination)) | Out-Null
        [IO.File]::Copy("$repo/$file", $destination)
    }
} else {
    $Project = (Resolve-Path -LiteralPath $Project).ProviderPath
    if ($Project -notmatch '[/\\]out[/\\](.*[/\\])?PowerShiftManaged$' -or
        (Get-Item -LiteralPath $Project).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Reuse an isolated PowerShiftManaged copy under out/.'
    }
}
function Assert-SampleInputs {
    if ($Phase -in 'All','Editor','Inputs') {
        $rules = Join-Path (Split-Path $Project -Parent) 'PowerShiftShared/TestRules.py'
        if ((Get-FileHash -LiteralPath $rules).Hash -cne
            (Get-FileHash -LiteralPath "$repo/Samples/PowerShiftShared/TestRules.py").Hash) {
            throw "PowerShift rule checks differ from the source checkout: $rules"
        }
    }
    foreach ($file in $files) {
        $copy = Join-Path $Project $file.Substring($sample.Length + 1)
        if ((Get-FileHash -LiteralPath "$repo/$file").Hash -cne (Get-FileHash -LiteralPath $copy).Hash) {
            throw "PowerShift copy differs from the source checkout: $file"
        }
    }
    foreach ($source in Get-ChildItem -LiteralPath "$Project/Managed" -Filter '*.cs' -File) {
        if ($network -and $source.Name -ceq 'AShiftController.ServerProbe.cs') { continue }
        if ("$sample/Managed/$($source.Name)" -notin $files) { throw "Remove the outstanding probe before the full run: $source" }
    }
}
Write-Host "PowerShift acceptance in $Project"
Assert-SampleInputs
if ($network) {
    $probe = "$Project/Managed/AShiftController.ServerProbe.cs"
    $addedProbe = !(Test-Path -LiteralPath $probe)
    & "$PSScriptRoot/Test-ShiftServer.ps1" -Project $Project -SeedOnly
    $probeHash = (Get-FileHash -LiteralPath $probe).Hash
    $package = "$Project/out/Package"
    $server = $null
    if ($Phase -eq 'Dedicated') {
        & "$repo/unreal-net.ps1" server $Project -Engine $Engine
        $server = "$package/WindowsServer/PowerShiftManaged/Binaries/Win64/PowerShiftManagedServer-Win64-Shipping.exe"
    } else {
        Write-Host 'Testing a Shipping client against UnrealEditor -server. No Shipping server is built.'
        & "$repo/unreal-net.ps1" prepare $Project -Engine $Engine
    }
    & "$repo/unreal-net.ps1" build $Project -Engine $Engine
    $client = "$package/Windows/PowerShiftManaged/Binaries/Win64/PowerShiftManaged-Win64-Shipping.exe"
    & "$PSScriptRoot/Test-ShiftServer.ps1" -Project $Project -Engine $Engine -Prepared -ServerExe $server -ClientExe $client
    Assert-SampleInputs
    if ($addedProbe -and !$owned) {
        if ((Get-FileHash -LiteralPath $probe).Hash -cne $probeHash) { throw "Probe changed during the run: $probe" }
        Remove-Item -LiteralPath $probe
    }
}
if ($Phase -in 'All','Editor') {
    & "$repo/unreal-net.ps1" prepare $Project -Engine $Engine
    & "$PSScriptRoot/Test-PowerLab.ps1" -Project $Project -Engine $Engine
    & "$PSScriptRoot/Test-ShiftAnimation.ps1" -Project $Project -Engine $Engine -Prepared
    & "$PSScriptRoot/Test-ShiftAsync.ps1" -Project $Project -Engine $Engine -Prepared
    & "$PSScriptRoot/Test-ShiftAssets.ps1" -Project $Project -Engine $Engine -Prepared
    & "$PSScriptRoot/Test-ShiftAbility.ps1" -Project $Project -Engine $Engine -Prepared
    & "$PSScriptRoot/Test-ShiftAI.ps1" -Project $Project -Engine $Engine -Prepared
    & "$PSScriptRoot/Test-ShiftMethods.ps1" -Project $Project -Engine $Engine
    Assert-SampleInputs
}
if ($Phase -in 'All','Shipping') {
    & "$repo/unreal-net.ps1" build $Project -Engine $Engine
    & "$repo/Samples/PowerShiftShared/Test-Play.ps1" -Project $Project -Edition Managed -Engine $Engine -HotReload
    & "$repo/Samples/PowerShiftShared/Test-Play.ps1" -Project $Project -Edition Managed -Engine $Engine -HotReload -Challenge
    Assert-SampleInputs
}
if ($owned) {
    $actual = Get-Item -LiteralPath $parent -Force
    if ($actual.FullName -cne $parent -or $actual.Parent.FullName -cne $output -or $actual.Name -cne "Acceptance-$id" -or
        $actual.Attributes -band [IO.FileAttributes]::ReparsePoint -or
        (Get-ChildItem -LiteralPath $parent -Recurse -Force -Attributes ReparsePoint) -or
        [IO.File]::ReadAllText("$parent/.acceptance") -cne $id) { throw 'Unexpected acceptance directory.' }
    Remove-Item -LiteralPath $actual.FullName -Force -Recurse
}
Write-Host "PASS PowerShift $Phase. All tracked sample inputs are unchanged."
