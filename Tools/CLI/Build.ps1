function Install-UnrealNetRuntime {
    $install = Split-Path -Parent (Get-Command dotnet.exe).Source
    $version = Get-ChildItem -LiteralPath "$install/shared/Microsoft.NETCore.App" -Directory |
        Where-Object { $_.Name -match '^11\.0\.\d+$' -and (Test-Path -LiteralPath "$install/host/fxr/$($_.Name)/hostfxr.dll") } |
        Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1 -ExpandProperty Name
    if (!$version) { throw 'Install the .NET 11 x64 SDK and runtime.' }
    $stream = [IO.File]::OpenRead("$install/shared/Microsoft.NETCore.App/$version/coreclr.dll")
    try {
        $reader = [System.Reflection.PortableExecutable.PEReader]::new($stream)
        try {
            if ($reader.PEHeaders.CoffHeader.Machine -ne 'Amd64') { throw 'Use the Win64 SDK.' }
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
    foreach ($folder in "shared/Microsoft.NETCore.App/$version", "host/fxr/$version") {
        $target = [IO.Directory]::CreateDirectory("$bin/DotNet/$folder")
        Get-ChildItem -LiteralPath "$install/$folder" -Force | Copy-Item -Destination $target.FullName -Recurse -Force
    }
    Copy-Item -LiteralPath "$install/LICENSE.txt","$install/ThirdPartyNotices.txt" -Destination "$bin/DotNet" -Force
}

function Assert-UnrealNetSlots([string] $Kind, $Saved, $Expected, [switch] $Prefix) {
    if ($Saved -isnot [array] -or $Expected -isnot [array] -or $Saved.Count -lt $Expected.Count -or
        (!$Prefix -and $Saved.Count -ne $Expected.Count)) {
        throw "$Kind slot count or format has changed."
    }
    # Compare the exporter's keys, preserving property, function and parameter order.
    for ($i = 0; $i -lt $Expected.Count; $i++) {
        $actual = $Saved[$i]
        $expectedSlot = $Expected[$i]
        if ($actual -isnot [pscustomobject] -or $expectedSlot -isnot [pscustomobject] -or
            @($actual.PSObject.Properties).Count -ne @($expectedSlot.PSObject.Properties).Count) {
            throw "$Kind slot $i has a different format."
        }
        foreach ($member in $expectedSlot.PSObject.Properties) {
            $key = $member.Name
            # JSON keys are case-sensitive even though PowerShell member access is not.
            $property = $actual.PSObject.Properties[$key]
            if (!$property -or $property.Name -cne $key) {
                throw "$Kind slot $i differs in $key."
            }
            if ($key -ceq 'fields') {
                Assert-UnrealNetSlots "$Kind slot $i member" $actual.$key $member.Value
            } elseif ($key -ceq 'entries') {
                Assert-UnrealNetSlots "$Kind slot $i entry" $actual.$key $member.Value
            } elseif ($key -ceq 'parameters') {
                Assert-UnrealNetSlots "$Kind slot $i parameter" $actual.$key $member.Value
            } elseif ($key -ceq 'cameraDefaults') {
                Assert-UnrealNetSlots "$Kind slot $i cameraDefaults" (,$property.Value) (,$member.Value)
            } elseif ($key -ceq 'tags') {
                $tags = $property.Value
                if ($tags -isnot [array] -or $member.Value -isnot [array] -or $tags.Count -ne $member.Value.Count) {
                    throw "$Kind slot $i differs in tags."
                }
                for ($j = 0; $j -lt $tags.Count; $j++) {
                    if (![object]::Equals($tags[$j], $member.Value[$j])) { throw "$Kind slot $i differs in tags[$j]." }
                }
            } elseif (![object]::Equals($actual.$key, $member.Value)) {
                throw "$Kind slot $i differs in $key."
            }
        }
    }
}

function Assert-UnrealNetSerializedNames([string] $Owner, $Entries, [switch] $Structs) {
    # UE compares identifiers as FNames. A current spelling cannot take over an alias,
    # even if the saved JSON and the freshly exported one contain the same bad pair.
    if ($Entries -isnot [array]) { throw "Invalid declarations on $Owner." }
    $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $alias = if ($Structs) { 'displayName' } else { 'formerName' }
    foreach ($entry in $Entries) {
        foreach ($key in 'name', $alias) {
            $property = $entry.PSObject.Properties[$key]
            if (!$property -and $key -ceq $alias) { continue }
            if (!$property -or $property.Name -cne $key -or $property.Value -isnot [string] -or
                $property.Value -cnotmatch '\A[A-Za-z][A-Za-z0-9_]*\z' -or
                ($Structs -and $property.Value -cnotmatch '\AF[A-Za-z0-9_]+\z') -or
                !$names.Add($property.Value)) {
                throw "Invalid or conflicting $key on $Owner."
            }
        }
        if ($Structs) { Assert-UnrealNetSerializedNames $entry.name $entry.fields }
    }
}

function Get-UnrealNetBlueprintLayouts($Manifest) {
    # Actors predate the optional components and objects sections and have no kind field.
    foreach ($section in 'actors','components','objects') {
        if ($section -ne 'actors' -and !$Manifest.PSObject.Properties[$section]) { continue }
        if ($Manifest.$section -isnot [array]) { throw "Invalid $section declarations." }
        $prefix = if ($section -eq 'actors') { 'A' } else { 'U' }
        foreach ($layout in $Manifest.$section) {
            if ($layout.nativeName -isnot [string] -or $layout.nativeName.Length -lt 2 -or
                !$layout.nativeName.StartsWith($prefix, [StringComparison]::Ordinal)) {
                throw "Invalid native name in $section."
            }
            Assert-UnrealNetSerializedNames $layout.nativeName $layout.fields
            if ($layout.PSObject.Properties['structs']) {
                Assert-UnrealNetSerializedNames $layout.nativeName $layout.structs -Structs
            }
            if ($section -eq 'actors') {
                if ($layout.PSObject.Properties['kind']) { throw 'An Actor cannot declare a component or object kind.' }
                $kind = 'Actor'
            } else {
                if (!$layout.PSObject.Properties['kind'] -or $layout.kind -isnot [string] -or
                    ($section -eq 'components' -and $layout.kind -cnotin 'ActorComponent','SceneComponent') -or
                    ($section -eq 'objects' -and $layout.kind -cne 'Object')) {
                    throw "Invalid class kind in $section."
                }
                $kind = $layout.kind
            }
            $parent = $null
            if ($layout.PSObject.Properties['parent']) {
                if ($layout.parent -isnot [string] -or [string]::IsNullOrWhiteSpace($layout.parent)) {
                    throw "Invalid managed parent for $($layout.nativeName)."
                }
                $parent = $layout.parent
            }
            $abstract = $null -ne $layout.PSObject.Properties['abstract']
            if ($abstract -and ($layout.abstract -isnot [bool] -or !$layout.abstract)) {
                throw "Invalid abstract flag for $($layout.nativeName)."
            }
            $actorBase = $null
            if ($layout.PSObject.Properties['actorBase']) {
                if ($kind -cne 'Actor' -or $layout.actorBase -isnot [string] -or
                    $layout.actorBase -cnotin 'Pawn','Character','PlayerController') {
                    throw "Invalid player base for $($layout.nativeName)."
                }
                $actorBase = $layout.actorBase
            }
            $defaultPlayer = $null -ne $layout.PSObject.Properties['defaultPlayer']
            if ($defaultPlayer -and (!$actorBase -or $abstract -or
                $layout.defaultPlayer -isnot [bool] -or !$layout.defaultPlayer)) {
                throw "Invalid default player flag for $($layout.nativeName)."
            }
            $links = @{ references = @(); nativeReferences = @() }
            $targets = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            foreach ($key in 'references','nativeReferences') {
                $property = $layout.PSObject.Properties[$key]
                if (!$property) { continue }
                $references = $property.Value
                if ($property.Name -cne $key -or $references -isnot [array] -or !$references.Count) {
                    throw "Invalid $key on $($layout.nativeName)."
                }
                $previous = $null
                foreach ($target in $references) {
                    if ($target -isnot [string] -or [string]::IsNullOrWhiteSpace($target) -or
                        [string]::CompareOrdinal($previous, $target) -ge 0 -or !$targets.Add($target)) {
                        throw "Invalid or duplicate class reference on $($layout.nativeName)."
                    }
                    $previous = $target
                }
                $links[$key] = $references
            }
            [pscustomobject]@{
                Name = $layout.nativeName.Substring(1)
                Kind = $kind
                Parent = $parent
                Abstract = $abstract
                ActorBase = $actorBase
                DefaultPlayer = $defaultPlayer
                References = $links.references
                NativeReferences = $links.nativeReferences
                Layout = $layout
            }
        }
    }
}

function Assert-UnrealNetBlueprints {
    $folder = "$root/Content/UnrealNet/Generated"
    if (!(Test-Path -LiteralPath $folder -PathType Container)) { return }
    $assets = @(Get-ChildItem -LiteralPath $folder -Filter 'CS_*' -File -Force |
        Where-Object { $_.Extension -in '.uasset','.json' } | Sort-Object -Property BaseName -Unique)
    if (!$assets.Count) { return }

    $types = @(Get-UnrealNetBlueprintLayouts (Get-Content -LiteralPath "$work/EditorTypes.json" -Raw | ConvertFrom-Json))
    $byManagedName = [Collections.Generic.Dictionary[string,object]]::new([StringComparer]::Ordinal)
    foreach ($type in $types) {
        $route = $type.Layout.managedName
        if ($route -isnot [string] -or [string]::IsNullOrWhiteSpace($route) -or !$byManagedName.TryAdd($route, $type)) {
            throw "Invalid or duplicate managed class '$route' in EditorTypes.json."
        }
    }
    $factories = [Collections.Generic.Dictionary[string,object]]::new([StringComparer]::Ordinal)
    foreach ($asset in $assets) {
        $base = $asset.BaseName
        try {
            if (![IO.File]::Exists("$folder/$base.uasset") -or ![IO.File]::Exists("$folder/$base.json")) {
                throw 'The .uasset and .json files must be saved together.'
            }
            $saved = @(Get-UnrealNetBlueprintLayouts (Get-Content -LiteralPath "$folder/$base.json" -Raw | ConvertFrom-Json))
            # UE drops the A/U prefix and ignores case. A saved parent must identify exactly one class.
            $suffix = $base.Substring(3)
            $matching = @($types | Where-Object Name -EQ $suffix)
            if ($saved.Count -ne 1 -or $matching.Count -ne 1) {
                throw "Expected one matching C# class for $base."
            }
            if ($saved[0].Kind -cne $matching[0].Kind) {
                throw 'The saved class kind has changed.'
            }
            if ($saved[0].ActorBase -cne $matching[0].ActorBase -or
                $saved[0].DefaultPlayer -ne $matching[0].DefaultPlayer) {
                throw 'The saved player base or default player selection has changed.'
            }
            if ($saved[0].Abstract -ne $matching[0].Abstract -or ![object]::Equals($saved[0].Parent, $matching[0].Parent)) {
                throw 'The saved parent or abstract flag has changed.'
            }
            # Native targets are provided by UHT and have no CS_ Blueprint pair.
            $native = $matching[0].NativeReferences
            if ($native.Count -ne $saved[0].NativeReferences.Count) { throw 'The saved native class references have changed.' }
            for ($index = 0; $index -lt $native.Count; $index++) {
                if (![object]::Equals($saved[0].NativeReferences[$index], $native[$index]) -or
                    $byManagedName.ContainsKey($native[$index])) { throw 'The saved native class references have changed.' }
            }
            # Check each direct edge once. Each target's own files are enumerated too,
            # so forward references, cycles and self-links need no recursive load.
            $references = $matching[0].References
            if ($references.Count -ne $saved[0].References.Count) { throw 'The saved class references have changed.' }
            for ($index = 0; $index -lt $references.Count; $index++) {
                $target = $references[$index]
                if (![object]::Equals($target, $saved[0].References[$index]) -or !$byManagedName.ContainsKey($target)) {
                    throw "Missing or changed managed reference $target."
                }
                $path = "$folder/CS_$($byManagedName[$target].Name)"
                if (![IO.File]::Exists("$path.uasset") -or ![IO.File]::Exists("$path.json")) {
                    throw "Missing generated Blueprint or saved layout for referenced class $target."
                }
            }
            # Every generated parent has its own saved layout. User BP_ children are optional.
            $visited = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            $parent = $matching[0].Parent
            while ($null -ne $parent) {
                if (!$visited.Add($parent)) { throw "Cycle in managed parents at $parent." }
                if (!$byManagedName.ContainsKey($parent) -or $byManagedName[$parent].Kind -cne $matching[0].Kind -or
                    $byManagedName[$parent].ActorBase -cne $matching[0].ActorBase) {
                    throw "Missing or incompatible managed parent $parent."
                }
                $ancestor = $byManagedName[$parent]
                # Only the declaring Blueprint creates the FProperty. A derived layout cannot
                # change its flags or metadata even if the two copies of the child JSON agree.
                Assert-UnrealNetSlots "Inherited property from $parent" $matching[0].Layout.fields $ancestor.Layout.fields -Prefix
                if ($ancestor.Layout.PSObject.Properties['actorClasses']) {
                    if (!$matching[0].Layout.PSObject.Properties['actorClasses']) { throw "Missing inherited class pickers from $parent." }
                    Assert-UnrealNetSlots "Inherited class picker from $parent" $matching[0].Layout.actorClasses $ancestor.Layout.actorClasses -Prefix
                }
                $path = "$folder/CS_$($ancestor.Name)"
                if (![IO.File]::Exists("$path.uasset") -or ![IO.File]::Exists("$path.json")) {
                    throw "Missing generated Blueprint or saved layout for parent $parent."
                }
                $parent = $ancestor.Parent
            }
            $expected = $matching[0].Layout
            $layout = $saved[0].Layout
            if (![object]::Equals($suffix, $matching[0].Name) -or ![object]::Equals($layout.nativeName, $expected.nativeName) -or
                ![object]::Equals($layout.managedName, $expected.managedName) -or
                $layout.schema -isnot [string] -or $layout.schema -notmatch '\A[0-9a-f]{16}\z' -or $layout.schema -ne $expected.schema) {
                throw 'The saved class type or schema has changed.'
            }
            Assert-UnrealNetSlots Property $layout.fields $expected.fields
            if ($layout.PSObject.Properties['actorClasses'] -or $expected.PSObject.Properties['actorClasses']) {
                if (!$layout.PSObject.Properties['actorClasses'] -or !$expected.PSObject.Properties['actorClasses']) {
                    throw 'Actor class selectors have changed.'
                }
                Assert-UnrealNetSlots ActorClassProperty $layout.actorClasses $expected.actorClasses
            }
            foreach ($key in 'actorDefaults','characterDefaults','editorPreview') {
                $savedProperty = $layout.PSObject.Properties[$key]
                $expectedProperty = $expected.PSObject.Properties[$key]
                if (!$savedProperty -and !$expectedProperty) { continue }
                if (!$savedProperty -or !$expectedProperty -or $savedProperty.Name -cne $key) { throw "$key has changed." }
                Assert-UnrealNetSlots $key (,$savedProperty.Value) (,$expectedProperty.Value)
            }
            if ($layout.PSObject.Properties['defaultComponents'] -or $expected.PSObject.Properties['defaultComponents']) {
                if (!$layout.PSObject.Properties['defaultComponents'] -or !$expected.PSObject.Properties['defaultComponents']) {
                    throw 'Default component declarations have changed.'
                }
                Assert-UnrealNetSlots DefaultComponent $layout.defaultComponents $expected.defaultComponents
            }
            if ($layout.PSObject.Properties['structs'] -or $expected.PSObject.Properties['structs']) {
                if (!$layout.PSObject.Properties['structs'] -or !$expected.PSObject.Properties['structs']) {
                    throw 'Struct declarations have changed.'
                }
                Assert-UnrealNetSlots Struct $layout.structs $expected.structs
                foreach ($struct in $expected.structs) {
                    # displayName changes in the editor. The original asset path remains stable.
                    if (![IO.File]::Exists("$folder/Structs/UE_$($struct.name).uasset")) {
                        throw "Missing generated Blueprint struct $($struct.name)."
                    }
                }
            }
            if ($layout.PSObject.Properties['enums'] -or $expected.PSObject.Properties['enums']) {
                if (!$layout.PSObject.Properties['enums'] -or !$expected.PSObject.Properties['enums']) {
                    throw 'Enum declarations have changed.'
                }
                Assert-UnrealNetSlots Enum $layout.enums $expected.enums
                foreach ($enum in $expected.enums) {
                    if (![IO.File]::Exists("$folder/Enums/UE_$($enum.name).uasset")) {
                        throw "Missing generated Blueprint enum $($enum.name)."
                    }
                }
            }
            $savedFunctions = @()
            $expectedFunctions = @()
            if ($layout.PSObject.Properties['functions']) { $savedFunctions = $layout.functions }
            if ($expected.PSObject.Properties['functions']) { $expectedFunctions = $expected.functions }
            Assert-UnrealNetSlots Function $savedFunctions $expectedFunctions
            $factories.Add($expected.managedName, $expected)
        } catch {
            throw "Cannot cook $base. $($_.Exception.Message) Compile C# in the editor, save the generated Blueprint again, then rebuild."
        }
    }
    # An unsaved consumer or descendant is still a native class. Its fields and
    # base would not be compatible with the saved class selected by the factory.
    foreach ($type in $types) {
        if ($factories.ContainsKey($type.Layout.managedName)) { continue }
        foreach ($target in @($type.Parent) + $type.References) {
            if ($target -and $factories.ContainsKey($target)) {
                throw "Cannot cook $($type.Layout.managedName) as native while $target uses a generated Blueprint. Compile C# in the editor to save the connected classes, then rebuild."
            }
        }
    }
    $factories.Values
}

function Write-UnrealNetCookedFactories([string] $Path, [object[]] $Factories) {
    # Keep this out of OrbitScriptTypes.h. A DLL-only patch re-exports and
    # compares that header independently of the assets packaged into the player.
    $rows = foreach ($entry in $Factories | Sort-Object nativeName -CaseSensitive) {
        if ($entry.nativeName -cnotmatch '\A[AU][\p{L}\p{Nd}\p{Mn}\p{Mc}\p{Pc}]+\z' -or
            $entry.schema -notmatch '\A[0-9a-f]{16}\z') {
            throw "Invalid cooked class name or schema for $($entry.managedName)."
        }
        "        { $($entry.nativeName)::StaticClass(), FCookedFactory{0x$($entry.schema)ull, {}} },"
    }
    $text = if ($Factories.Count) { ($rows -join "`n") + "`n" } else { '' }
    if (![IO.File]::Exists($Path) -or [IO.File]::ReadAllText($Path) -cne $text) {
        [IO.File]::WriteAllText($Path, $text)
    }
}

function Assert-UnrealNetServerEngine([string] $EngineRoot) {
    $base = "$EngineRoot/Engine"
    $hint = 'Use -Engine <UE_5.9_root> with a source build or a custom Installed Build containing Win64 Shipping Dedicated Server support.'
    if (![IO.File]::Exists("$base/Build/Build.version")) { throw "No UE 5.9 installation at $EngineRoot. $hint" }
    $version = Get-Content -LiteralPath "$base/Build/Build.version" -Raw | ConvertFrom-Json
    if ($version.MajorVersion -ne 5 -or $version.MinorVersion -ne 9) {
        throw "Dedicated server packaging requires UE 5.9. $hint"
    }
    if ([IO.File]::Exists("$base/Build/InstalledBuild.txt")) {
        # Match UBT's InstalledPlatformInfo, including its download receipt. An editor
        # can simulate -server even when the distribution has no compiled server target.
        $available = $false
        $ini = "$base/Config/BaseEngine.ini"
        if ([IO.File]::Exists($ini)) {
            foreach ($line in [IO.File]::ReadLines($ini)) {
                if ($line -notmatch '^\s*\+?InstalledPlatformConfigurations\s*=\s*\(') { continue }
                $fields = @{}
                foreach ($pair in [regex]::Matches($line, '(\w+)\s*=\s*"?([^",()]+)"?')) {
                    $fields[$pair.Groups[1].Value] = $pair.Groups[2].Value.Trim()
                }
                if ($fields['PlatformType'] -ne 'Server' -or $fields['PlatformName'] -ne 'Win64' -or
                    $fields['Configuration'] -ne 'Shipping' -or $fields['Architecture'] -notin $null,'x64' -or
                    $fields['ProjectType'] -notin $null,'Code','Any') { continue }
                $receipt = $fields['RequiredFile']
                if (!$receipt -or [IO.File]::Exists((Join-Path $EngineRoot $receipt))) {
                    $available = $true
                    break
                }
            }
        }
        if (!$available) {
            throw "This UE 5.9 installation lacks the Win64 Shipping Dedicated Server target. $hint For local testing use UnrealEditor.exe <project.uproject> <map> -server -log."
        }
    }
    foreach ($file in 'Build/BatchFiles/RunUAT.bat','Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll') {
        if (![IO.File]::Exists("$base/$file")) {
            throw "Missing $base/$file. Build UE 5.9 and its tools first. $hint"
        }
    }
}

function New-UnrealNetServerTarget {
    $target = "$root/Source/${name}Server.Target.cs"
    if ([IO.File]::Exists($target)) { return }
    $descriptor = Get-Content -LiteralPath $uproject.FullName -Raw | ConvertFrom-Json
    $modules = @($descriptor.Modules | Where-Object Type -eq 'Runtime' | ForEach-Object Name)
    $module = if ($name -in $modules) { $name } elseif ($modules.Count -eq 1) { $modules[0] }
    if ($module -cnotmatch '^[A-Za-z][A-Za-z0-9_]*$') {
        throw "Cannot determine the primary runtime module. Create $target with Type = TargetType.Server."
    }
    $code = @"
using UnrealBuildTool;

public class ${name}ServerTarget : TargetRules
{
    public ${name}ServerTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Server;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("$module");
    }
}
"@
    # This target becomes project source. Never replace a hand-authored target.
    $stream = [IO.File]::Open($target, 'CreateNew', 'Write', 'None')
    try {
        $bytes = [Text.Encoding]::UTF8.GetBytes($code + "`n")
        $stream.Write($bytes, 0, $bytes.Length)
    } finally { $stream.Dispose() }
    Write-Host "Created $target"
}

function Build-UnrealNetGame([switch] $Server) {
    $factories = @(Assert-UnrealNetBlueprints)
    Write-UnrealNetCookedFactories "$bridge/Source/OrbitBridge/Private/OrbitCookedFactories.inl" $factories
    $uat = "$Engine/Engine/Build/BatchFiles/RunUAT.bat"
    $options = @('BuildCookRun', "-project=$($uproject.FullName)", '-nop4','-unattended','-utf8output','-WaitForUATMutex','-UbtArgs=-WaitMutex',
        '-platform=Win64','-build','-cook','-SkipCookingEditorContent',
        '-stage','-pak','-iostore','-package','-archive',"-archivedirectory=$root/out/Package",'-nodebuginfo')
    if ($Server) {
        $platform = 'WindowsServer'
        $options += @("-target=${name}Server",'-server','-noclient','-serverplatform=Win64','-serverconfig=Shipping')
    } else {
        $platform = 'Windows'
        $options += '-clientconfig=Shipping'
    }
    $lobby = if ($features.Count) { Get-UnrealNetLobbyMap }
    # UAT merges archives. An old monolithic pak can hide missing assets, or cause UE
    # to auto-mount a previous feature before the new catalog is even consulted.
    $windows = [IO.Path]::GetFullPath("$root/out/Package/$platform")
    if ([IO.Directory]::Exists($windows) -and ($features.Count -or [IO.File]::Exists("$managed/Orbit.Features.json") -or
        [IO.File]::Exists("$managed/Orbit.Update.json"))) {
        $previous = [IO.Path]::GetFullPath("$root/out/Previous-$([guid]::NewGuid().ToString('N'))")
        if ((Get-Item -LiteralPath $windows).Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing to rotate a linked archive: $windows"
        }
        [IO.Directory]::Move($windows, $previous)
        Write-Host "Preserved previous $platform archive at $previous"
    }
    if ([IO.File]::Exists($stateFile)) { [IO.File]::Delete($stateFile) }
    # Let UBT stage the same non-editor files as a normal Package Project build.
    # The CLI already owns Command.lock and generated the matching game DLL.
    $kind = if ($Server) { 'Server' } else { 'Game' }
    $stage = "$work/Runtime/$kind"
    Publish-UnrealNetRuntimeFiles -OutputDir $stage -Server:$Server
    $previousStage = $env:UNREALNET_PREPARED_RUNTIME
    try {
        $env:UNREALNET_PREPARED_RUNTIME = [IO.Path]::GetFullPath($stage)
        Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features $features -LobbyMap $lobby `
            -CookGeneratedClasses:($factories.Count -gt 0) -Cook { & $uat @options }
    } finally {
        $env:UNREALNET_PREPARED_RUNTIME = $previousStage
    }
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $player -PathType Leaf)) { throw "UE $platform Shipping build failed. Expected $player" }
    foreach ($file in 'Orbit.Host.dll','Orbit.Host.deps.json','Orbit.Host.runtimeconfig.json','Orbit.Bindings.dll','Orbit.Contracts.dll','Orbit.Game.dll') {
        if (![IO.File]::Exists("$managed/$file") -or
            (Get-FileHash -LiteralPath "$managed/$file").Hash -cne (Get-FileHash -LiteralPath "$stage/Managed/$file").Hash) {
            throw "UE did not stage the current $kind runtime ($file). Rebuild the Win64 target."
        }
    }
    Install-UnrealNetHost -Server:$Server
    Write-Host "Ready: $player"
}

function Publish-UnrealNetRuntimeFiles([string] $OutputDir, [switch] $Server) {
    $bin = $OutputDir
    $managed = "$bin/Managed"
    & dotnet publish "$sdkRoot/Managed/Host/Orbit.Host.csproj" -c Release -p:OrbitStandalone=true "-p:OrbitEditor=$editorMode" "-p:OrbitServer=$Server" `
        "-p:OrbitHostReferences=$work/References" --artifacts-path $artifacts -o $managed
    if ($LASTEXITCODE) { throw 'Publishing standalone host failed.' }
    foreach ($assembly in 'Orbit.Bindings','Orbit.Contracts') {
        if ((Get-FileHash -LiteralPath "$work/References/$assembly.dll").Hash -ne
            (Get-FileHash -LiteralPath "$managed/$assembly.dll").Hash) { throw "Inconsistent $assembly." }
    }
    Copy-Item -LiteralPath "${gameBuild}1/bin/$name/release/Orbit.Game.dll" -Destination $managed -Force
    Install-UnrealNetRuntime
}

function Install-UnrealNetHost([switch] $Server) {
    if ($editorMode) { Publish-UnrealNetRuntimeFiles -OutputDir $bin }
    Publish-UnrealNetFeatures -Server:$Server
    $manifest = [ordered]@{
        BlueprintContractVersion = 1
        Player = (Get-FileHash -LiteralPath $player).Hash
        Header = (Get-FileHash -LiteralPath "$root/$header").Hash
        Api = (Get-FileHash -LiteralPath $api).Hash
        AutomaticComponents = $automaticComponents
        Bindings = (Get-FileHash -LiteralPath "$managed/Orbit.Bindings.dll").Hash
        Contracts = (Get-FileHash -LiteralPath "$managed/Orbit.Contracts.dll").Hash
        Game = (Get-FileHash -LiteralPath "$managed/Orbit.Game.dll").Hash
    }
    foreach ($item in (Get-UnrealNetHostFiles $managed).GetEnumerator()) {
        $manifest[$item.Key] = (Get-FileHash -LiteralPath $item.Value).Hash
    }
    if ($editorMode) { $manifest.EditorIndexVersion = 1 }
    $manifest | ConvertTo-Json | Set-Content -LiteralPath $stateFile -Encoding utf8NoBOM
}
