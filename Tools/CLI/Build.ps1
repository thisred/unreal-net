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

function Assert-UnrealNetSlots([string] $Kind, $Saved, $Expected) {
    if ($Saved -isnot [array] -or $Expected -isnot [array] -or $Saved.Count -ne $Expected.Count) {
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
            if ($key -ceq 'fields') {
                Assert-UnrealNetSlots "$Kind slot $i member" $actual.$key $member.Value
            } elseif ($key -ceq 'entries') {
                Assert-UnrealNetSlots "$Kind slot $i entry" $actual.$key $member.Value
            } elseif ($key -ceq 'parameters') {
                Assert-UnrealNetSlots "$Kind slot $i parameter" $actual.$key $member.Value
            } elseif (![object]::Equals($actual.$key, $member.Value)) {
                throw "$Kind slot $i differs in $key."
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

    $types = Get-Content -LiteralPath "$work/EditorTypes.json" -Raw | ConvertFrom-Json
    foreach ($asset in $assets) {
        $base = $asset.BaseName
        try {
            if (![IO.File]::Exists("$folder/$base.uasset") -or ![IO.File]::Exists("$folder/$base.json")) {
                throw 'The .uasset and .json files must be saved together.'
            }
            $saved = Get-Content -LiteralPath "$folder/$base.json" -Raw | ConvertFrom-Json
            $nativeName = 'A' + $base.Substring(3)
            $matchesByName = @($types.actors | Where-Object nativeName -CEQ $nativeName)
            if ($matchesByName.Count -ne 1 -or $saved.actors -isnot [array] -or $saved.actors.Count -ne 1) {
                throw "Expected one matching C# Actor $nativeName."
            }
            $expected = $matchesByName[0]
            $actor = $saved.actors[0]
            if (![object]::Equals($actor.nativeName, $expected.nativeName) -or
                ![object]::Equals($actor.managedName, $expected.managedName) -or
                $actor.schema -isnot [string] -or $actor.schema -notmatch '\A[0-9a-f]{16}\z' -or $actor.schema -ne $expected.schema) {
                throw 'The saved Actor type or schema has changed.'
            }
            Assert-UnrealNetSlots Property $actor.fields $expected.fields
            if ($actor.PSObject.Properties['structs'] -or $expected.PSObject.Properties['structs']) {
                if (!$actor.PSObject.Properties['structs'] -or !$expected.PSObject.Properties['structs']) {
                    throw 'Struct declarations have changed.'
                }
                Assert-UnrealNetSlots Struct $actor.structs $expected.structs
                foreach ($struct in $expected.structs) {
                    if (![IO.File]::Exists("$folder/Structs/UE_$($struct.name).uasset")) {
                        throw "Missing generated Blueprint struct $($struct.name)."
                    }
                }
            }
            if ($actor.PSObject.Properties['enums'] -or $expected.PSObject.Properties['enums']) {
                if (!$actor.PSObject.Properties['enums'] -or !$expected.PSObject.Properties['enums']) {
                    throw 'Enum declarations have changed.'
                }
                Assert-UnrealNetSlots Enum $actor.enums $expected.enums
                foreach ($enum in $expected.enums) {
                    if (![IO.File]::Exists("$folder/Enums/UE_$($enum.name).uasset")) {
                        throw "Missing generated Blueprint enum $($enum.name)."
                    }
                }
            }
            $savedFunctions = @()
            $expectedFunctions = @()
            if ($actor.PSObject.Properties['functions']) { $savedFunctions = $actor.functions }
            if ($expected.PSObject.Properties['functions']) { $expectedFunctions = $expected.functions }
            Assert-UnrealNetSlots Function $savedFunctions $expectedFunctions
        } catch {
            throw "Cannot cook $base. $($_.Exception.Message) Compile C# in the editor, save the generated Blueprint again, then rebuild."
        }
    }
}

function Build-UnrealNetGame {
    Assert-UnrealNetBlueprints
    $uat = "$Engine/Engine/Build/BatchFiles/RunUAT.bat"
    $options = @('BuildCookRun', "-project=$($uproject.FullName)", '-nop4','-unattended','-utf8output','-WaitForUATMutex','-UbtArgs=-WaitMutex',
        '-platform=Win64','-clientconfig=Shipping','-build','-cook','-SkipCookingEditorContent',
        '-stage','-pak','-iostore','-package','-archive',"-archivedirectory=$root/out/Package",'-nodebuginfo')
    $lobby = if ($features.Count) { Get-UnrealNetLobbyMap }
    # UAT merges archives. An old monolithic pak can hide missing assets, or cause UE
    # to auto-mount a previous feature before the new catalog is even consulted.
    $windows = [IO.Path]::GetFullPath("$root/out/Package/Windows")
    if ([IO.Directory]::Exists($windows) -and ($features.Count -or [IO.File]::Exists("$managed/Orbit.Features.json"))) {
        $previous = [IO.Path]::GetFullPath("$root/out/Previous-$([guid]::NewGuid().ToString('N'))")
        if ((Get-Item -LiteralPath $windows).Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing to rotate a linked archive: $windows"
        }
        [IO.Directory]::Move($windows, $previous)
        Write-Host "Preserved previous Windows archive at $previous"
    }
    if ([IO.File]::Exists($stateFile)) { [IO.File]::Delete($stateFile) }
    Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features $features -LobbyMap $lobby -Cook { & $uat @options }
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $player)) { throw 'UE Win64 Shipping build failed.' }
    Install-UnrealNetHost
    Write-Host "Ready: $player"
}

function Install-UnrealNetHost {
    & dotnet publish "$sdkRoot/Managed/Host/Orbit.Host.csproj" -c Release -p:OrbitStandalone=true "-p:OrbitEditor=$editorMode" `
        "-p:OrbitHostReferences=$work/References" --artifacts-path $artifacts -o $managed
    if ($LASTEXITCODE) { throw 'Publishing standalone host failed.' }
    foreach ($assembly in 'Orbit.Bindings','Orbit.Contracts') {
        if ((Get-FileHash -LiteralPath "$work/References/$assembly.dll").Hash -ne
            (Get-FileHash -LiteralPath "$managed/$assembly.dll").Hash) { throw "Inconsistent $assembly." }
    }
    Copy-Item -LiteralPath "${gameBuild}1/bin/$name/release/Orbit.Game.dll" -Destination $managed -Force
    Install-UnrealNetRuntime
    Publish-UnrealNetFeatures
    [ordered]@{
        Player = (Get-FileHash -LiteralPath $player).Hash
        Header = (Get-FileHash -LiteralPath "$root/$header").Hash
        Api = (Get-FileHash -LiteralPath $api).Hash
        AutomaticComponents = $automaticComponents
        Bindings = (Get-FileHash -LiteralPath "$managed/Orbit.Bindings.dll").Hash
        Contracts = (Get-FileHash -LiteralPath "$managed/Orbit.Contracts.dll").Hash
        Game = (Get-FileHash -LiteralPath "$managed/Orbit.Game.dll").Hash
    } | ConvertTo-Json | Set-Content -LiteralPath $stateFile -Encoding utf8NoBOM
}
