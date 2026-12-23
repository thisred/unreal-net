#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Package = "$PSScriptRoot\out\Package\Windows",
    [switch] $PublishPatch,
    [switch] $TestSchemaMismatch
)

$ErrorActionPreference = 'Stop'
$Package = [IO.Path]::GetFullPath($Package)
$run = "$PSScriptRoot\out\Test-$([guid]::NewGuid().ToString('N').Substring(0, 10))"
$game = "$run\Windows"
$bin = "$game\Orbit\Binaries\Win64"
$exe = "$bin\Orbit-Win64-Shipping.exe"
$managed = "$bin\Managed"
$patch = "$managed\Patch\Orbit.Game.dll"
$publish = "$Package\Orbit\Binaries\Win64\Managed\Patch"
$evidence = "$run\Evidence"
New-Item -ItemType Directory -Path $evidence | Out-Null
Write-Host "Evidence: $evidence"

function Get-OrbitManifest([string] $Windows) {
    $player = "$Windows\Orbit\Binaries\Win64"
    $files = @("$Windows\Orbit.exe", "$player\Orbit-Win64-Shipping.exe")
    foreach ($assembly in 'Host', 'Bindings', 'Game', 'Contracts') {
        $files += "$player\Managed\Orbit.$assembly.dll"
    }
    foreach ($extension in 'pak', 'utoc', 'ucas') {
        $assets = @(Get-ChildItem -LiteralPath "$Windows\Orbit\Content\Paks" -File -Recurse -Filter "*.$extension")
        if (!$assets.Count) { throw "Missing .$extension assets under $Windows" }
        $files += $assets.FullName
    }
    foreach ($path in $files | Sort-Object) {
        $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        "$hash  $([IO.Path]::GetRelativePath($Windows, $path))"
    }
}

$before = @(Get-OrbitManifest $Package)
$before | Set-Content -LiteralPath "$evidence\before.sha256"
& {
    # Robocopy uses exit codes 0-7 for successful copy operations.
    $PSNativeCommandUseErrorActionPreference = $false
    & robocopy.exe $Package $game /E /XD $publish Saved /NFL /NDL /NJH /NJS /NP /R:1 /W:1
    if ($LASTEXITCODE -ge 8) { throw "Could not copy the Windows package. Robocopy returned $LASTEXITCODE" }
}
if ((Test-Path -LiteralPath "$managed\Patch") -or (Compare-Object $before @(Get-OrbitManifest $game))) {
    throw 'Expected an isolated copy of the original package with V1 only.'
}
Copy-Item -LiteralPath "$managed\Orbit.Game.dll" -Destination "$evidence\V1.dll"
$v1 = (Get-FileHash -LiteralPath "$evidence\V1.dll").Hash

function Wait-OrbitOutput([string] $Path, [int] $TimeoutSeconds = 30) {
    $until = [datetime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([datetime]::UtcNow -lt $until) {
        if ($process.HasExited) { throw "Game exited ($($process.ExitCode)) while waiting for $Path" }
        if (Test-Path -LiteralPath $Path -PathType Leaf) {
            try {
                $file = [IO.File]::Open($Path, 'Open', 'Read', 'None')
                try {
                    if ($file.Length -gt 0) { return }
                } finally {
                    $file.Dispose()
                }
            } catch [IO.IOException] {
                # UE is still writing the frame.
            }
        }
        Start-Sleep -Milliseconds 70
    }
    throw "Timed out waiting for $Path"
}

function Test-OrbitMaterialPreview {
    Add-Type -AssemblyName System.Drawing
    $images = [Collections.Generic.List[Drawing.Bitmap]]::new()
    try {
        foreach ($name in '14', 'pattern-only', 'tint-only') {
            $image = [Drawing.Bitmap]::new("$evidence\$name.png")
            $images.Add($image)
            if ($image.Width -ne 1280 -or $image.Height -ne 720) { throw "Unexpected screenshot size for $name." }
        }
        # The fixed 96 x 96 sample is entirely inside the V2 cube, away from the animated radar.
        $patternChanges = $tintChanges = 0
        for ($y = 308; $y -lt 404; $y++) {
            for ($x = 292; $x -lt 388; $x++) {
                $stripes = $images[0].GetPixel($x, $y)
                $grid = $images[1].GetPixel($x, $y)
                $amber = $images[2].GetPixel($x, $y)
                if ([Math]::Abs([int]$stripes.B - $grid.B) -gt 32) { $patternChanges++ }
                if ($grid.B -gt $grid.R -and $amber.R -gt $amber.B) { $tintChanges++ }
            }
        }
        if ($patternChanges -lt 1800 -or $tintChanges -lt 7200) {
            throw "Stationary preview did not update. Pattern $patternChanges and tint $tintChanges of 9216 pixels."
        }
        return [pscustomobject]@{ Pixels = 9216; PatternChanges = $patternChanges; TintChanges = $tintChanges }
    } finally {
        foreach ($image in $images) { $image.Dispose() }
    }
}

function Assert-OrbitAsyncAssets($Samples, $Cases, [string] $Rejection) {
    $expected = @{
        'Mesh/0' = '0,Cylinder'
        'Texture/0' = '0,T_SignalB'
        'Material/0' = '0,M_SignalPreview'
        'WrongType/0' = '0,TypeLoadException'
        'Missing/0' = '0,TypeLoadException'
        'Malformed/0' = '0,ArgumentException'
        'Unsupported/0' = '0,NotSupportedException'
        'PreCanceled/0' = '0,Canceled'
        'Explicit/0' = '0,Canceled'
        'Teardown/0' = '0,Canceled'
        'Stopped/0' = '0,0'
    }
    $attempt = 0
    $active = 1
    foreach ($case in $Cases) {
        $action, $version = $case[0], $case[1]
        if ($action -notin 'Swap', 'Reject', $Rejection) { continue }
        $attempt++
        if ($action -ceq 'Swap') {
            $expected["Current/$attempt"] = "$active,Canceled"
            $expected["Candidate/$attempt"] = "$version,T_SignalB"
            $active = $version
        } else {
            $expected["Current/$attempt"] = "$active,T_SignalB"
            # Both script failures happen during restoration, after the candidate starts its own load.
            if ($action -ceq $Rejection) {
                $expected["Candidate/$attempt"] = "2,Canceled"
            }
        }
    }
    $stop = $Samples[-1]
    if ($stop.Phase -cne 'Stopped' -or [int]$stop.Thread -le 0) { throw 'Missing world stop on the game thread.' }
    foreach ($sample in $Samples) {
        $key = "$($sample.Phase)/$($sample.Attempt)"
        $actual = "$($sample.Version),$($sample.Outcome)"
        $mustDefer = $sample.Phase -in 'Mesh', 'Texture', 'Material', 'Explicit', 'Current', 'Candidate', 'Teardown'
        if ($expected[$key] -cne $actual -or $sample.Thread -cne $stop.Thread -or
            ($mustDefer -and $sample.Deferred -cne 'True')) {
            throw "Unexpected async asset result for $key. Expected $($expected[$key]) on thread $($stop.Thread). Got $sample"
        }
        $expected.Remove($key)
    }
    if ($expected.Count) { throw "Missing async asset results for $($expected.Keys -join ', ')." }
}

function Get-OrbitRuntime {
    $modules = (Get-Process -Id $process.Id).Modules |
        Where-Object { $_.ModuleName -in 'hostfxr.dll', 'coreclr.dll', 'clrjit.dll' } |
        Select-Object ModuleName, FileName, @{ Name = 'Version'; Expression = { $_.FileVersionInfo.ProductVersion } },
            @{ Name = 'Major'; Expression = { $_.FileVersionInfo.ProductMajorPart } }
    $cores = @($modules | Where-Object ModuleName -eq 'coreclr.dll')
    if ($cores.Count -ne 1) { throw "Expected one CoreCLR in PID $($process.Id), found $($cores.Count)" }
    $path = [IO.Path]::GetRelativePath("$bin\DotNet", $cores[0].FileName)
    if ($path -notmatch '^shared\\Microsoft\.NETCore\.App\\11\.0\.\d+\\coreclr\.dll$' -or $cores[0].Major -ne 11) {
        throw "Expected the package-local CoreCLR 11, loaded $($cores[0].FileName) $($cores[0].Version)"
    }
    return $modules
}

function Assert-OrbitActor($Row, [int] $Percent, [int] $Count, [int] $Version,
    [Collections.Generic.List[string]] $Identities, [Collections.Generic.List[string]] $Components) {
    if ($Row.ActorCount -ne '1' -or [int]$Row.ActorId -le 0 -or [int]$Row.ActorSerial -le 0) {
        throw "Step $($Row.Step) expected one live Blueprint actor. Found $($Row.ActorCount), ID $($Row.ActorId), serial $($Row.ActorSerial)."
    }
    $key = "$($Row.ActorId)/$($Row.ActorSerial)"
    if ($Row.Action -in 'Boot', 'Reset') {
        if ($Identities.Contains($key)) { throw "Step $($Row.Step) expected a new actor, found $key again." }
        $Identities.Add($key)
    } elseif ($key -ne $Identities[-1]) {
        throw "Step $($Row.Step) replaced actor $($Identities[-1]) with $key during $($Row.Action)."
    }

    $class = if ($Row.Step -ge 25) { 'BP_ScanRelay' } else { 'BP_ScanTarget' }
    $mesh, $pattern, $dynamic = if ($Version -eq 2) { 'Cube', 'T_SignalB', '1' } else { 'Sphere', 'T_SignalA', '0' }
    if ($Row.MeshPath -cne "/Engine/BasicShapes/$mesh.$mesh" -or
        $Row.BaseMaterial -cne '/Game/Orbit/Signals/M_Signal.M_Signal' -or
        $Row.Pattern -cne "/Game/Orbit/Signals/$pattern.$pattern" -or $Row.IsDynamic -cne $dynamic) {
        throw "Step $($Row.Step) unexpected assets on SignalMesh: $($Row.MeshPath), $($Row.BaseMaterial), $($Row.Pattern), dynamic=$($Row.IsDynamic)."
    }
    if ($Row.Blueprint -cne "/Game/Orbit/Blueprints/$class.${class}_C" -or
        $Row.Component -cne 'SignalMesh' -or $Row.Mesh -cne $mesh -or
        [int]$Row.ComponentId -le 0 -or [int]$Row.ComponentSerial -le 0 -or
        $Row.Visible -ne [string][int]($Count -gt 0)) {
        throw "Step $($Row.Step) invalid Blueprint component. Found $($Row.Blueprint), $($Row.Component), $($Row.Mesh), visible $($Row.Visible)."
    }
    $component = "$($Row.ComponentId)/$($Row.ComponentSerial)"
    if ($Row.Action -in 'Boot', 'Reset') {
        if ($Components.Contains($component)) { throw "Step $($Row.Step) reused component $component after reset." }
        $Components.Add($component)
    } elseif ($component -ne $Components[-1]) {
        throw "Step $($Row.Step) replaced component $($Components[-1]) with $component during $($Row.Action)."
    }
    $scale, $height = if ($Version -eq 2) { 1.5, 40.0 } else { 1.0, 0.0 }
    if ($Row.Action -notin 'Reject', 'MissingScript', 'SchemaMismatch' -and $Percent -lt 100) {
        $visibility = if ($Count -gt 0) { 'visible' } else { 'hidden' }
        $status = [string]::Format([Globalization.CultureInfo]::InvariantCulture,
            '{0}   /   {1:0.0}x   /   Z {2:0.00} cm   /   {3}', $class, $scale, (123.75 + $height), $visibility)
        if ($Row.Status -cne $status) { throw "Step $($Row.Step) class or component readback mismatch. $($Row.Status)" }
    }
    $expected = @{
        ActorX = $Percent * 10.0 + 0.125; ActorY = $Count * -2.5; ActorZ = 123.75
        MeshX = $Percent * 10.0 + 0.125; MeshY = $Count * -2.5; MeshZ = 123.75 + $height
        ScaleX = $scale; ScaleY = $scale; ScaleZ = $scale
    }
    foreach ($axis in $expected.Keys) {
        if ([string]::IsNullOrWhiteSpace($Row.$axis)) { throw "Step $($Row.Step) missing $axis." }
        $actual = [double]::Parse($Row.$axis, [Globalization.CultureInfo]::InvariantCulture)
        if (![double]::IsFinite($actual) -or [Math]::Abs($actual - $expected[$axis]) -gt 0.000001) {
            throw "Step $($Row.Step) expected $axis $($expected[$axis]), found $actual on actor $key."
        }
    }
}

function Assert-OrbitRuntimeComponents($Row, $Previous, [int] $Version, [Collections.Generic.HashSet[string]] $Identities) {
    foreach ($flag in 'BoxCount', 'CameraCount', 'BoxRegistered', 'CameraRegistered', 'BoxOnRoot', 'CameraOnBox') {
        if ($Row.$flag -cne '1') { throw "Step $($Row.Step) expected $flag=1, got $($Row.$flag)." }
    }
    foreach ($name in 'Box', 'Camera') {
        $id = $name + 'Id'
        $serial = $name + 'Serial'
        $identity = "$($Row.$id)/$($Row.$serial)"
        if ([int]$Row.$id -le 0 -or [int]$Row.$serial -le 0) {
            throw "Step $($Row.Step) invalid $name component ID/serial $identity."
        }
        if ($null -eq $Previous) {
            if (!$Identities.Add($identity)) { throw "Step $($Row.Step) reused $name $identity on a new actor." }
        } elseif ($Row.$id -cne $Previous.$id -or $Row.$serial -cne $Previous.$serial) {
            throw "Step $($Row.Step) replaced $name on the same actor with $identity."
        }
    }
    $side, $height, $fov = if ($Version -eq 2) { 12, 10, 95 } else { 6, 5, 75 }
    $expected = @{ ExtentX = $side; ExtentY = $side; ExtentZ = $height; FieldOfView = $fov }
    foreach ($field in $expected.Keys) {
        $actual = [double]::Parse($Row.$field, [Globalization.CultureInfo]::InvariantCulture)
        if ($actual -ne $expected[$field]) {
            throw "Step $($Row.Step) expected $field=$($expected[$field]) for V$Version, got $actual."
        }
    }
}

function Assert-OrbitSettings($Row, [double] $MeshZ) {
    $limit, $scale = if ([int]$Row.Step -ge 25) { 240, 2 } else { 120, 1 }
    $height = [int][Math]::Round($MeshZ * 100.0)
    if ($Row.MaxCharge -cne "$limit" -or $Row.CanCharge -cne '1' -or $Row.SignalSource -cne 'SignalMesh' -or
        [double]::Parse($Row.ChargeScale, [Globalization.CultureInfo]::InvariantCulture) -ne $scale) {
        throw "Step $($Row.Step) expected MaxCharge=$limit ChargeScale=$scale CanCharge=1 SignalSource=SignalMesh. Got $($Row.MaxCharge), $($Row.ChargeScale), $($Row.CanCharge), $($Row.SignalSource)."
    }
    if ($Row.ScriptLimit -cne "$limit" -or $Row.ScriptHeight -cne "$height") {
        throw "Step $($Row.Step) expected QueryLimit()=$limit QueryHeight()=$height. Got $($Row.ScriptLimit), $($Row.ScriptHeight)."
    }
    return $scale
}

function Assert-OrbitScriptFrame($Row, $Previous, [int] $Version, [Collections.Generic.List[string]] $Identities) {
    if ($Row.ScriptType -cne 'Orbit.Game.ScanTargetScript' -or [int]$Row.ScriptId -le 0 -or [int]$Row.ScriptSerial -le 0) {
        throw "Step $($Row.Step) invalid script component. Found $($Row.ScriptType), ID $($Row.ScriptId), serial $($Row.ScriptSerial)."
    }
    $identity = "$($Row.ScriptId)/$($Row.ScriptSerial)"
    $charge = 0
    $ticks = 0
    if ($Row.Action -in 'Boot', 'Reset') {
        if ($Identities.Contains($identity)) { throw "Step $($Row.Step) reused script $identity after reset." }
        $Identities.Add($identity)
    } else {
        if ($identity -ne $Identities[-1]) { throw "Step $($Row.Step) replaced script $($Identities[-1]) with $identity." }
        $charge = [int]$Previous.Charge
        $ticks = [int]$Previous.ScriptTicks
    }
    $meshZ = [double]::Parse($Row.MeshZ, [Globalization.CultureInfo]::InvariantCulture)
    $scale = Assert-OrbitSettings -Row $Row -MeshZ $meshZ
    $charge += if ($Version -eq 1) { 3 * $scale } else { 6 * $scale }
    if ($Row.Charge -ne "$charge" -or [int]$Row.ScriptTicks -le $ticks) {
        throw "Step $($Row.Step) expected charge $charge and ticks > $ticks. Got $($Row.Charge) and $($Row.ScriptTicks) on $identity."
    }
}

function Assert-OrbitScriptEvents($Rows, $Events) {
    # Reset spawns a replacement before destroying its predecessor. Step 23 destroys the actor in UE first.
    $expected = @(
        @('BeginPlay', 0),
        @('BeginPlay', 10), @('EndPlay', 9),
        @('Reload', 14), @('Reload', 16), @('Reload', 18), @('Reload', 20),
        @('EndPlay', 22), @('BeginPlay', 23),
        @('Reload', 24),
        @('BeginPlay', 25), @('EndPlay', 24),
        @('Reload', 27), @('EndPlay', 29)
    )
    if ($Events.Count -ne $expected.Count) { throw "Expected $($expected.Count) script events, got $($Events.Count)." }
    $owners = @{}
    $seconds = @{}
    for ($i = 0; $i -lt $expected.Count; $i++) {
        $name, $step = $expected[$i]
        $frame = $Rows[$step]
        $record = $Events[$i]
        $identity = "$($frame.ScriptId)/$($frame.ScriptSerial)"
        if ($record.Event -cne $name -or $record.ScriptId -ne $frame.ScriptId -or
            $frame.ModuleLabel -cne "MODULE   /   V$($record.Version)" -or [uint64]$record.Actor -eq 0) {
            throw "Unexpected script event $i for step $step. Expected $name on $identity, got $record."
        }
        $elapsed = [double]::Parse($record.Seconds, [Globalization.CultureInfo]::InvariantCulture)
        if (![double]::IsFinite($elapsed) -or [string]::IsNullOrWhiteSpace($record.Ticks)) {
            throw "Invalid script timing in event $i for $identity."
        }
        if ($name -eq 'BeginPlay') {
            if ($owners.ContainsValue($record.Actor) -or $record.Ticks -ne '0' -or $record.Charge -ne '0' -or $elapsed -ne 0) {
                throw "Step $step did not start a fresh script instance. $record"
            }
            $owners[$identity] = $record.Actor
        } else {
            if ($owners[$identity] -ne $record.Actor -or $elapsed -le $seconds[$identity]) {
                throw "Step $step lost script owner or elapsed time for $identity. $record"
            }
            $last = if ($name -eq 'Reload') { $Rows[$step - 1] } else { $frame }
            if ($record.Charge -ne $last.Charge -or [int]$record.Ticks -lt [int]$last.ScriptTicks -or
                ($name -eq 'Reload' -and [int]$record.Ticks -ge [int]$frame.ScriptTicks)) {
                throw "Step $step lost script state at $name on $identity. $record"
            }
        }
        $seconds[$identity] = $elapsed
    }
}

function Assert-OrbitComponentQueries($Queries, $Events, $Lifetime) {
    $live = @($Events | Where-Object Event -CIn 'BeginPlay', 'Reload')
    if (($Queries.Event -join ',') -cne $Lifetime -or $Queries.Count -ne $live.Count) {
        throw "Missing component queries or unexpected lifetime. Found $($Queries.Event -join ',')."
    }
    $seen = [Collections.Generic.HashSet[uint64]]::new()
    for ($i = 0; $i -lt $Queries.Count; $i++) {
        $sample = $Queries[$i]
        $reload = $live[$i].Event -ceq 'Reload'
        if ($sample.Actor -cne $live[$i].Actor -or $reload -ne ($sample.Event -ceq 'reused') -or
            $sample.All -cne '5' -or $sample.Scenes -cne '4') {
            throw "Unexpected component owner, type counts or reload at sample $i. $sample"
        }
        $tags = $sample.Tagged, $sample.TaggedScripts, $sample.TaggedMeshes
        if ($reload) {
            $previous = $Queries[$i - 1]
            if (($tags -join ',') -cne '2,1,1' -or $sample.Actor -cne $previous.Actor -or
                $sample.Script -cne $previous.Script -or $sample.Mesh -cne $previous.Mesh -or
                $sample.Box -cne $previous.Box -or $sample.Camera -cne $previous.Camera -or
                $sample.TemporaryBox -or $sample.TemporaryCamera) {
                throw "Component identity or tag filters changed on reload at sample $i. $sample"
            }
        } else {
            if (($tags -join ',') -cne '0,0,0') { throw "Unexpected tags on a fresh target at sample $i. $sample" }
            foreach ($key in $sample.Actor, $sample.Script, $sample.Mesh, $sample.Box, $sample.Camera,
                $sample.TemporaryBox, $sample.TemporaryCamera) {
                if ([uint64]$key -eq 0 -or !$seen.Add([uint64]$key)) {
                    throw "Invalid or reused world key at sample $i. $sample"
                }
            }
        }
    }
}

function Assert-OrbitExternalScripts($Frames, $Events, $RuntimeIdentities) {
    if ($Frames.Count -ne 7 -or ($Frames.Step -join ',') -ne '11,12,13,14,15,16,29' -or
        ($Frames.Charge -join ',') -ne '3,6,9,15,21,24,6') {
        throw 'UE-spawned actor did not receive independent events across reloads.'
    }
    $previous = 0
    for ($i = 0; $i -lt 7; $i++) {
        $frame = $Frames[$i]
        $null = Assert-OrbitSettings -Row $frame -MeshZ 0
        $prior = if ($i -notin 0, 6) { $Frames[$i - 1] }
        $version = if ($frame.Step -in '14', '15') { 2 } else { 1 }
        Assert-OrbitRuntimeComponents $frame $prior $version $RuntimeIdentities
        if ($i -eq 6) { $previous = 0 }
        if ($frame.ScriptType -cne 'Orbit.Game.ScanTargetScript' -or [int]$frame.ScriptId -le 0 -or
            [int]$frame.ScriptSerial -le 0 -or [int]$frame.ScriptTicks -le $previous -or
            ($i -lt 6 -and ($frame.ScriptId -ne $Frames[0].ScriptId -or $frame.ScriptSerial -ne $Frames[0].ScriptSerial))) {
            throw "Invalid external script at step $($frame.Step)."
        }
        $previous = [int]$frame.ScriptTicks
    }
    if (($Events.Event -join ',') -cne 'BeginPlay,Reload,Reload,EndPlay,BeginPlay,Detached' -or
        ($Events.Charge -join ',') -ne '0,9,21,24,0,6' -or ($Events.Version -join ',') -ne '1,2,1,1,1,1' -or
        ($Events.ScriptId -join ',') -ne ((@($Frames[0].ScriptId) * 4 + @($Frames[-1].ScriptId) * 2) -join ',')) {
        throw "Unexpected UE-owned script lifecycle. $Events"
    }
}

$scriptColumns = 'ScriptType', 'ScriptId', 'ScriptSerial', 'Charge', 'ScriptTicks',
    'MaxCharge', 'ChargeScale', 'CanCharge', 'SignalSource', 'ScriptLimit', 'ScriptHeight'
$runtimeColumns = 'BoxCount', 'CameraCount', 'BoxId', 'BoxSerial', 'CameraId', 'CameraSerial',
    'BoxRegistered', 'CameraRegistered', 'BoxOnRoot', 'CameraOnBox', 'ExtentX', 'ExtentY', 'ExtentZ', 'FieldOfView'
$columns = 'Pid', 'PanelId', 'ScanId', 'ResetId', 'SwapId', 'SignalId', 'PercentId', 'CountId', 'Result', 'Signal',
    'ScanEnabled', 'PercentLabel', 'CountLabel', 'Headline', 'Status', 'Sector', 'ScanLabel', 'ResetLabel',
    'ModuleLabel', 'SwapLabel', 'ActorCount', 'ActorId', 'ActorSerial', 'ActorX', 'ActorY', 'ActorZ',
    'Blueprint', 'Component', 'Mesh', 'ComponentId', 'ComponentSerial', 'Visible', 'MeshX', 'MeshY', 'MeshZ',
    'ScaleX', 'ScaleY', 'ScaleZ'
$columns += $scriptColumns + $runtimeColumns
$columns += 'MeshPath', 'BaseMaterial', 'Pattern', 'IsDynamic'
$rejectionAction, $rejectionException, $rejectionLog = if ($TestSchemaMismatch) {
    'SchemaMismatch', 'InvalidDataException', 'schema-mismatch.log'
} else {
    'MissingScript', 'TypeLoadException', 'missing-script.log'
}
# Each entry specifies the action and the expected module, scan count and percent after it.
$cases = @(
    @('Boot',   1, 0,   0),
    @('Scan',   1, 1,  12),
    @('Scan',   1, 2,  24),
    @('Scan',   1, 3,  36),
    @('Scan',   1, 4,  48),
    @('Scan',   1, 5,  60),
    @('Scan',   1, 6,  72),
    @('Scan',   1, 7,  84),
    @('Scan',   1, 8,  96),
    @('Scan',   1, 9, 100),
    @('Reset',  1, 0,   0),
    @('Scan',   1, 1,  12),
    @('Reject', 1, 1,  12),
    @('Scan',   1, 2,  24),
    @('Swap',   2, 2,  24),
    @('Scan',   2, 3,  49),
    @('Swap',   1, 3,  49),
    @('Scan',   1, 4,  61),
    @('Swap',   2, 4,  61),
    @('Scan',   2, 5,  86),
    @('Swap',   1, 5,  86),
    @('Scan',   1, 6,  98),
    @('Scan',   1, 7, 100),
    @('Reset',  1, 0,   0),
    @('Swap',   2, 0,   0),
    @('Reset',  2, 0,   0),
    @('Scan',   2, 1,  25),
    @('Swap',   1, 1,  25),
    @($rejectionAction, 1, 1, 25),
    @('Scan',   1, 2,  37)
)
$rows = [Collections.Generic.List[object]]::new()
$actorIdentities = [Collections.Generic.List[string]]::new()
$componentIdentities = [Collections.Generic.List[string]]::new()
$runtimeIdentities = [Collections.Generic.HashSet[string]]::new()
$scriptIdentities = [Collections.Generic.List[string]]::new()
$oldProbe = $env:ORBIT_PROBE
try {
    $env:ORBIT_PROBE = $evidence
    $process = Start-Process -FilePath $exe -WorkingDirectory $bin -PassThru -WindowStyle Hidden -ArgumentList @(
        '-windowed', '-ResX=1280', '-ResY=720', '-NoSplash', '-unattended', '-nosound', '-NoScreenMessages')
} finally {
    $env:ORBIT_PROBE = $oldProbe
}

try {
    $started = $process.StartTime.ToUniversalTime()
    for ($step = 0; $step -lt $cases.Count; $step++) {
        $action, $version, $count, $percent = $cases[$step]
        if ($step -eq 12) {
            New-Item -ItemType Directory -Path "$managed\Patch" | Out-Null
            [IO.File]::WriteAllBytes($patch, [byte[]](1, 2, 3, 4, 5))
            $bad = (Get-FileHash -LiteralPath $patch).Hash
        }
        if ($step -eq 14) {
            $compileStart = [datetime]::UtcNow
            if ($process.HasExited -or $compileStart -le $started) { throw 'V1 must be running before building V2.' }
            & "$PSScriptRoot\Build-Patch.ps1" -Destination $managed -Artifacts "$run\NewBuild" |
                Tee-Object -FilePath "$evidence\patch-build.log" | Out-Host
            $compileEnd = [datetime]::UtcNow
            if ($process.HasExited) { throw 'The game exited during V2 compilation.' }
            $v2 = (Get-FileHash -LiteralPath $patch).Hash
            if ($v2 -in $v1, $bad) { throw 'The patch build did not produce a new assembly.' }
            Copy-Item -LiteralPath $patch -Destination "$evidence\V2.dll"
        }
        if ($action -eq $rejectionAction) {
            # Only the live actor script differs from the accepted V2. Leave the game sources untouched.
            $targets = "$run\$action.targets"
            $replacement = ''
            if ($TestSchemaMismatch) {
                $source = Get-Content -LiteralPath "$PSScriptRoot\Managed\Game\ScanTargetScript.cs" -Raw
                $attribute = [regex]'(?m)^[ \t]*\[OrbitFunction\][ \t]*\r?\n(?=[ \t]*public int QueryHeight\(\))'
                if ($attribute.Matches($source).Count -ne 1) { throw 'Expected one [OrbitFunction] on QueryHeight().' }
                $attribute.Replace($source, '') | Set-Content -LiteralPath "$run\ScanTargetScript.cs" -NoNewline
                $replacement = '<Compile Include="$(MSBuildThisFileDirectory)ScanTargetScript.cs" />'
            }
            @"
<Project>
  <Target Name="ReplaceProbeScript" BeforeTargets="CoreCompile" Condition="'`$(MSBuildProjectName)' == 'Orbit.Game'">
    <ItemGroup>
      <Compile Remove="ScanTargetScript.cs" />
      $replacement
    </ItemGroup>
  </Target>
</Project>
"@ | Set-Content -LiteralPath $targets
            & dotnet build "$PSScriptRoot\Managed\Game\Orbit.Game.csproj" -c Release -p:PatchVersion=2 `
                "-p:CustomAfterMicrosoftCommonTargets=$targets" --artifacts-path "$run\$action" *> "$evidence\$rejectionLog"
            if ($LASTEXITCODE) { throw "Could not build the $action test module." }
            Copy-Item "$run\$action\bin\Orbit.Game\release\Orbit.Game.dll" -Destination $patch -Force
            $rejected = (Get-FileHash -LiteralPath $patch).Hash
            if ($rejected -in $v1, $v2, $bad) { throw "Expected a distinct $action DLL." }
            if (Test-Path -LiteralPath "$evidence\rejected.txt") { throw 'Unexpected earlier script rejection.' }
        }
        $stem = Join-Path $evidence $step.ToString('00')
        [IO.File]::WriteAllText("$stem.go", $action)
        Wait-OrbitOutput "$stem.csv" 60
        $row = Get-Content -LiteralPath "$stem.csv" -Raw -Encoding utf8 | ConvertFrom-Csv -Header $columns
        $row | Add-Member -NotePropertyMembers @{ Step = $step; Action = $action; Utc = [datetime]::UtcNow.ToString('O') }
        $rows.Add($row)
        Write-Host "$step  $action  $($row.ModuleLabel)  $($row.PercentLabel)  $($row.CountLabel)  $($row.Status)"
        Wait-OrbitOutput "$stem.png"
        $ids = ($columns[1..7] | ForEach-Object { $row.$_ }) -join ','
        if ($step -eq 0) {
            $identity = $ids
            $modules = @(Get-OrbitRuntime)
            $modules | ConvertTo-Json | Set-Content -LiteralPath "$evidence\runtime.json"
        }
        if ([int]$row.Pid -ne $process.Id -or $ids -ne $identity -or $row.Result -ne '0') {
            throw "Step $step failed. PID $($row.Pid), widgets $ids, result $($row.Result). $($row.Status)"
        }
        Assert-OrbitActor -Row $row -Percent $percent -Count $count -Version $version `
            -Identities $actorIdentities -Components $componentIdentities
        Assert-OrbitScriptFrame -Row $row -Previous $rows[$step - 1] -Version $version -Identities $scriptIdentities
        $prior = if ($action -notin 'Boot', 'Reset') { $rows[$step - 1] }
        Assert-OrbitRuntimeComponents $row $prior $version $runtimeIdentities

        $headline, $swapLabel, $gain = if ($version -eq 1) {
            'Deep space scan', 'Load V2 patch', 12
        } else {
            'Pulsar sweep', 'Restore V1', 25
        }
        if ($percent -eq 100) { $headline = 'Signal acquired' }
        if ($action -eq 'Reject' -and $row.Status -cnotlike 'Patch rejected*') {
            throw "Step $step failed to report a rejected patch. $($row.Status)"
        }
        if ($action -eq $rejectionAction) {
            if ($row.Status -cne "Patch rejected   /   $rejectionException" -or
                (Get-Content -Raw -LiteralPath "$evidence\rejected.txt") -cne 'collected') {
                throw "Step $step expected $rejectionException and a collected $action module. $($row.Status)"
            }
            Copy-Item "$evidence\V2.dll" -Destination $patch -Force
        }
        $enabled = [int]($percent -lt 100)
        $signal = [double]::Parse($row.Signal, [Globalization.CultureInfo]::InvariantCulture)
        if ($row.PercentLabel -ne "$percent%" -or $row.CountLabel -ne $count.ToString('00') -or
            $row.ScanEnabled -ne "$enabled" -or ![double]::IsFinite($signal) -or
            [Math]::Abs($signal * 100 - $percent) -gt 0.001 -or $row.Headline -cne $headline -or
            $row.ModuleLabel -cne "MODULE   /   V$version" -or $row.SwapLabel -cne $swapLabel -or
            ($enabled -and $row.ScanLabel -cne "Scan   +$gain%")) {
            throw "Step $step expected V$version, $percent%, count $count, enabled $enabled. See $stem.csv"
        }
    }
    [IO.File]::WriteAllText("$evidence\$($cases.Count).go", 'Exit')
    if (!$process.WaitForExit(30000) -or $process.ExitCode -ne 0) { throw 'Game did not exit cleanly' }
} finally {
    if (!$process.HasExited) {
        $null = $process.CloseMainWindow()
        if (!$process.WaitForExit(6000)) { $process.Kill() }
    }
    $process.Dispose()
    $rows | Export-Csv -LiteralPath "$evidence\frames.csv"
}

$preview = Test-OrbitMaterialPreview
$asyncAssets = @(Import-Csv -LiteralPath "$evidence\async-assets.csv")
Assert-OrbitAsyncAssets $asyncAssets $cases $rejectionAction
$workers = foreach ($sample in $asyncAssets | Where-Object Phase -CEQ 'Current') {
    $row = (Get-Content -Raw -LiteralPath "$evidence\worker-$($sample.Attempt).txt") -split ','
    $expected = if ($sample.Outcome -ceq 'Canceled') { 'Canceled' } else { 'Resumed' }
    if ($row.Count -ne 4 -or $row[0] -cne $sample.Thread -or [int]$row[1] -le 0 -or $row[1] -ceq $row[0] -or
        $row[3] -cne $expected -or ($expected -ceq 'Resumed' -and $row[2] -cne $row[0])) {
        throw "Unexpected return from a worker released after reload $($sample.Attempt). $row"
    }
    [ordered]@{ Attempt = $sample.Attempt; Worker = $row[1]; Outcome = $row[3]; Thread = $row[2] }
}
$assets = @(Get-Content -LiteralPath "$evidence\asset-loads.txt")
if (($assets -join ',') -cne 'Cube,M_Signal,T_SignalA,T_SignalB,restored,cleared') {
    throw "Incomplete mesh, material and texture checks: $assets"
}
$nativeComponents = @(Get-Content -LiteralPath "$evidence\native-components.txt")
if (($nativeComponents -join ',') -cne 'UCameraComponent,UBoxComponent,UChildActorComponent,UStaticMeshComponent,USceneComponent') {
    throw "Incomplete target point component lifecycle test: $nativeComponents"
}
$automatic = @(Get-Content -LiteralPath "$evidence\automatic.txt")
if (($automatic -join ',') -cne 'transform,viewpoint,hierarchy,primitive') {
    throw "Missing checks for automatically generated methods: $automatic"
}
$typed = @(Get-Content -LiteralPath "$evidence\types.txt")
if ($typed.Count -ne 5 -or $typed[0] -notmatch '^level=.+' -or $typed[1] -notmatch '^slots=.+' -or
    ($typed[2..4] -join ',') -cne 'actors=65,enums=validated,floats=validated') {
    throw "Missing typed object, array or enum checks: $typed"
}
$materials = @(Import-Csv -LiteralPath "$evidence\materials.csv")
$expiredMaterials = @(Get-Content -LiteralPath "$evidence\material-gc.txt")
if (($expiredMaterials -join ',') -cne 'expired,expired') { throw 'Missing expired material checks.' }
$swaps = @($cases | Where-Object { $_[0] -ceq 'Swap' })
if ($materials.Count -ne $swaps.Count) { throw 'Missing material swaps.' }
for ($i = 0; $i -lt $swaps.Count; $i++) {
    $sample = $materials[$i]
    $isV2 = $swaps[$i][1] -eq 2
    if ([int]$sample.Version -ne $swaps[$i][1] -or [int]$sample.Percent -ne $swaps[$i][3] -or
        $sample.Dynamic -cne [string]$isV2 -or !$sample.Name) {
        throw "Unexpected material on swap $i."
    }
    if ($isV2 -and ($sample.R -cne '0.5' -or [double]$sample.G -ne $swaps[$i][3] / 100.0 -or
        $sample.B -cne '1' -or $sample.A -cne '1')) {
        throw "Unexpected dynamic material color on swap $i."
    }
}
$actorChecks = @(Get-Content -LiteralPath "$evidence\actors.txt")
$lifetime = 'bindings,expired,reused,reused,reused,reused,native-expired,reused,expired,reused'
if (($actorChecks -join ',') -cne $lifetime) {
    throw "Missing actor lifetime checks or unexpected actor replacement: $actorChecks"
}
$componentChecks = @(Get-Content -LiteralPath "$evidence\components.txt")
if (($componentChecks -join ',') -cne $lifetime) {
    throw "Missing component lifetime checks or unexpected component replacement: $componentChecks"
}
if ((Get-Content -LiteralPath "$evidence\unmounted.txt" -Raw) -cne 'empty') {
    throw 'The actor was not cleared on unmount.'
}
if (Test-Path -LiteralPath "$evidence\script-errors.txt") {
    throw "A managed script callback failed. See $evidence\script-errors.txt"
}
$scriptEvents = @(Import-Csv -LiteralPath "$evidence\scripts.csv")
$starts = @($scriptEvents | Where-Object Event -eq BeginPlay)
if ($starts.Count -ne 6 -or @($starts.Actor | Sort-Object -Unique).Count -ne 6) { throw 'Expected six distinct script owners.' }
$externalOwners = $starts[2].Actor, $starts[5].Actor
$external = @(Import-Csv -LiteralPath "$evidence\external.csv" -Header (@('Step') + $scriptColumns + $runtimeColumns))
Assert-OrbitExternalScripts $external @($scriptEvents | Where-Object Actor -In $externalOwners) $runtimeIdentities
$targetEvents = @($scriptEvents | Where-Object Actor -NotIn $externalOwners)
Assert-OrbitScriptEvents $rows $targetEvents
$queries = @(Import-Csv -LiteralPath "$evidence\component-queries.csv")
Assert-OrbitComponentQueries $queries $targetEvents $lifetime
$cleanup = Get-Content -LiteralPath "$evidence\external.txt" -Raw
if ($cleanup -cne 'alive,detached,cleaned') { throw 'External owner or runtime component cleanup failed.' }
$unloads = @(Import-Csv -LiteralPath "$evidence\unloads.csv" -Header 'Switches', 'Collected')
$swapCount = @($rows | Where-Object Action -eq Swap).Count
if ($unloads.Count -ne $swapCount) { throw "Expected $swapCount unload probes, found $($unloads.Count)." }
for ($i = 0; $i -lt $unloads.Count; $i++) {
    $expected = $i + 1
    if ($unloads[$i].Switches -ne "$expected" -or $unloads[$i].Collected -ne "$expected") {
        throw "Old context still alive or unexpected switch count at swap $expected. See $evidence\unloads.csv"
    }
}
$after = @(Get-OrbitManifest $game)
$after | Set-Content -LiteralPath "$evidence\after.sha256"
if ((Compare-Object $before $after) -or (Compare-Object $before @(Get-OrbitManifest $Package))) {
    throw 'The executable, original assemblies or cooked assets changed during verification.'
}
if ((Get-FileHash -LiteralPath $patch).Hash -ne $v2) { throw 'V2 changed during verification.' }
if ($PublishPatch) {
    New-Item -ItemType Directory -Path $publish -Force | Out-Null
    $temporary = "$publish\Orbit.Game.$([guid]::NewGuid().ToString('N')).tmp"
    Copy-Item -LiteralPath "$evidence\V2.dll" -Destination $temporary
    if ((Get-FileHash -LiteralPath $temporary).Hash -ne $v2) { throw 'Unexpected publish hash.' }
    [IO.File]::Move($temporary, "$publish\Orbit.Game.dll", $true)
}

[ordered]@{
    Passed = $true
    Executable = $exe
    StartedUtc = $started.ToString('O')
    CompileStartUtc = $compileStart.ToString('O')
    CompileEndUtc = $compileEnd.ToString('O')
    StableFiles = $before.Count
    V1 = $v1
    V2 = $v2
    PublishedPatch = [bool]$PublishPatch
    ActorChecks = $actorChecks
    ActorCleanup = 'empty'
    ActorIdentities = $actorIdentities
    ComponentChecks = $componentChecks
    ComponentQueries = $queries
    RuntimeComponentIdentities = $runtimeIdentities
    NativeComponents = $nativeComponents
    AssetLoads = $assets
    AsyncAssets = $asyncAssets
    LateWorkers = $workers
    Preview = $preview
    ExternalCleanup = $cleanup
    TypedChecks = $typed
    MaterialSwaps = $materials
    ExpiredMaterials = $expiredMaterials.Count
    ComponentIdentities = $componentIdentities
    ScriptIdentities = $scriptIdentities
    ScriptEvents = $scriptEvents
    ExternalFrames = $external
    ExternalOwners = $externalOwners
    RejectedScriptModule = $rejected
    RejectedScriptCase = $rejectionAction
    RejectedScriptException = $rejectionException
    Unloads = $unloads
    Runtime = $modules
    Frames = $rows
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$evidence\results.json"
& "$PSScriptRoot\Report.ps1" -Evidence $evidence
$runPath = if ($TestSchemaMismatch) { 'SchemaRun.path' } else { 'LastRun.path' }
$evidence | Set-Content -LiteralPath "$PSScriptRoot\out\$runPath"
Write-Host "PASS  $($rows.Count) frames, $($rows.Count - 1) Slate clicks, $swapCount swaps, $($unloads.Count) contexts collected, $($actorIdentities.Count) managed and 2 UE actors, $($starts.Count) scripts, $($scriptEvents.Count) lifecycle events, $($before.Count) files stable. $evidence"
