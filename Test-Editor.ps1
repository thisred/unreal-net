#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/Tools/CLI/DefaultEngine.ps1"),
    [switch] $VerifyShipping,
    [switch] $MeasureActors,
    [switch] $MeasureContainers,
    [switch] $MeasureElements,
    [switch] $MeasureNested
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if ($MeasureActors -or $MeasureContainers -or $MeasureElements -or $MeasureNested) { $VerifyShipping = $true }
$operationSuites = @{}
if ($MeasureElements) { $operationSuites.Elements = @('Map','Array','Set') }
if ($MeasureNested) { $operationSuites.Nested = @('Map','Array','Set','Current','Deep','Item') }
$cli = "$PSScriptRoot/unreal-net.ps1"
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$folder = "$PSScriptRoot/out/Editor-$([guid]::NewGuid().ToString('N').Substring(0,8))"
$game = "$folder/PlayLab"
$name = 'ACreatedFromMenu'
$test = 'UnrealNet.Editor.PlayReload'
$dynamic = 'UnrealNet.Editor.DynamicActor'
$persistent = 'UnrealNet.Editor.PersistentActor'

function Invoke-EditorTest([string] $Phase, [string[]] $Flags, [string] $TestName = $test) {
    $report = "$folder/$Phase"
    $log = "$folder/$Phase.log"
    $options = @("$game/PlayLab.uproject",'-unattended','-nop4','-nosound','-NullRHI','-NoSplash',
        '-NoAutoSave','-NoLiveCoding', "-ExecCmds=Automation RunTests $TestName",
        '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",'-stdout','-FullStdOutLogOutput') + $Flags
    & $editor @options *> $log
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) {
        throw "Editor test did not finish. Inspect $log."
    }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $TestName)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
        throw "Editor test failed. Inspect $log."
    }
    $messages = @($run[0].entries | ForEach-Object { $_.event.message })
    if ($Phase -eq 'Methods' -and $messages -notcontains 'Verified unified compile with two method edits, no-op, StopPIE, Prepare, DLL cancellation, replacement and restore.') {
        throw "The unified compile test was skipped or incomplete. Inspect $log."
    }
    if ($Phase -eq 'Browser' -and $messages -notcontains 'Verified Slate type search and selection.') {
        throw 'The C# type browser was not tested.'
    }
    if ($Phase -eq 'SourceTools' -and $messages -notcontains 'Verified C# type navigation, dependencies, CS1029 and debounced auto compile recovery.') {
        throw 'Missing C# editor tool verification.'
    }
    if ($TestName -eq $test -and $messages -notcontains 'Found all ten C# actions in the Tools menu.') {
        throw "The Tools menu was not verified. Inspect $log."
    }
    if ($TestName -eq $dynamic -and !($messages -match 'PID \d+ verified new and changed C# Actor layouts')) {
        throw "The no-restart test did not complete. Inspect $log."
    }
    if ($TestName -eq $dynamic -and $messages -notcontains 'Appended a transient enum entry and used it in PIE.') {
        throw 'Missing preview enum coverage.'
    }
    if ($TestName -eq $persistent) {
        $action = if ($Phase -eq 'SaveMap') { 'saved' } else { 'verified' }
        if (!($messages -match "PID \d+ $action persistent C# Actor fixture")) { throw "Incomplete $Phase test." }
        if ($Phase -eq 'SaveMap' -and !($messages -match 'Compiled K2 overrides and inserted a new function')) {
            throw 'The editor did not compile the new UFunctions and override graphs.'
        }
        if ($Phase -eq 'MigrateMap' -and $messages -notcontains 'Rejected the incompatible FItemStack.Legacy candidate.') {
            throw 'Changing the type of a published member must be rejected.'
        }
        if ($Phase -eq 'MigrateMap' -and $messages -notcontains 'Rejected enum deletion, rename, renumbering and insertion.') {
            throw 'Incompatible enum changes were not tested.'
        }
        if ($Phase -eq 'MigrateMap' -and
            $messages -notcontains 'Restored original struct assets and overrides after a failed parent save.') {
            throw 'Missing migration rollback coverage.'
        }
        if ($Phase -in 'MigrateMap','ReopenMap' -and
            $messages -notcontains 'Verified migrated FItemStack defaults, overrides, nested arrays and maps.') {
            throw "Missing FItemStack migration coverage in $Phase."
        }
        # MigrateMap records the original, rolled-back and successfully renamed layouts.
        $ids = @($messages -cmatch '^Asset GUIDs( [A-F0-9]{32}){4}$')
        $expected = if ($Phase -eq 'MigrateMap') { 3 } else { 1 }
        if ($ids.Count -ne $expected) { throw "Missing generated asset identities in $Phase." }
        if ($Phase -eq 'SaveMap') { $script:originalIds = $ids[0] }
        if ($ids -cne $script:originalIds) { throw "Struct, member, Blueprint variable or enum package GUID changed in $Phase." }
        $calls = @($messages -match '^UFunction V[12] Grant=')
        if ($calls.Count -ne 3 -or $calls[0] -notlike 'UFunction V1 Grant=7/12 LastReward=112.*' -or
            $calls[1] -notlike 'UFunction V2 Grant=14/19 LastReward=219.*' -or $calls[2] -ne $calls[0]) {
            throw 'Expected the complete Blueprint and C# event round trip across V1, V2 and V1.'
        }
        $typed = @($messages -match '^Typed V[12] ')
        if ($typed.Count -ne 3 -or $typed[0] -ne 'Typed V1 ScoreTimesTwo=10/11 Label=1009 Exchange=7/7.' -or
            $typed[1] -ne 'Typed V2 ScoreTimesTwo=20/21 Label=2009 Exchange=14/14.' -or $typed[2] -ne $typed[0]) {
            throw 'Missing typed Blueprint calls, event overrides or ref/out results.'
        }
        $signals = @($messages -match '^Signal V[12] ')
        if ($signals.Count -ne 3 -or $signals[0] -ne 'Signal V1 Count=0/1 Value=0/1042 Shelf=43/43.' -or
            $signals[1] -ne 'Signal V2 Count=0/2 Value=0/2042 Shelf=44/44.' -or
            $signals[2] -ne 'Signal V1 Count=0/3 Value=0/1042 Shelf=43/43.') {
            throw 'The saved dispatcher, object references, sparse enums or arrays failed to round-trip.'
        }
        $properties = @($messages -match '^Properties V[12] ')
        if (!($messages -match '^FItemStack defaults 0/5, instance overrides 11/37') -or $properties.Count -ne 3 -or
            $properties[0] -ne 'Properties V1 Reward=12/38.' -or $properties[1] -ne 'Properties V2 Reward=14/40.' -or
            $properties[2] -ne 'Properties V1 Reward=15/41.') {
            throw 'Pickup properties or the saved FItemStack did not survive compilation and reload.'
        }
        $stacks = @($messages -match '^Stacks V[12] ')
        if ($stacks.Count -ne 3 -or $stacks[0] -ne 'Stacks V1 Result=1012/1038 Observed=138.' -or
            $stacks[1] -ne 'Stacks V2 Result=2014/2040 Observed=240.' -or
            $stacks[2] -ne 'Stacks V1 Result=1015/1041 Observed=141.') {
            throw 'FItemStack or FItemStack[] failed a function round trip or Blueprint event.'
        }
        $inventory = @($messages -match '^Inventory V[12] ')
        if ($inventory.Count -ne 3 -or $inventory[0] -ne 'Inventory V1 Current=112/138 Observed=1138.' -or
            $inventory[1] -ne 'Inventory V2 Current=114/140 Observed=2140.' -or
            $inventory[2] -ne 'Inventory V1 Current=115/141 Observed=1141.') {
            throw 'The nested inventory, map or set did not survive a round trip.'
        }
        $pages = @($messages -match '^LootPage V[12] ')
        if ($pages.Count -ne 3 -or $pages[0] -ne 'LootPage V1 First=212/238 Observed=1238.' -or
            $pages[1] -ne 'LootPage V2 First=214/240 Observed=2240.' -or
            $pages[2] -ne 'LootPage V1 First=215/241 Observed=1241.') {
            throw 'The loot page, typed maps or object collections did not survive a round trip.'
        }
    }
    $messages | Write-Host
}

& $cli init $game -Engine $Engine
& $cli prepare $game -Engine $Engine
$plugin = "$game/Plugins/OrbitBridge"
$files = @("$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll","$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll",
    "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h")
$native = (Get-FileHash -LiteralPath $files).Hash
Invoke-EditorTest 'ComponentBindings' @() 'UnrealNet.ComponentBindings'
Invoke-EditorTest 'Methods' '-UnrealNetMethodFixture' 'UnrealNet.Editor.MethodUpdates'
Invoke-EditorTest 'Create' "-UnrealNetCreateActor=$name"
if (![IO.File]::Exists("$game/Managed/$name.cs")) { throw 'No Actor was created.' }
Invoke-EditorTest 'Dynamic' '-UnrealNetDynamicFixture' $dynamic

# A new schema needs an idle editor to perform the instance migration.
$entry = "$game/Managed/GameEntry.cs"
$spawn = "world.SpawnActor<$name>(new FVector(400, 500, 600));"
[IO.File]::WriteAllText($entry,[IO.File]::ReadAllText($entry).Replace('world.SpawnActor<APlayLabBeacon>',"$spawn`n        world.SpawnActor<APlayLabBeacon>"))
$beacon = "$game/Managed/APlayLabBeacon.cs"
$method = '    public override void BeginPlay()'
$field = "    [UProperty(13, BlueprintReadWrite = true)]`n    public partial int EditorEnergy { get; set; }`n`n"
[IO.File]::WriteAllText($beacon,[IO.File]::ReadAllText($beacon).Replace($method,$field+$method))
foreach ($command in 'compile','patch') {
    $module = "$game/Binaries/UnrealNet/Win64/Managed"
    if ($command -eq 'patch') { $module += '/Patch' }
    $dll = "$module/Orbit.Game.dll"
    $hash = (Get-FileHash -LiteralPath $dll).Hash
    try {
        & $cli $command $game
        throw "Unexpected success running $command with an unregistered Actor."
    } catch {
        if ($_.Exception.Message -notlike '*reflection types changed*') { throw }
    }
    if ((Get-FileHash -LiteralPath $dll).Hash -ne $hash) { throw "The $command failure modified $dll." }
}
Invoke-EditorTest 'Reload' @("-UnrealNetTestActor=$name",'-UnrealNetManagedSpawn')
Invoke-EditorTest 'SaveMap' '-UnrealNetPersistence=Create' $persistent
$assets = @("$game/Content/UnrealNet/Generated/CS_PersistentPickup.uasset",
    "$game/Content/UnrealNet/Generated/CS_PersistentPickup.json",
    "$game/Content/UnrealNet/Generated/Enums/UE_ELootTier.uasset",
    "$game/Content/UnrealNet/Generated/Structs/UE_FItemStack.uasset",
    "$game/Content/UnrealNet/Generated/Structs/UE_FInventoryState.uasset",
    "$game/Content/UnrealNet/Generated/Structs/UE_FLootPage.uasset")
$userAssets = @("$game/Content/UnrealNet/BP_PersistentPickup.uasset","$game/Content/UnrealNet/Tests/PersistenceMap.umap")
$original = (Get-FileHash -LiteralPath $userAssets).Hash
$stack = "$game/Content/UnrealNet/Generated/Structs/UE_FItemStack.uasset"
$oldStack = (Get-FileHash -LiteralPath $stack).Hash
$tier = "$game/Content/UnrealNet/Generated/Enums/UE_ELootTier.uasset"
$oldTier = (Get-FileHash -LiteralPath $tier).Hash

# Stage an incompatible candidate, then compile a compatible edit with the original level loaded.
# Both new fields sort before Ids, so a positional copy would corrupt existing overrides.
$source = "$game/Managed/APersistentPickup.cs"
$code = [IO.File]::ReadAllText($source)
$legacy = 'public int Legacy { get; set; }'
if (!$code.Contains($legacy)) { throw 'Missing the original FItemStack member.' }
$candidate = [guid]::NewGuid().ToString('N')
$caseCandidate = [guid]::NewGuid().ToString('N')
$epic = 'Epic = 42'
if (!$code.Contains($epic)) { throw 'Missing the original ELootTier.Epic entry.' }
$enumFlags = @()
try {
    [IO.File]::WriteAllText($source, $code.Replace($legacy, 'public float Legacy { get; set; }'))
    & $cli compile $game -Engine $Engine -Candidate $candidate
    [IO.File]::WriteAllText($source, $code.Replace($legacy, 'public int legacy { get; set; }'))
    & $cli compile $game -Engine $Engine -Candidate $caseCandidate
    # Stage valid C# assemblies so the editor must reject the published layout change itself.
    foreach ($edit in @{
        Delete = $code.Replace($epic, '').Replace('ELootTier.Epic', 'ELootTier.Rare')
        Rename = $code.Replace($epic, 'Heroic = 42').Replace('ELootTier.Epic', 'ELootTier.Heroic')
        Value = $code.Replace($epic, 'Epic = 43')
        Insert = $code.Replace($epic, 'Superior = 13, Epic = 42')
    }.GetEnumerator()) {
        $id = [guid]::NewGuid().ToString('N')
        [IO.File]::WriteAllText($source, $edit.Value)
        & $cli compile $game -Engine $Engine -Candidate $id
        $enumFlags += "-UnrealNetEnum$($edit.Key)=$id"
    }
} finally {
    [IO.File]::WriteAllText($source, $code)
}
$added = @'
public int Bonus { get; set; }

    [UProperty]
    public int[] History { get; set; } = [];
'@
# Keep the original package and GUIDs while changing the managed type, a nested member and a live array.
$next = $code.Replace($legacy, $added).Replace('FInventoryState', 'FStoredBag').Replace('PickupIds', 'PickupEntryIds')
$next = [regex]::Replace($next, '\bTier\b', 'ValueTier')
foreach ($rename in @{
    FInventoryState = 'public struct FStoredBag'
    Tier = 'public ELootTier ValueTier'
    PickupIds = 'public partial int[] PickupEntryIds'
}.GetEnumerator()) {
    if (!$next.Contains($rename.Value)) { throw "Missing rename target for $($rename.Key)." }
    $next = $next.Replace($rename.Value, ('[FormerlySerializedAs("{0}")] {1}' -f $rename.Key, $rename.Value))
}
# Exercise the new byte value in each PIE and packaged callback, then restore the original test state.
$beforeStack = '        FItemStack stack = Reward;'
$checkTier = @'
        var previousTier = PickupTier;
        var previousBag = StoredInventory;
        PickupTier = ELootTier.Mythic;
        StoredInventory = previousBag with { ValueTier = PickupTier };
        var tiers = CatalogByTierLive;
        if ((byte)PickupTier != 231 || StoredInventory.ValueTier != ELootTier.Mythic ||
            !tiers.TryAdd(ELootTier.Mythic, Reward) || !CatalogByTier.TryGetValue(ELootTier.Mythic, out var saved) ||
            !MatchesStack(saved, previous) || !tiers.Remove(ELootTier.Mythic))
        {
            return -99;
        }
        PickupTier = previousTier;
        StoredInventory = previousBag;
        FItemStack stack = Reward;
'@
if (!$next.Contains($beforeStack)) { throw 'Missing the pickup enum round-trip hook.' }
$next = $next.Replace($epic, 'Epic = 42, Mythic = 231').Replace($beforeStack, $checkTier)
[IO.File]::WriteAllText($source, $next)
$rollback = [guid]::NewGuid().ToString('N')
& $cli compile $game -Engine $Engine -Candidate $rollback
$description = "$game/Content/UnrealNet/Generated/CS_PersistentPickup.json"
if ((Get-Item -LiteralPath $description).IsReadOnly) { throw 'Expected a writable generated parent description.' }
try {
    $flags = @('-UnrealNetPersistence=Migrate',"-UnrealNetGuardCandidate=$candidate",
        "-UnrealNetCaseCandidate=$caseCandidate","-UnrealNetRollbackCandidate=$rollback") + $enumFlags
    Invoke-EditorTest 'MigrateMap' $flags $persistent
} finally {
    # The automation test restores the temporary flag itself. Also handle an interrupted editor process.
    $file = Get-Item -LiteralPath $description
    if ($file.IsReadOnly) { $file.IsReadOnly = $false }
}
if ((Get-FileHash -LiteralPath $stack).Hash -eq $oldStack) { throw 'The generated FItemStack was not updated.' }
if ((Get-FileHash -LiteralPath $tier).Hash -eq $oldTier) { throw 'The generated ELootTier was not updated.' }
if (Test-Path -LiteralPath "$game/Content/UnrealNet/Generated/Structs/UE_FStoredBag.uasset") {
    throw 'Renaming a managed struct created a duplicate asset.'
}
if (Compare-Object $original (Get-FileHash -LiteralPath $userAssets).Hash) { throw 'Migration rewrote the user Blueprint or map.' }
$assets += $userAssets
$before = (Get-FileHash -LiteralPath $assets).Hash
Invoke-EditorTest 'ReopenMap' '-UnrealNetPersistence=Reload' $persistent
Invoke-EditorTest 'SourceTools' '-UnrealNetSourceTools' 'UnrealNet.Editor.SourceTools'
Invoke-EditorTest 'Browser' @() 'UnrealNet.Editor.TypeBrowser'
if (Compare-Object $before (Get-FileHash -LiteralPath $assets).Hash) { throw 'Reopening modified saved assets.' }
if (Compare-Object $native (Get-FileHash -LiteralPath $files).Hash) { throw 'Native modules or header changed.' }
Write-Host "PASS: Dynamic classes, saved Blueprint inheritance, property migration and PIE reload without a native rebuild. Reports: $folder"

if ($VerifyShipping) {
    # Only instrument the disposable test project. Use the saved map as the packaged startup world.
    $ini = "$game/Config/DefaultEngine.ini"
    $map = '/Game/UnrealNet/Tests/PersistenceMap'
    $settings = [IO.File]::ReadAllText($ini).Replace('GameDefaultMap=/Engine/Maps/Entry',"GameDefaultMap=$map")
    [IO.File]::WriteAllText($ini,$settings)
    $body = @'
Granted = Grant();
        var csv = Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "..", "Persistence.csv");
        File.AppendAllText(csv, $"{Environment.ProcessId},{GameEntry.Revision},{Id},{GetClassPath()},{ActivationCount},{StackCount}," +
            $"{Granted},{LastReward},{ScoreTimesTwo},{LabelObserved},{ExchangeResult},{SignalCount},{SignalValue},{ShelfResult}," +
            $"{PropertyResult},{Reward.Count},{(byte)PickupTier},{Backpack.Length},{StackResult},{StackObserved}," +
            $"{InventoryResult},{StoredInventory.Current.Count},{InventoryObserved}," +
            $"{PageResult},{PageObserved},{CatalogAssets.Length},{CatalogSources.Count},{CatalogLinks.Count}\n");
'@
    [IO.File]::WriteAllText($source,[IO.File]::ReadAllText($source).Replace('Granted = Grant();',$body))
    & $cli build $game -Engine $Engine
    if ($MeasureActors) {
        Copy-Item -LiteralPath "$PSScriptRoot/Tools/Benchmarks/ActorBenchmark.cs" -Destination "$game/Managed"
        $hook = @'
Granted = Grant();
#if GAME_PATCH
        MeasureActors();
#endif
'@
        $format = @'
#if GAME_PATCH
        message = FormatExchangeMessage(label, count);
#else
        message = label + "|" + count;
#endif
'@
        $assignment = 'message = label + "|" + count;'
        $actorSource = [IO.File]::ReadAllText($source).Replace('Granted = Grant();',$hook)
        if (!$actorSource.Contains($assignment)) { throw 'Missing Exchange assignment in the test fixture.' }
        [IO.File]::WriteAllText($source,$actorSource.Replace($assignment,$format))
    }
    if ($MeasureContainers) {
        Copy-Item -LiteralPath "$PSScriptRoot/Tools/Benchmarks/ContainerBenchmark.cs" -Destination "$game/Managed/ContainerBenchmark.cs"
        $hook = @'
Granted = Grant();
#if GAME_PATCH
        MeasureContainers();
#endif
'@
        [IO.File]::WriteAllText($source,[IO.File]::ReadAllText($source).Replace('Granted = Grant();',$hook))
    }
    if ($operationSuites.Count) {
        Copy-Item -LiteralPath "$PSScriptRoot/Tools/Benchmarks/OperationTiming.cs" -Destination "$game/Managed"
    }
    foreach ($suite in $operationSuites.Keys) {
        $file = if ($suite -eq 'Elements') { 'ElementBenchmark.cs' } else { 'NestedBenchmark.cs' }
        $benchmark = [IO.File]::ReadAllText("$PSScriptRoot/Tools/Benchmarks/$file")
        [IO.File]::WriteAllText("$game/Managed/$file", $benchmark.Replace('FInventoryState', 'FStoredBag'))
        $hook = @"
Granted = Grant();
#if GAME_PATCH
        Measure${suite}();
#endif
"@
        [IO.File]::WriteAllText($source,[IO.File]::ReadAllText($source).Replace('Granted = Grant();',$hook))
    }
    & $cli verify $game
    $trace = "$game/out/Package/Windows/PlayLab/Binaries/Win64/Persistence.csv"
    $report = Get-Content -LiteralPath "$game/out/Verify.json" -Raw | ConvertFrom-Json
    $processId = $report.Steps[0].ProcessId
    $columns = @('Process','Version','Actor','Class','Activations','Stack','Granted','Recorded','ScoreTimesTwo',
        'Label','Exchange','SignalCount','SignalValue','ShelfResult','PropertyResult','RewardCount','PickupTier',
        'BackpackLength','StackResult','StackObserved','InventoryResult','InventoryCount','InventoryObserved',
        'PageResult','PageObserved','CatalogAssets','CatalogSources','CatalogLinks')
    $rows = @(Import-Csv -LiteralPath $trace -Header $columns |
        Where-Object Process -EQ $processId)
    $expected = @{
        '/Game/UnrealNet/Generated/CS_PersistentPickup.CS_PersistentPickup_C' = '12,13,14'
        '/Game/UnrealNet/BP_PersistentPickup.BP_PersistentPickup_C' = '38,39,40'
    }
    if ($rows.Count -ne 6 -or @($rows.Actor | Sort-Object -Unique).Count -ne 2) {
        throw "Unexpected number of callbacks or Actors. Inspect $trace."
    }
    foreach ($path in $expected.Keys) {
        $events = @($rows | Where-Object Class -CEQ $path)
        $child = $path.StartsWith('/Game/UnrealNet/BP_')
        $grants = if ($child) { '12,19,12' } else { '7,14,7' }
        $recordings = if ($child) { '112,219,112' } else { '0,0,0' }
        $scores = if ($child) { '11,21,11' } else { '10,20,10' }
        $labels = if ($child) { '1009,2009,1009' } else { '0,0,0' }
        $signalCounts = if ($child) { '1,2,3' } else { '0,0,0' }
        $signalValues = if ($child) { '1042,2042,1042' } else { '0,0,0' }
        $rewards = if ($child) { '38,40,41' } else { '12,14,15' }
        $stackResults = if ($child) { '1038,2040,1041' } else { '1012,2014,1015' }
        $stackEvents = if ($child) { '138,240,141' } else { '0,0,0' }
        $state = if ($child) { '138,140,141' } else { '112,114,115' }
        $inventoryEvents = if ($child) { '1138,2140,1141' } else { '0,0,0' }
        $first = if ($child) { '238,240,241' } else { '212,214,215' }
        $pageEvents = if ($child) { '1238,2240,1241' } else { '0,0,0' }
        if ($events.Count -ne 3 -or @($events.Actor | Sort-Object -Unique).Count -ne 1 -or
            ($events.Granted -join ',') -ne $grants -or ($events.Recorded -join ',') -ne $recordings -or
            ($events.ScoreTimesTwo -join ',') -ne $scores -or ($events.Label -join ',') -ne $labels -or
            ($events.Exchange -join ',') -ne '7,14,7' -or ($events.ShelfResult -join ',') -ne '43,44,43' -or
            ($events.SignalCount -join ',') -ne $signalCounts -or ($events.SignalValue -join ',') -ne $signalValues -or
            ($events.PropertyResult -join ',') -ne $rewards -or ($events.RewardCount -join ',') -ne $rewards -or
            ($events.PickupTier -join ',') -ne '7,42,7' -or ($events.BackpackLength -join ',') -ne '3,2,3' -or
            ($events.StackResult -join ',') -ne $stackResults -or ($events.StackObserved -join ',') -ne $stackEvents -or
            ($events.InventoryResult -join ',') -ne $state -or ($events.InventoryCount -join ',') -ne $state -or
            ($events.InventoryObserved -join ',') -ne $inventoryEvents -or
            ($events.PageResult -join ',') -ne $first -or ($events.PageObserved -join ',') -ne $pageEvents -or
            ($events.CatalogAssets -join ',') -ne '2,0,2' -or ($events.CatalogSources -join ',') -ne '2,0,2' -or
            ($events.CatalogLinks -join ',') -ne '2,0,2' -or
            ($events.Version -join ',') -ne '1,2,1' -or ($events.Stack -join ',') -ne '12,12,12' -or
            ($events.Activations -join ',') -ne $expected[$path]) {
            throw "Unexpected packaged behavior for $path. Inspect $trace."
        }
    }
    $rows | ConvertTo-Json | Set-Content -LiteralPath "$folder/Shipping.json" -Encoding utf8NoBOM
    if ($MeasureActors) {
        $metrics = "$game/out/Package/Windows/PlayLab/Binaries/Win64/Actors-$processId.csv"
        $samples = @(Import-Csv -LiteralPath $metrics)
        $properties = @('IntRead','IntWrite','IntIncrement','FourReads','VectorRead','VectorWrite','StringRead','StringWrite')
        $functions = @('AdjustReward','ScaleScore','GetOffset','ExchangeDirect','Exchange','ExchangeChanging',
            'ExchangeCached','ExchangeCachedChanging','OnReward')
        if ($samples.Count -ne (2 * ($properties.Count + $functions.Count) * 9) -or
            @($samples | Where-Object Process -ne $processId).Count) {
            throw "Unexpected Actor samples in $metrics."
        }
        $summary = foreach ($actor in 'Parent','Child') {
            foreach ($case in ($properties + $functions)) {
                $iterations = if ($case -in $properties) { 4096 } else { 512 }
                $group = @($samples | Where-Object {
                    $_.Actor -eq $actor -and $_.Scenario -eq $case -and [int]$_.Operations -eq $iterations -and
                    [double]$_.NanosecondsPerOp -gt 0 -and [double]$_.ManagedBytesPerOp -ge 0
                })
                if (($group.Round | Sort-Object) -join ',' -ne '1,2,3,4,5,6,7,8,9') {
                    throw "Missing or invalid Actor samples for $actor $case."
                }
                $bytes = @($group | ForEach-Object { [double]$_.ManagedBytesPerOp } | Sort-Object)[4]
                if ($case -in 'ScaleScore','GetOffset','ExchangeCached' -and $bytes -ne 0) {
                    throw "Expected no steady-state frame allocations for $actor $case. Measured $bytes B/op."
                }
                if ($case -eq 'ExchangeDirect') {
                    $messageBytes = $bytes
                } elseif ($case -in 'Exchange','ExchangeChanging','ExchangeCachedChanging' -and $bytes -ne $messageBytes) {
                    throw "Extra string allocations for $actor $case. Measured $bytes B/op, direct call $messageBytes B/op."
                }
                [pscustomobject]@{
                    Actor = $actor
                    Scenario = $case
                    MedianNs = @($group | ForEach-Object { [double]$_.NanosecondsPerOp } | Sort-Object)[4]
                    ManagedBytes = $bytes
                }
            }
        }
        Copy-Item -LiteralPath $metrics -Destination "$folder/Actors.csv"
        $summary | ConvertTo-Json | Set-Content -LiteralPath "$folder/Actors.json" -Encoding utf8NoBOM
        $summary | Format-Table -AutoSize | Out-Host
    }
    foreach ($suite in $operationSuites.Keys) {
        $metrics = "$game/out/Package/Windows/PlayLab/Binaries/Win64/$suite-$processId.csv"
        $samples = @(Import-Csv -LiteralPath $metrics)
        $cases = $operationSuites[$suite]
        if ($samples.Count -ne (3 * $cases.Count * 4 * 2 * 9) -or @($samples | Where-Object Process -ne $processId).Count) {
            throw "Incomplete $suite benchmark in $metrics."
        }
        $summary = foreach ($size in 1,64,256) {
            foreach ($container in $cases) {
                foreach ($operation in 'Read','Update','Add','Remove') {
                    $case = "$container$operation"
                    $values = foreach ($mode in 'Snapshot','Live') {
                        $group = @($samples | Where-Object {
                            [int]$_.Count -eq $size -and $_.Scenario -eq $case -and $_.Mode -eq $mode
                        })
                        if ($group.Count -ne 9 -or (($group.Round | Sort-Object) -join ',') -ne '1,2,3,4,5,6,7,8,9') {
                            throw "Missing rounds for $size $case $mode."
                        }
                        [pscustomobject]@{
                            Time = @($group | ForEach-Object { [double]$_.MicrosecondsPerOp } | Sort-Object)[4]
                            Bytes = @($group | ForEach-Object { [double]$_.ManagedBytesPerOp } | Sort-Object)[4]
                        }
                    }
                    # A returned FItemStack owns its decoded string and int array. The other Live paths need neither.
                    if ($case -notin 'MapRead','ArrayRead' -and $values[1].Bytes -ne 0) {
                        throw "Unexpected Live allocation in $suite $case ($size items): $($values[1].Bytes) B/op. Check the binding and codec versions."
                    }
                    [pscustomobject]@{
                        Scenario = $case
                        Items = $size
                        SnapshotUs = $values[0].Time
                        LiveUs = $values[1].Time
                        Speedup = [Math]::Round($values[0].Time / $values[1].Time, 2)
                        SnapshotBytes = $values[0].Bytes
                        LiveBytes = $values[1].Bytes
                    }
                }
            }
        }
        Copy-Item -LiteralPath $metrics -Destination "$folder/$suite.csv"
        $summary | ConvertTo-Json | Set-Content -LiteralPath "$folder/$suite.json" -Encoding utf8NoBOM
        $summary | Format-Table -AutoSize | Out-Host
    }
    if ($MeasureContainers) {
        $metrics = "$game/out/Package/Windows/PlayLab/Binaries/Win64/Containers-$processId.csv"
        $samples = @(Import-Csv -LiteralPath $metrics)
        if ($samples.Count -ne 108 -or @($samples | Where-Object Process -ne $processId).Count) {
            throw "Incomplete container results in $metrics."
        }
        $summary = foreach ($size in 1,64,256) {
            foreach ($scenario in 'MapRead','MapWrite','PageRead','PageWrite') {
                $group = @($samples | Where-Object { [int]$_.Count -eq $size -and $_.Scenario -eq $scenario })
                if ($group.Count -ne 9 -or (($group.Round | Sort-Object) -join ',') -ne '1,2,3,4,5,6,7,8,9') {
                    throw "Missing rounds for $size $scenario."
                }
                [pscustomobject]@{
                    Scenario = $scenario
                    Items = $size
                    MedianUs = @($group | ForEach-Object { [double]$_.MicrosecondsPerOp } | Sort-Object)[4]
                    ManagedBytes = @($group | ForEach-Object { [double]$_.ManagedBytesPerOp } | Sort-Object)[4]
                }
            }
        }
        Copy-Item -LiteralPath $metrics -Destination "$folder/Containers.csv"
        $summary | ConvertTo-Json | Set-Content -LiteralPath "$folder/Containers.json" -Encoding utf8NoBOM
        $summary | Format-Table -AutoSize | Out-Host
    }
    Write-Host "PASS: Saved parent, derived Blueprint, UFunctions and event overrides in Shipping, V1 -> V2 -> V1. $folder/Shipping.json"
}
