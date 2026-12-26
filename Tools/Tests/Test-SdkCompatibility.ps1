#requires -Version 7.2
[CmdletBinding()]
param([string] $Root = "$PSScriptRoot/../..", [switch] $ArchiveOnly)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Root = (Get-Item -LiteralPath $Root).FullName
if (!$IsWindows) { throw 'The Win64 SDK tests require Windows.' }
if (![IO.File]::Exists("$Root/Pack-Sdk.ps1")) { throw "Expected a source checkout at $Root." }

function Get-SdkWhitelist {
    # Every production source in these folders must be shipped. Engine-generated
    # bindings, demo classes and repository-only tests are intentionally separate.
    $runtime = 'Plugins/OrbitBridge/Source/OrbitBridge'
    $groups = @{
        'Managed/Bindings' = '*.cs','*.csproj'
        'Managed/Contracts' = '*.cs','*.csproj'
        'Managed/Host' = '*.cs','*.csproj'
        'Tools/CLI' = '*.ps1','*.targets'
        'Tools/BehaviorGenerator' = '*.cs','*.csproj'
        'Tools/Generator' = '*.cs','*.csproj','Api.json','CoverageReport.html'
        'Tools/UhtExport' = '*.cs','*.csproj'
        'Tools/ScriptExport' = '*.cs','*.csproj'
        'Tools/Benchmarks' = '*.cs'
        'Tools/Editor/UnrealNetEditor/Private' = '*.h','*.cpp'
        "$runtime/Private" = '*.h','*.cpp','*.inl'
        "$runtime/Public" = '*.h'
        'Tools/Tests' = 'Test-Dynamic*.ps1','Test-Shift*.ps1','Run-DynamicTests.ps1','Run-PowerShiftProbe.ps1',
            'Test-Managed*.ps1','Test-Network.ps1','Test-PowerShift*.ps1','Test-PowerLab.ps1','Test-ModuleBindings.ps1',
            'Test-WorldQueries.ps1','WorldQueries.cs','QueryLab.cpp','PlayerProbes.cs','StartupUpdateTests.cs'
    }
    $skip = @('Managed/Bindings/OrbitBindings.g.cs','Managed/Contracts/IScanScreen.cs',
        'Managed/Contracts/MonsterState.cs','Managed/Contracts/ScanScriptState.cs','Managed/Host/PanelSession.cs',
        "$runtime/Private/OrbitGenerated.inl","$runtime/Public/OrbitScriptTypes.h")
    foreach ($folder in $groups.Keys) {
        foreach ($item in Get-ChildItem -LiteralPath "$Root/$folder" -File) {
            $path = "$folder/$($item.Name)"
            if ($path -cin $skip -or $path -clike 'Managed/Host/*Probe.cs' -or $path -clike 'Tools/ScriptExport/*Tests.cs') { continue }
            foreach ($pattern in $groups[$folder]) {
                if ($item.Name -clike $pattern) { $path; break }
            }
        }
    }
    'unreal-net.ps1','Export-Uht.ps1','Test-Editor.ps1','Managed/Directory.Build.props','Tools/BuildId.txt',
        'Tools/Tests/Gameplay/Test-Graph.ps1','Tools/Updates/Publish-GameUpdate.ps1','Tools/Updates/CheckGameUpdate.cs',
        'Tools/Editor/UnrealNetEditor/UnrealNetEditor.Build.cs','Plugins/OrbitBridge/OrbitBridge.uplugin',
        "$runtime/OrbitBridge.Build.cs"
    foreach ($file in '.gitignore','README.md','FirstGame.uproject','Config/DefaultEngine.ini','Config/DefaultGame.ini',
        'Content/.gitkeep','Source/FirstGame.Target.cs','Source/FirstGameEditor.Target.cs',
        'Source/FirstGame/FirstGame.Build.cs','Source/FirstGame/FirstGame.cpp','Managed/FirstGame.csproj',
        'Managed/GameEntry.cs','Managed/AFirstGameBeacon.cs') { "Samples/FirstGame/$file" }
}

function Test-SdkArchive([string] $Archive, [string] $Sdk) {
    $required = [Collections.Generic.HashSet[string]]::new([string[]]@(Get-SdkWhitelist), [StringComparer]::Ordinal)
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $inputs = [Collections.Generic.List[string]]::new()
    $zip = [IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        foreach ($entry in $zip.Entries) {
            $file = $entry.FullName
            if (!$seen.Add($file) -or !$required.Remove($file)) { throw "Unexpected or duplicate SDK path: $file" }
            if ($entry.LastWriteTime.DateTime -ne [datetime]'2000-01-01') { throw "Non-reproducible metadata: $file" }
            if ($file -cin 'Tools/BuildId.txt','Plugins/OrbitBridge/OrbitBridge.uplugin') { continue }
            $reader = $entry.Open()
            try { $hash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($reader)) }
            finally { $reader.Dispose() }
            if ($hash -cne (Get-FileHash -LiteralPath "$Root/$file").Hash) { throw "Wrong SDK contents: $file" }
            if ($file -cmatch '^(Managed|Tools)/.+\.(cs|csproj|props|targets)$') { $inputs.Add("$file $hash") }
        }
        if ($required.Count) { throw "Missing SDK files: $(($required | Sort-Object) -join ', ')" }
    } finally { $zip.Dispose() }
    [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $Sdk)
    $bytes = [Text.Encoding]::UTF8.GetBytes(($inputs -join "`n"))
    $id = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)).Substring(0,16)
    if ([IO.File]::ReadAllText("$Sdk/Tools/BuildId.txt") -cne $id -or
        (& "$Sdk/Tools/CLI/BuildCache.ps1" $work) -cne [IO.Path]::Combine($work,$id)) {
        throw 'SDK build ID and compiler cache key differ.'
    }

    $descriptor = Get-Content -LiteralPath "$Sdk/Plugins/OrbitBridge/OrbitBridge.uplugin" -Raw | ConvertFrom-Json
    if ($descriptor.FileVersion -ne 3 -or $descriptor.Version -lt 1 -or
        ($descriptor.SupportedTargetPlatforms -join ',') -cne 'Win64' -or $descriptor.Modules.Count -ne 1 -or
        $descriptor.Modules[0].Name -cne 'OrbitBridge' -or $descriptor.Modules[0].Type -cne 'Runtime' -or
        ($descriptor.Modules[0].PlatformAllowList -join ',') -cne 'Win64') { throw 'Invalid Win64 runtime descriptor.' }
    $template = "$Sdk/Samples/FirstGame"
    if ((Get-Content -LiteralPath "$template/FirstGame.uproject" -Raw | ConvertFrom-Json).EngineAssociation -cne '5.9') {
        throw 'Expected the UE 5.9 project template.'
    }
    foreach ($file in 'FirstGame.Target.cs','FirstGameEditor.Target.cs') {
        $text = [IO.File]::ReadAllText("$template/Source/$file")
        if (!$text.Contains('BuildSettingsVersion.V8') -or !$text.Contains('EngineIncludeOrderVersion.Unreal5_9')) {
            throw "Outdated UE build settings: $file"
        }
    }
    foreach ($file in 'Managed/Directory.Build.props','Samples/FirstGame/Managed/FirstGame.csproj',
        'Tools/ScriptExport/Orbit.ScriptExport.csproj','Tools/Generator/Orbit.Generator.csproj',
        'Tools/BehaviorGenerator/Orbit.BehaviorGenerator.csproj') {
        if (![IO.File]::ReadAllText("$Sdk/$file").Contains('<TargetFramework>net11.0</TargetFramework>')) {
            throw "Expected a .NET 11 target in $file."
        }
    }
    foreach ($script in Get-ChildItem -LiteralPath $Sdk -Recurse -File -Filter '*.ps1') {
        $errors = $null
        [void][Management.Automation.Language.Parser]::ParseFile($script.FullName, [ref]$null, [ref]$errors)
        if ($errors) { throw "Script parser error in $script. $($errors[0])" }
    }
    Write-Host "PASS SDK $id, $($seen.Count) allowed files, UE 5.9 and .NET 11."
}

function Test-BindingTable {
    $managed = [IO.File]::ReadAllText("$Root/Managed/Bindings/OrbitBindings.g.cs")
    $native = [IO.File]::ReadAllText("$Root/Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl")
    $schema = [regex]::Match($managed, 'const ulong Schema = (0x[0-9A-Fa-f]{16})UL;').Groups[1].Value
    $counts = [regex]::Matches($managed, 'internal const int FunctionCount = (\d+);')
    $table = [regex]::Matches($native, 'reinterpret_cast<FOrbitFunction>\(&([a-zA-Z0-9_]+)\)')
    if (!$schema -or !$native.Contains("OrbitSchema = ${schema}ULL;") -or $counts.Count -ne 2) {
        throw 'Native and C# binding schemas differ. Refresh the checked-in bindings together.'
    }
    $offset = [int]$counts[0].Groups[1].Value
    $world = [int]$counts[1].Groups[1].Value
    if ($offset -lt 1 -or $world -lt 1 -or $offset + $world -ne $table.Count) { throw 'Binding function count differs.' }
    $slots = [Collections.Generic.HashSet[int]]::new()
    foreach ($slot in [regex]::Matches($managed, 'internal const int (\w+)Slot = (\d+);')) {
        $index = [int]$slot.Groups[2].Value
        if (!$slots.Add($index) -or $index -ge $world -or
            $table[$offset + $index].Groups[1].Value -cne $slot.Groups[1].Value) {
            throw "Mismatched C# and native function at world slot $index."
        }
    }
    if (!$slots.Count) { throw 'Missing managed function slots.' }
    Write-Host "PASS C# / C++ schema $schema, $offset widget and $world world functions."
}

function Build-ReloadProbes([string] $HostFolder, [string] $Exporter) {
    $fixture = "$work/probe"
    $null = New-Item -ItemType Directory -Path $fixture
    Copy-Item -LiteralPath "$Root/Tools/Tests/ReloadCandidate.cs" -Destination $fixture
    @'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net11.0</TargetFramework>
    <ImplicitUsings>enable</ImplicitUsings>
    <AssemblyName>Orbit.Game</AssemblyName>
  </PropertyGroup>
  <ItemGroup>
    <Reference Include="Orbit.Bindings" HintPath="$(HostFolder)/Orbit.Bindings.dll" />
    <Reference Include="Orbit.Contracts" HintPath="$(HostFolder)/Orbit.Contracts.dll" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath "$fixture/Probe.csproj" -Encoding utf8NoBOM
    foreach ($variant in 'BASELINE','PROPERTY','FUNCTION','COMPATIBLE') {
        & dotnet build $fixture -c Release --nologo -v:q --artifacts-path "$work/probe-build" `
            "-p:DefineConstants=$variant" "-p:HostFolder=$HostFolder"
        if ($LASTEXITCODE) { throw "Could not build the $variant reload game." }
        $target = if ($variant -eq 'BASELINE') { 'Orbit.Game' } else { $variant }
        Copy-Item -LiteralPath "$work/probe-build/bin/Probe/release/Orbit.Game.dll" -Destination "$HostFolder/$target.dll"
        $result = "$work/export-$variant"
        & dotnet $Exporter --assembly "$HostFolder/$target.dll" $result
        if ($LASTEXITCODE) { throw "Could not export the $variant reload game." }
        $header = (Get-FileHash -LiteralPath "$result/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h").Hash
        $editor = (Get-Content -LiteralPath "$result/Intermediate/UnrealNet/EditorTypes.json" -Raw | ConvertFrom-Json).staticHash
        if ($variant -eq 'BASELINE') { $baseHeader = $header; $baseEditor = $editor; continue }
        $compatible = $variant -eq 'COMPATIBLE'
        if (($header -ceq $baseHeader) -ne $compatible -or ($editor -ceq $baseEditor) -ne $compatible) {
            throw "Unexpected Blueprint contract compatibility in standalone or editor for $variant."
        }
    }
}

function Invoke-SdkTests([string] $Sdk) {
    # The archive intentionally has no generated UE headers. Use the checked-in
    # binding surface as the UHT input only after verifying the unmodified ZIP.
    $bindings = "$Root/Managed/Bindings/OrbitBindings.g.cs"
    $argsBuild = @('-c','Release','--nologo','-v:q','--artifacts-path',"$work/build")
    & dotnet build "$Sdk/Tools/Generator" @argsBuild
    if ($LASTEXITCODE) { throw 'Packaged generator failed to compile.' }
    & "$Root/Tools/Tests/Test-BlueprintSnapshot.ps1" -Sdk $Sdk -Artifacts "$work/build"
    & dotnet build "$Sdk/Managed/Host" @argsBuild -p:OrbitStandalone=true -p:OrbitServer=true "-p:OrbitBindingsFile=$bindings"
    if ($LASTEXITCODE) { throw 'Packaged server host failed to compile.' }

    # Exercise the real packaged dispatch code in a separate executable build.
    $dispatchTargets = "$work/HostDispatch.targets"
    Copy-Item -LiteralPath "$Root/Tools/Tests/HostDispatch.cs" -Destination "$work/HostDispatch.cs"
    @'
<Project>
  <PropertyGroup Condition="'$(MSBuildProjectName)' == 'Orbit.Host'"><OutputType>Exe</OutputType></PropertyGroup>
  <ItemGroup Condition="'$(MSBuildProjectName)' == 'Orbit.Host'">
    <Compile Include="$(MSBuildThisFileDirectory)HostDispatch.cs" />
  </ItemGroup>
</Project>
'@ | Set-Content -LiteralPath $dispatchTargets -Encoding utf8NoBOM
    & dotnet build "$Sdk/Managed/Host" -c Release --nologo -v:q --artifacts-path "$work/dispatch" -p:OrbitStandalone=true `
        -p:OrbitServer=true "-p:OrbitBindingsFile=$bindings" "-p:CustomAfterMicrosoftCommonTargets=$dispatchTargets"
    if ($LASTEXITCODE) { throw 'Host dispatch probe failed to compile.' }
    $hostRoot = "$work/dispatch/bin/Orbit.Host.Player/release"
    & dotnet build "$Sdk/Tools/ScriptExport" @argsBuild -p:OrbitStandalone=true "-p:OrbitBindingsFile=$bindings"
    if ($LASTEXITCODE) { throw 'Packaged exporter failed to compile.' }
    Build-ReloadProbes $hostRoot "$work/build/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
    $publish = @{
        Managed = $hostRoot; Output = "$work/releases"; PrivateKey = "$work/key.pem"; GenerateKey = $true
        Version = 2; ManifestUrl = 'https://example.invalid/manifest.json'
    }
    try {
        & "$Sdk/Tools/Updates/Publish-GameUpdate.ps1" @publish -Game "$hostRoot/PROPERTY.dll"
        throw 'The publisher signed a patch which refers to a missing Blueprint member.'
    } catch {
        if (!$_.Exception.Message.Contains('packaged Blueprint contracts') -or (Test-Path -LiteralPath $publish.PrivateKey)) { throw }
    }
    & "$Sdk/Tools/Updates/Publish-GameUpdate.ps1" @publish -Game "$hostRoot/COMPATIBLE.dll"
    if (!(Test-Path -LiteralPath "$work/releases/manifest.json")) { throw 'A compatible update was not published.' }
    & dotnet "$work/dispatch/bin/Orbit.Host.Player/release/Orbit.Host.dll"
    if ($LASTEXITCODE) { throw 'Host dispatch probe failed.' }
    & "$Root/Tools/Tests/Test-BlueprintContract.ps1" -Sdk $Sdk -Bindings $bindings -Work "$work/contract"

    $tests = "$Sdk/Tools/Tests"
    foreach ($file in 'Test-HostReferences.ps1','Test-CompileCandidate.ps1','Test-FeatureMethods.ps1','FeatureMethods.cs',
        'Gameplay/Download.cs','Gameplay/Test-Download.ps1') {
        Copy-Item -LiteralPath "$Root/Tools/Tests/$file" -Destination "$tests/$file"
    }
    Copy-Item -LiteralPath $bindings -Destination "$Sdk/Managed/Bindings"
    & "$tests/Test-HostReferences.ps1"
    & "$tests/Gameplay/Test-Graph.ps1"
    & "$tests/Test-FeatureMethods.ps1"
    & "$tests/Gameplay/Test-Download.ps1"
    & dotnet run --file "$tests/StartupUpdateTests.cs"
    if ($LASTEXITCODE) { throw 'Startup update tests failed.' }
    & "$tests/Test-CompileCandidate.ps1" -Bindings $bindings

    # Restore the demo-only sources for the full, non-standalone exporter tests.
    foreach ($folder in 'Managed/Game','Managed/Versions','Managed/Contracts','Tools/ScriptExport') {
        [IO.Directory]::CreateDirectory("$Sdk/$folder") | Out-Null
        foreach ($source in Get-ChildItem -LiteralPath "$Root/$folder" -File) {
            if ($source.Extension -in '.cs','.csproj' -and ![IO.File]::Exists("$Sdk/$folder/$($source.Name)")) {
                Copy-Item -LiteralPath $source.FullName -Destination "$Sdk/$folder"
            }
        }
    }
    & dotnet build "$Sdk/Tools/ScriptExport" -c Release --nologo -v:q --artifacts-path "$work/demo"
    if ($LASTEXITCODE) { throw 'Source exporter build failed.' }
    $exporter = "$work/demo/bin/Orbit.ScriptExport/release/Orbit.ScriptExport.dll"
    & dotnet $exporter --test
    if ($LASTEXITCODE) { throw 'Managed API and reflection compatibility failed.' }
    & dotnet $exporter "$work/export"
    if ($LASTEXITCODE) { throw 'Demo script export failed.' }
    $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
    if ([IO.File]::ReadAllText("$work/export/$header").ReplaceLineEndings() -cne
        [IO.File]::ReadAllText("$Root/$header").ReplaceLineEndings()) {
        throw 'The checked-in OrbitScriptTypes.h is stale. Regenerate it with the current exporter.'
    }
    Write-Host 'PASS Native script header matches the current .NET exporter.'
}

# All tools, test games, child-process temp files and build outputs live in this
# invocation's directory. -Root can point to a different, read-only checkout.
$parent = [IO.Directory]::CreateDirectory([IO.Path]::GetFullPath("$PSScriptRoot/../../out")).FullName
if ((Get-Item -LiteralPath $parent).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked output folder: $parent" }
$leaf = "SdkCheck-$([guid]::NewGuid().ToString('N').Substring(0,12))"
$work = [IO.Path]::Combine($parent, $leaf)
$environment = @{
    TEMP = "$work/tmp"; TMP = "$work/tmp"; DOTNET_CLI_HOME = "$work/home"; NUGET_PACKAGES = "$work/packages"
    DOTNET_CLI_TELEMETRY_OPTOUT = '1'; DOTNET_NOLOGO = '1'; DOTNET_GENERATE_ASPNET_CERTIFICATE = 'false'
    # VBCSCompiler keeps analyzer shadow copies open under TEMP after MSBuild exits.
    # Isolate this suite without stopping compiler servers used by other projects.
    MSBUILDDISABLENODEREUSE = '1'; DOTNET_CLI_USE_MSBUILD_SERVER = '0'; UseSharedCompilation = 'false'
}
$previous = @{}
New-Item -ItemType Directory -Path $work | Out-Null
Push-Location -LiteralPath $work
try {
    [IO.Directory]::CreateDirectory("$work/tmp") | Out-Null
    foreach ($key in $environment.Keys) {
        $previous[$key] = [Environment]::GetEnvironmentVariable($key)
        [Environment]::SetEnvironmentVariable($key,$environment[$key])
    }
    [IO.File]::WriteAllText("$work/global.json",'{"sdk":{"version":"11.0.100","rollForward":"latestFeature"}}')
    [IO.File]::WriteAllText("$work/NuGet.Config",'<configuration><packageSources><clear /></packageSources></configuration>')
    $version = & dotnet --version
    if ($LASTEXITCODE -or $version -notmatch '^11\.0\.') { throw 'Install the .NET 11 SDK.' }
    Test-BindingTable
    & "$Root/Pack-Sdk.ps1" -Output "$work/SDK.zip"
    & "$Root/Pack-Sdk.ps1" -Output "$work/Again.zip"
    if ((Get-FileHash -LiteralPath "$work/SDK.zip").Hash -cne (Get-FileHash -LiteralPath "$work/Again.zip").Hash) {
        throw 'Two SDK builds of the same checkout produced different archives.'
    }
    Test-SdkArchive "$work/SDK.zip" "$work/sdk"
    if (!$ArchiveOnly) { Invoke-SdkTests "$work/sdk" }
} finally {
    Pop-Location
    foreach ($key in $previous.Keys) { [Environment]::SetEnvironmentVariable($key,$previous[$key]) }
    $actual = Get-Item -LiteralPath $work -Force
    if ($actual.FullName -cne $work -or $actual.Parent.FullName -cne $parent -or $actual.Name -cne $leaf -or
        $actual.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing to clean redirected test folder: $work" }
    Remove-Item -LiteralPath $work -Recurse -Force
}
if ($ArchiveOnly) { Write-Host 'PASS reproducible Win64 SDK archive and source inventory.' }
else { Write-Host 'PASS Windows managed SDK compatibility suite.' }
