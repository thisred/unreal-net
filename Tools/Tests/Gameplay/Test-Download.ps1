#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath "$PSScriptRoot/../../..").Path
$work = [IO.Path]::Combine($root, 'out', "Download-$([guid]::NewGuid().ToString('N'))")
if (Test-Path -LiteralPath $work) { throw "Unexpected test directory: $work" }
[IO.Directory]::CreateDirectory($work) | Out-Null
# Run the actual standalone host and bindings with a local HTTP fixture and a three-slot UE table.
Copy-Item -LiteralPath "$PSScriptRoot/Download.cs" -Destination $work
@'
<Project>
  <PropertyGroup Condition="'$(MSBuildProjectName)' == 'Orbit.Host'">
    <OutputType>Exe</OutputType>
    <StartupObject>DownloadTests</StartupObject>
  </PropertyGroup>
  <ItemGroup Condition="'$(MSBuildProjectName)' == 'Orbit.Host'">
    <Compile Include="$(MSBuildThisFileDirectory)Download.cs" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$work/Test.targets" -Encoding utf8NoBOM
& dotnet build "$root/Managed/Host/Orbit.Host.csproj" -c Release --nologo -v:q --artifacts-path "$work/build" `
    -p:OrbitStandalone=true "-p:CustomAfterMicrosoftCommonTargets=$work/Test.targets" -o "$work/runner"
if ($LASTEXITCODE) { throw "Download test build failed. See $work" }
& dotnet "$work/runner/Orbit.Host.dll"
if ($LASTEXITCODE) { throw "Download test failed. See $work" }
$dir = Get-Item -LiteralPath $work
if ($dir.FullName -ne $work -or $dir.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unsafe temporary path: $work" }
Remove-Item -LiteralPath $work -Recurse -Force
