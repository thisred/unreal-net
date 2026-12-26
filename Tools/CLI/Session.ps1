$patchDir = "$managed/Patch"
$sessionFile = "$patchDir/session.txt"

# Candidate builds pass a single machine-readable reason to the editor. Normal CLI
# callers still receive the original exception, including the suggested next step.
function Stop-UnrealNetBuild([string] $Message, [string] $Reason = 'Prepare', [string] $Detail = $Message) {
    if ($Candidate) { Write-Host "[UnrealNet:$Reason] $Detail" }
    $errorRecord = [InvalidOperationException]::new($Message)
    $errorRecord.Data['UnrealNetReason'] = $Reason
    throw $errorRecord
}

function Get-UnrealNetSession {
    if (![IO.File]::Exists($sessionFile)) { return }
    $number = 0
    if (![int]::TryParse([IO.File]::ReadAllText($sessionFile), [ref]$number)) { return }
    $process = Get-Process -Id $number -ErrorAction SilentlyContinue
    if ($process -and $process.Path -eq [IO.Path]::GetFullPath($player)) { return $process }
}

function Get-UnrealNetHostFiles([string] $Folder) {
    # Match the highest local hostfxr patch selected by OrbitHost.cpp. Look next
    # to the managed folder, not at the developer's machine-wide .NET install.
    $dotnet = [IO.Path]::GetFullPath("$Folder/../DotNet")
    $fxr = "$dotnet/host/fxr"
    $version = if ([IO.Directory]::Exists($fxr)) {
        Get-ChildItem -LiteralPath $fxr -Directory |
            Where-Object { $_.Name -match '^11\.0\.\d+$' -and [IO.File]::Exists("$($_.FullName)/hostfxr.dll") } |
            Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1 -ExpandProperty Name
    }
    if (!$version) { Stop-UnrealNetBuild 'Missing local .NET 11 hostfxr.dll. Run prepare for the editor or rebuild the game.' }
    $shared = "$dotnet/shared/Microsoft.NETCore.App/$version"
    return @{
        Host = "$Folder/Orbit.Host.dll"
        HostConfig = "$Folder/Orbit.Host.runtimeconfig.json"
        HostDependencies = "$Folder/Orbit.Host.deps.json"
        HostFxr = "$fxr/$version/hostfxr.dll"
        HostPolicy = "$shared/hostpolicy.dll"
        CoreClr = "$shared/coreclr.dll"
        CoreLib = "$shared/System.Private.CoreLib.dll"
        Jit = "$shared/clrjit.dll"
        RuntimeDependencies = "$shared/Microsoft.NETCore.App.deps.json"
    }
}

function Assert-UnrealNetPackage {
    $repair = if ($editorMode) { 'Close the editor and run prepare.' } else { 'Rebuild the game.' }
    if (!(Test-Path -LiteralPath $stateFile)) { Stop-UnrealNetBuild "Missing build manifest. $repair" }
    $manifest = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json
    # Old exporters interpret --index as an assembly path. Diagnose the stale
    # prepare cache before building or installing any new managed output.
    if ($editorMode -and (!$manifest.PSObject.Properties['EditorIndexVersion'] -or
            $manifest.EditorIndexVersion -ne 1 -or ![IO.File]::Exists($exporter))) {
        Stop-UnrealNetBuild "Editor tools changed. $repair"
    }
    if (!$manifest.PSObject.Properties['BlueprintContractVersion'] -or $manifest.BlueprintContractVersion -ne 1) {
        Stop-UnrealNetBuild "Blueprint member compatibility information is missing or outdated. $repair"
    }
    # A project may contain a byte-for-byte copy of the SDK list. Its presence changes discovery.
    if ($manifest.PSObject.Properties['AutomaticComponents'] -and $manifest.AutomaticComponents -ne $automaticComponents) {
        Stop-UnrealNetBuild "Component discovery mode changed. $repair"
    }
    $checks = @{
        Player = $player
        Header = "$root/$header"
        Api = $api
        Bindings = "$managed/Orbit.Bindings.dll"
        Contracts = "$managed/Orbit.Contracts.dll"
    }
    $checks += Get-UnrealNetHostFiles $managed
    if (!$editorMode) { $checks.Game = "$managed/Orbit.Game.dll" }
    foreach ($key in $checks.Keys) {
        if (!$manifest.PSObject.Properties[$key] -or ![IO.File]::Exists($checks[$key]) -or
            (Get-FileHash -LiteralPath $checks[$key]).Hash -ne $manifest.$key) {
            Stop-UnrealNetBuild "Package mismatch ($key). $repair"
        }
    }
    foreach ($key in 'Bindings','Contracts') {
        $reference = "$work/References/Orbit.$key.dll"
        if (![IO.File]::Exists($reference) -or (Get-FileHash -LiteralPath $reference).Hash -ne $manifest.$key) {
            Stop-UnrealNetBuild "Generated $key changed. $repair"
        }
    }
}

function Start-UnrealNetGame([switch] $VerifyUnload) {
    Assert-UnrealNetPackage
    if (Get-UnrealNetSession) { throw 'Game already running. Use hotfix or stop.' }
    $start = [Diagnostics.ProcessStartInfo]::new($player, '-windowed -ResX=800 -ResY=450 -nosound -unattended -NoSplash')
    $start.WorkingDirectory = $bin
    $start.UseShellExecute = $false
    $start.WindowStyle = 'Hidden'
    $start.Environment['UNREALNET_HOTFIX'] = '1'
    $start.Environment['UNREALNET_VERIFY_UNLOAD'] = [int]$VerifyUnload.IsPresent
    $process = [Diagnostics.Process]::Start($start)
    try {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while ($timer.Elapsed.TotalSeconds -lt 60) {
            if ($process.HasExited) { throw "Game exited with code $($process.ExitCode) before StartWorld." }
            $active = Get-UnrealNetSession
            if ($active -and $active.Id -eq $process.Id) {
                Write-Host "Started $name (PID $($process.Id))."
                return $process
            }
            Start-Sleep -Milliseconds 100
        }
        throw "No development session. Check StartWorld and write access to $managed."
    } catch {
        Stop-UnrealNetGame $process
        throw
    }
}

function Stop-UnrealNetGame([Diagnostics.Process] $Process) {
    if (!$Process -or $Process.HasExited) { return }
    if ($Process.Path -ne [IO.Path]::GetFullPath($player)) { throw 'Unexpected game executable.' }
    if (!$Process.CloseMainWindow()) {
        # CloseMainWindow ignores hidden windows. Let UE run EndPlay before exiting.
        if (!('UnrealNet.Windows' -as [type])) {
            Add-Type -Namespace UnrealNet -Name Windows -MemberDefinition @'
                [DllImport("user32.dll", CharSet = CharSet.Unicode)]
                public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr previous, string className, IntPtr title);
                [DllImport("user32.dll")]
                public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
                [DllImport("user32.dll")]
                public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
'@
        }
        $window = [IntPtr]::Zero
        $owner = [uint32]0
        while (($window = [UnrealNet.Windows]::FindWindowEx(0,$window,'UnrealWindow',0)) -ne 0) {
            [void][UnrealNet.Windows]::GetWindowThreadProcessId($window, [ref]$owner)
            if ($owner -eq $Process.Id -and !$Process.HasExited) {
                [void][UnrealNet.Windows]::PostMessage($window, 0x0010, 0, 0)
                break
            }
        }
    }
    if (!$Process.WaitForExit(10000)) {
        Write-Warning "UE did not close in 10 seconds. Terminating the test process $($Process.Id)."
        $Process.Kill()
        if (!$Process.WaitForExit(5000)) { throw 'The game did not exit.' }
    }
    if ([IO.File]::Exists($sessionFile) -and [IO.File]::ReadAllText($sessionFile) -eq [string]$Process.Id) {
        [IO.File]::Delete($sessionFile)
    }
    Write-Host "Stopped $name (PID $($Process.Id))."
}

# Only used to explain a *failed* comparison. Never infer compatibility from a name,
# an individual member or the formatting of a generated header.
function Get-UnrealNetChangedDeclaration($Before, $After, [switch] $Native) {
    if ($Native -and ($Before.PSObject.Properties['blueprintContract']?.Value -cne
            $After.PSObject.Properties['blueprintContract']?.Value)) { return 'Blueprint contracts' }
    function Read-EditorDeclarations($Manifest) {
        $items = [ordered]@{}
        foreach ($section in 'actors','components','objects') {
            if (!$Manifest.PSObject.Properties[$section]) { continue }
            foreach ($type in $Manifest.$section) {
                $items[$type.nativeName] = $type.schema
                if ($Native) { continue }
                if ($type.PSObject.Properties['actorDefaults']) {
                    $items["$($type.nativeName).ActorDefaults"] = ConvertTo-Json $type.actorDefaults -Compress
                }
                if ($type.PSObject.Properties['characterDefaults']) {
                    $items["$($type.nativeName).CharacterDefaults"] = ConvertTo-Json $type.characterDefaults -Compress
                }
                if ($type.PSObject.Properties['editorPreview']) {
                    $items["$($type.nativeName).EditorPreview"] = ConvertTo-Json $type.editorPreview -Compress
                }
                foreach ($kind in 'fields','functions','defaultComponents','actorClasses') {
                    if (!$type.PSObject.Properties[$kind]) { continue }
                    foreach ($slot in $type.$kind) {
                        $items["$($type.nativeName).$($slot.name)"] = ConvertTo-Json $slot -Compress -Depth 32
                    }
                }
                if ($type.PSObject.Properties['enums']) {
                    foreach ($enum in $type.enums) {
                        foreach ($entry in $enum.entries) {
                            $items["$($enum.name).$($entry.name)"] = ConvertTo-Json $entry -Compress
                        }
                    }
                }
                if (!$type.PSObject.Properties['structs']) { continue }
                # Nested structs are listed once per owner. Fields sort by name, so
                # identify the edit without reporting neighbors whose slots shifted.
                foreach ($struct in $type.structs) {
                    if ($struct.PSObject.Properties['displayName']) {
                        $items["$($struct.name).<type>"] = $struct.displayName
                    }
                    foreach ($field in $struct.fields) {
                        $items["$($struct.name).$($field.name)"] = ConvertTo-Json $field -Compress
                    }
                }
            }
        }
        return $items
    }
    function Read-NativeDeclarations([string] $File) {
        $result = [ordered]@{}
        $classes = '(?ms)^UCLASS\([^\r\n]*\)\r?\nclass ORBITBRIDGE_API (\w+)\b.*?^\};'
        $members = '(?m)^ +U(?:PROPERTY|FUNCTION)\([^\r\n]*\)\r?\n +[^\r\n=(;]+? (\w+) *(?:[=(;])[^\r\n]*'
        foreach ($block in [regex]::Matches([IO.File]::ReadAllText($File), $classes)) {
            $class = $block.Groups[1].Value
            # Include a class on BOTH sides if a field edit moved it to native registration.
            if ($previous.Contains($class) -and $proposedTypes.Contains($class)) { continue }
            foreach ($member in [regex]::Matches($block.Value, $members)) {
                $result["$class.$($member.Groups[1].Value)"] = $member.Value
            }
            $result[$class] = $block.Value
        }
        return $result
    }
    $previous = Read-EditorDeclarations $Before
    $proposedTypes = Read-EditorDeclarations $After
    $old = $previous
    $new = $proposedTypes
    if ($Native) {
        $old = Read-NativeDeclarations "$root/$header"
        $new = Read-NativeDeclarations "$work/Check/$header"
    }
    # Prefer changed members over their containing class, including deletions.
    $fallback = if ($Native) { 'OrbitScriptTypes.h' } else { 'EditorTypes.json' }
    foreach ($key in @($new.Keys) + @($old.Keys)) {
        if ($old[$key] -ceq $new[$key]) { continue }
        if ($key.Contains('.')) { return $key }
        $fallback = $key
    }
    return $fallback
}

function Publish-UnrealNetModule([int] $Version, [string] $Destination, [switch] $Offline) {
    if ($Version -eq 2 -and ($features.Count -or [IO.File]::Exists("$managed/Orbit.Features.json"))) {
        Stop-UnrealNetBuild 'V1/V2 patching is for single-entry projects. For gameplay packages use method updates in PIE or rebuild the package.' Feature 'Orbit.Features.json'
    }
    Build-UnrealNetModule $Version | Out-Host
    Export-UnrealNetScripts $Version "$work/Check" | Out-Host
    if ($editorMode) {
        $types = "$work/Check/Intermediate/UnrealNet/EditorTypes.json"
        $index = "$work/Check/Intermediate/UnrealNet/EditorIndex.json"
        if ($Candidate -or $Offline) {
            if (![IO.File]::Exists("$managed/NativeTypes.json") -or ![IO.File]::Exists("$managed/EditorTypes.json")) {
                Stop-UnrealNetBuild 'Missing editor type descriptions. Close the editor and run prepare.'
            }
            $baseline = Get-Content -LiteralPath "$managed/NativeTypes.json" -Raw | ConvertFrom-Json
            $proposed = Get-Content -LiteralPath $types -Raw | ConvertFrom-Json
            if ($baseline.staticHash -cne $proposed.staticHash) {
                $change = Get-UnrealNetChangedDeclaration $baseline $proposed -Native
                Stop-UnrealNetBuild "Static UE declarations changed ($change). Close the editor and run prepare." Prepare $change
            }
        }
        # Offline compile can register changed editor layouts. A PIE patch must match the
        # currently published layout, which can differ from the last native build.
        if ((!$Candidate -or $Version -eq 2) -and
            (Get-FileHash -LiteralPath $types).Hash -cne (Get-FileHash -LiteralPath "$managed/EditorTypes.json").Hash) {
            if ($Offline) {
                # Use the same validated transaction as the editor when layouts change.
                $Candidate = [guid]::NewGuid().ToString('N')
            } else {
                $message = 'UE reflection types changed. Stop PIE and use Compile C# in the editor.'
                if (!$Candidate) { throw $message }
                $active = Get-Content -LiteralPath "$managed/EditorTypes.json" -Raw | ConvertFrom-Json
                $change = Get-UnrealNetChangedDeclaration $active $proposed
                Stop-UnrealNetBuild "$message ($change)" StopPIE $change
            }
        }
        if ($Candidate) {
            $Destination = "$managed/Stage/$Candidate"
            if (Test-Path -LiteralPath $Destination) { throw 'This editor candidate already exists.' }
            [IO.Directory]::CreateDirectory($Destination) | Out-Null
            Copy-Item -LiteralPath $types,$index -Destination $Destination
        }
        if ($Version -eq 1) {
            if ($Candidate) { Export-UnrealNetPreviews "$Destination/Previews" }
            else { Export-UnrealNetPreviews }
            Publish-UnrealNetFeatures -IndexRoot $Destination -Refresh
        }
    } elseif ((Get-FileHash -LiteralPath "$work/Check/$header").Hash -ne (Get-FileHash -LiteralPath "$root/$header").Hash) {
        throw 'UE reflection types changed. Stop and rebuild the game.'
    }
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
    $temp = "$Destination/$([IO.Path]::GetRandomFileName())"
    try {
        [IO.File]::Copy("$gameBuild$Version/bin/$name/release/Orbit.Game.dll", $temp)
        [IO.File]::Move($temp, "$Destination/Orbit.Game.dll", $true)
        if ($editorMode -and !$Candidate -and $Version -eq 1) {
            Copy-Item -LiteralPath $index -Destination "$Destination/EditorIndex.json" -Force
        }
    } finally { [IO.File]::Delete($temp) }
    if ($Offline) {
        if ($Candidate) { Invoke-UnrealNetLayout $Candidate }
        else { Write-Host '[UnrealNet:Managed] Updated the game module.' }
    }
}

function Update-UnrealNetGame([switch] $UseOriginal, [int] $VerifyPid = 0) {
    $active = Get-UnrealNetSession
    if (!$active -or ($VerifyPid -and $active.Id -ne $VerifyPid)) { throw 'No matching game session. Use run first.' }
    Assert-UnrealNetPackage
    $version = if ($UseOriginal) { 1 } else { 2 }
    $nonce = [guid]::NewGuid().ToString('N')
    $temp = "$patchDir/$nonce.tmp"
    $result = "$patchDir/$nonce.result"
    try {
        if (!$UseOriginal) {
            Publish-UnrealNetModule 2 $patchDir
        }
        if ($active.HasExited) { throw 'Game exited before reload.' }
        [IO.File]::WriteAllText($temp, "$($active.Id) $nonce $version")
        [IO.File]::Move($temp, "$patchDir/request.txt", $true)
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (![IO.File]::Exists($result)) {
            if ($active.HasExited -or $timer.Elapsed.TotalSeconds -ge 30) { throw "No response from PID $($active.Id)." }
            Start-Sleep -Milliseconds 75
        }
        $response = [IO.File]::ReadAllLines($result)
        if ($response[0] -cne "ok $($active.Id) $version") { throw $response[0] }
        if ($VerifyPid -and ($response.Length -ne 2 -or $response[1] -cne 'unloaded')) {
            throw "Previous load context was retained on switch to V$version."
        }
        Write-Host "Applied V$version in PID $($active.Id)."
    } finally {
        [IO.File]::Delete($temp)
        [IO.File]::Delete($result)
    }
}
