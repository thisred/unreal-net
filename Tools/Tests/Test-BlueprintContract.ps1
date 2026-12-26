#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Sdk = "$PSScriptRoot/../..",
    [string] $Bindings = "$PSScriptRoot/../../Managed/Bindings/OrbitBindings.g.cs",
    [string] $Work = "$PSScriptRoot/../../out/Contract-$([guid]::NewGuid().ToString('N'))"
)
$ErrorActionPreference = 'Stop'
$null = New-Item -ItemType Directory -Path $Work
Copy-Item -LiteralPath "$PSScriptRoot/BlueprintContractTests.cs" -Destination $Work
# Build as a friend of Bindings to supply an isolated UE function table.
@'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net11.0</TargetFramework>
    <AssemblyName>Orbit.Host</AssemblyName>
    <OutputType>Exe</OutputType>
    <AllowUnsafeBlocks>true</AllowUnsafeBlocks>
    <ImplicitUsings>enable</ImplicitUsings>
    <Nullable>enable</Nullable>
    <TreatWarningsAsErrors>true</TreatWarningsAsErrors>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="$(OrbitSdk)/Managed/Bindings/Orbit.Bindings.csproj" />
    <ProjectReference Include="$(OrbitSdk)/Tools/BehaviorGenerator/Orbit.BehaviorGenerator.csproj"
                      OutputItemType="Analyzer" ReferenceOutputAssembly="false" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$Work/Contract.csproj" -Encoding utf8NoBOM
& dotnet build "$Work/Contract.csproj" -c Release --nologo -v:q --artifacts-path "$Work/build" `
    "-p:OrbitSdk=$Sdk" "-p:OrbitBindingsFile=$Bindings"
if ($LASTEXITCODE) { throw 'Blueprint contract probe failed to compile.' }
& dotnet "$Work/build/bin/Contract/release/Orbit.Host.dll"
if ($LASTEXITCODE) { throw 'Blueprint contract probe failed.' }
