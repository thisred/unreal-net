#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$work = "$root/out/FeatureMethods-$([guid]::NewGuid().ToString('N').Substring(0,8))"
foreach ($folder in 'Entry','Rules','Runner') {
    [IO.Directory]::CreateDirectory("$work/$folder") | Out-Null
}

# Build a real ProjectReference pair with the same embedded baselines as PIE.
@'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net11.0</TargetFramework><AssemblyName>Game.Entry</AssemblyName></PropertyGroup>
  <ItemGroup><ProjectReference Include="../Rules/Rules.csproj" /></ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$work/Entry/Entry.csproj"
@'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net11.0</TargetFramework><AssemblyName>Game.Rules</AssemblyName></PropertyGroup>
</Project>
'@ | Set-Content -LiteralPath "$work/Rules/Rules.csproj"
'public sealed class Player { public int Score() => 10 + Rules.Bonus(); }' | Set-Content -LiteralPath "$work/Entry/Player.cs"
'public static class Rules { public static int Bonus() => 1; }' | Set-Content -LiteralPath "$work/Rules/Rules.cs"
@'
public static class Extras
{
    public static async System.Threading.Tasks.Task<int> Later() { await System.Threading.Tasks.Task.Yield(); return 7; }
    public static System.Collections.Generic.IEnumerable<int> Items() { yield return 8; }
}
'@ | Set-Content -LiteralPath "$work/Rules/Extras.cs"
$options = @('-c', 'Release', '--nologo', '-v:q', '-p:Optimize=false', '-p:DebugType=embedded',
    '-p:EmbedAllSources=true', "-p:CustomAfterMicrosoftCommonTargets=$root/Tools/CLI/EditorMethods.targets")
& dotnet build "$work/Entry" @options --artifacts-path "$work/artifacts"
if ($LASTEXITCODE) { throw 'Building editor fixture failed.' }
& dotnet build "$work/Rules" @options --artifacts-path "$work/legacy" -p:AssemblyName=Orbit.Game
if ($LASTEXITCODE) { throw 'Building single-DLL editor fixture failed.' }

@'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <OutputType>Exe</OutputType><TargetFramework>net11.0</TargetFramework>
    <ImplicitUsings>enable</ImplicitUsings><Nullable>enable</Nullable><TreatWarningsAsErrors>true</TreatWarningsAsErrors>
  </PropertyGroup>
  <ItemGroup>
    <Compile Include="../../../Managed/Host/MethodUpdates.cs" />
    <Compile Include="../../../Tools/Tests/FeatureMethods.cs" />
    <Reference Include="Microsoft.CodeAnalysis" HintPath="$(MSBuildToolsPath)/Roslyn/bincore/Microsoft.CodeAnalysis.dll" />
    <Reference Include="Microsoft.CodeAnalysis.CSharp" HintPath="$(MSBuildToolsPath)/Roslyn/bincore/Microsoft.CodeAnalysis.CSharp.dll" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$work/Runner/Runner.csproj"
& dotnet build "$work/Runner" -c Release --nologo -v:q
if ($LASTEXITCODE) { throw 'Building method test failed.' }
$previous = $env:DOTNET_MODIFIABLE_ASSEMBLIES
try {
    $env:DOTNET_MODIFIABLE_ASSEMBLIES = 'debug'
    & dotnet "$work/Runner/bin/Release/net11.0/Runner.dll" $work
    if ($LASTEXITCODE) { throw 'Applying editor methods failed.' }
} finally {
    $env:DOTNET_MODIFIABLE_ASSEMBLIES = $previous
}
