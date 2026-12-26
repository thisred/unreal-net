#requires -Version 7.2
# Run after compiling CropoutManaged with the SDK under test. All changes, including
# both instrumented game assemblies, belong to a disposable copy of the game.
[CmdletBinding()]
param(
    [string] $Project = "$PSScriptRoot/../../../CropoutManaged",
    [string] $Engine = "$HOME/Epic Games/UE_5.9",
    [switch] $KeepProject
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$source = (Get-Item -LiteralPath $Project).FullName
$editor = (Get-Item -LiteralPath "$Engine/Engine/Binaries/Win64/UnrealEditor.exe").FullName
$out = [IO.Directory]::CreateDirectory([IO.Path]::GetFullPath("$PSScriptRoot/../../out")).FullName
if ((Get-Item -LiteralPath $out).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked output: $out" }
$work = Join-Path $out ("TickReload-" + [guid]::NewGuid().ToString("N").Substring(0,10))
$game = Join-Path $work 'CropoutManaged'
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$null = New-Item -ItemType Directory -Path "$game/Managed","$work/User/Saved","$game/Plugins/OrbitBridge"
Write-Host "Tick reload probe: $work"
foreach ($relative in 'CropoutManaged.uproject','Config','Content','Binaries/Win64','Binaries/UnrealNet/Win64/DotNet',
    'Intermediate/UnrealNet/References','Plugins/IslandGenerator','Plugins/IconBaker',
    'Plugins/OrbitBridge/OrbitBridge.uplugin','Plugins/OrbitBridge/Binaries/Win64') {
    $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName("$game/$relative"))
    Copy-Item -LiteralPath "$source/$relative" -Destination "$game/$relative" -Recurse
}
$null = [IO.Directory]::CreateDirectory("$managed/Patch")
foreach ($item in Get-ChildItem -LiteralPath "$source/Binaries/UnrealNet/Win64/Managed" -File) {
    if ($item.Name -ne 'Orbit.Game.dll') { Copy-Item -LiteralPath $item.FullName -Destination $managed }
}
foreach ($item in Get-ChildItem -LiteralPath "$source/Managed" -File) {
    if ($item.Extension -in '.cs','.csproj') { Copy-Item -LiteralPath $item.FullName -Destination "$game/Managed" }
}

# Neither fixture changes the reflected surface. The existing native plugin stays
# untouched. A rejected DLL tests that the original suspended instance stays idle.
@'
namespace CropoutManaged;

internal static class TickProof
{
    internal static string PathFor(string name) =>
        Path.Combine(Environment.GetEnvironmentVariable("UNREALNET_TICK_PROOF")!, name);
    internal static void Mark(string name, Orbit.Bindings.ActorId id) => File.WriteAllText(PathFor(name), id.ToString());
}

public sealed partial class ACropGameMode
{
    private bool _tickProofRan;
#if GAME_PATCH
    public override void OnReload()
    {
        if (File.Exists(TickProof.PathFor("reject"))) throw new InvalidOperationException("tick-probe-rejection");
    }
    public override void Tick(float seconds)
    {
        if (!_tickProofRan) TickProof.Mark("mode-fixed", Id);
        _tickProofRan = true;
    }
#else
    private bool _tickProofRestored;
    public override void OnReload() => _tickProofRestored = true;
    public override void Tick(float seconds)
    {
        if (!_tickProofRestored)
        {
            TickProof.Mark(_tickProofRan ? "unexpected-retry" : "mode-failed", Id);
            _tickProofRan = true;
            throw new InvalidOperationException("tick-probe-failure");
        }
        if (!_tickProofRan) TickProof.Mark("mode-restored", Id);
        _tickProofRan = true;
    }
#endif
}

public sealed partial class ACropPlayer
{
    public override void BeginPlay() => TickProof.Mark("player-start", Id);
#if GAME_PATCH
    private bool _tickProofRan;
    public override void Tick(float seconds)
    {
        if (!_tickProofRan) TickProof.Mark("player-fixed", Id);
        _tickProofRan = true;
    }
#else
    public override void OnReload() => TickProof.Mark("player-restored", Id);
#endif
}

// Exercise a generated component as well as the owner's plain bridge.
public sealed partial class UCropDepositComponent
{
#if GAME_PATCH
    private bool _tickProofRan;
    public override void Tick(float seconds)
    {
        if (_tickProofRan) return;
        _tickProofRan = true;
        if (!File.Exists(TickProof.PathFor("deposit-fixed"))) TickProof.Mark("deposit-fixed", Owner.Id);
    }
#endif
}
'@ | Set-Content -LiteralPath "$game/Managed/TickProof.cs" -Encoding utf8NoBOM
foreach ($version in 1,2) {
    $build = "$game/Intermediate/TickBuild$version"
    & dotnet build "$game/Managed/CropoutManaged.csproj" -c Release "-p:PatchVersion=$version" --artifacts-path $build --nologo -v:q
    if ($LASTEXITCODE) { throw "Probe V$version failed to compile." }
    $dest = if ($version -eq 1) { $managed } else { "$managed/Patch" }
    Copy-Item -LiteralPath "$build/bin/CropoutManaged/release/Orbit.Game.dll" -Destination $dest
}

$start = [Diagnostics.ProcessStartInfo]::new($editor)
$start.UseShellExecute = $false
$start.WindowStyle = 'Hidden'
$start.WorkingDirectory = $game
$start.Environment['UNREALNET_HOTFIX'] = '1'
$start.Environment['UNREALNET_VERIFY_UNLOAD'] = '1'
$start.Environment['UNREALNET_TICK_PROOF'] = $work
foreach ($arg in "$game/CropoutManaged.uproject",'/Game/Village','-game','-RenderOffscreen','-windowed','-ForceRes',
    '-ResX=1024','-ResY=640','-unattended','-nop4','-NoLiveCoding','-NoAutoSave','-NoSplash','-NonRealtimeAudio',
    '-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False',
    '-NoVSync','-seconds=40',"-UserDir=$work/User","-abslog=$work/Tick.log",'-EnablePlugins=PythonScriptPlugin',
    "-ExecutePythonScript=$PSScriptRoot/TickReload.py") { $start.ArgumentList.Add($arg) }
$proc = [Diagnostics.Process]::Start($start)
if (!$proc.WaitForExit(180000)) { throw "Timeout in Tick reload process $($proc.Id). See $work/Tick.log" }
$trace = @(Select-String -LiteralPath "$work/Tick.log" -Pattern 'TICK_PROBE|: Error:|Fatal error')
$trace | ForEach-Object { $_.Line }
$unexpected = @($trace | Where-Object { $_.Line -match ': Error:' -and $_.Line -notmatch 'tick-probe-failure|stopped ticking' })
if ($proc.ExitCode -or !($trace -match 'TICK_PROBE PASS') -or
    !($trace -match 'tick-probe-failure') -or ($trace -match 'TICK_PROBE FAIL|Fatal error') -or $unexpected.Count) {
    throw "Tick reload test failed. See $work/Tick.log"
}
if (!$KeepProject) {
    $dir = Get-Item -LiteralPath $game
    if ($dir.Parent.Parent.FullName -cne $out -or $dir.Parent.Name -cnotmatch '^TickReload-[0-9a-f]{10}$' -or
        $dir.Name -cne 'CropoutManaged' -or (($dir.Attributes -bor $dir.Parent.Attributes) -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Refusing to clean unexpected fixture $game."
    }
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
Write-Host "PASS Tick recovery and DLL unload in PID $($proc.Id). Logs: $work"
