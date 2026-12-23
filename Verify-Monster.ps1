#requires -Version 7.2
[CmdletBinding()]
param([string] $Package = "$PSScriptRoot\out\Package\Windows")

$ErrorActionPreference = 'Stop'
$Package = [IO.Path]::GetFullPath($Package)
$run = "$PSScriptRoot\out\Monster-$([guid]::NewGuid().ToString('N').Substring(0, 10))"
$game = "$run\Windows"
$bin = "$game\Orbit\Binaries\Win64"
$exe = "$bin\Orbit-Win64-Shipping.exe"
$evidence = "$run\Evidence"

function Get-MonsterManifest([string] $Root) {
    $player = "$Root\Orbit\Binaries\Win64"
    $files = @("$player\Orbit-Win64-Shipping.exe", "$player\Managed\Orbit.Game.dll",
        "$player\Managed\Orbit.Host.dll",
        "$player\Managed\Orbit.Bindings.dll", "$player\Managed\Orbit.Contracts.dll")
    $files += (Get-ChildItem -LiteralPath "$Root\Orbit\Content\Paks" -File -Recurse).FullName
    foreach ($file in $files | Sort-Object) {
        "$((Get-FileHash -LiteralPath $file).Hash)  $([IO.Path]::GetRelativePath($Root, $file))"
    }
}

function Assert-MonsterFrames($Rows, [int] $GamePid) {
    if ($Rows.Count -ne 23) { throw "Expected 23 monster samples, got $($Rows.Count)." }
    $totalDamage = 0, 7, 7, 21, 21, 28, 28, 28
    $reloads = 0, 0, 1, 1, 2, 2, 2, 2
    $identity = @{}
    $ticks = @{}
    $lastFrame = -1
    foreach ($step in 0..7) {
        $group = @($Rows | Where-Object Step -CEQ "$step")
        $expected = if ($step -eq 7) { 'Placed,Managed' } else { 'Placed,Managed,UE' }
        if (($group.Source -join ',') -cne $expected -or [long]$group[0].Frame -le $lastFrame) {
            throw "Expected $expected in a new frame at step $step."
        }
        $lastFrame = [long]$group[0].Frame
        $visible = [int]($step -in 0, 6, 7)
        foreach ($row in $group) {
            $source = $row.Source
            $key = "$($row.ActorId)/$($row.Serial)"
            if ($step -eq 0) {
                if ($key -notmatch '^[1-9]\d*/[1-9]\d*$' -or $identity.ContainsValue($key)) { throw "Invalid actor $key." }
                $identity[$source] = $key
                $ticks[$source] = 0
            }
            $class = if ($source -eq 'Managed') { '/Script/OrbitBridge.Monster' } else { '/Game/Orbit/Blueprints/BP_Monster.BP_Monster_C' }
            $max = if ($source -eq 'Managed') { 100 } else { 180 }
            $health = $max - $totalDamage[$step]
            $result = if ($step -in 1, 3, 5) { $health } else { -1 }
            if ($row.Pid -cne "$GamePid" -or $row.Map -cne 'MonsterLab' -or $row.Frame -cne "$lastFrame" -or
                $row.Widgets -cne "$visible" -or $row.Mounted -cne "$visible" -or $row.PanelId -cne $group[0].PanelId -or
                ($visible -eq 0 -and $row.PanelId -cne '0') -or ($visible -eq 1 -and [int]$row.PanelId -le 0)) {
                throw "Step $step expected $visible bound panel(s) in MonsterLab, PID $GamePid."
            }
            if ($identity[$source] -cne $key -or $row.Class -cne $class -or $row.MaxHealth -cne "$max" -or
                $row.Begins -cne '1' -or $row.Reloads -cne "$($reloads[$step])" -or [int]$row.Ticks -le $ticks[$source] -or
                $row.HitResult -cne "$result" -or $row.Health -cne "$health") {
                throw "Step $step $source expected the same $class, advancing ticks, HP $health/$max, Hit $result and $($reloads[$step]) reloads. Got $row"
            }
            $ticks[$source] = [int]$row.Ticks
        }
    }
    if ($Rows[0].PanelId -eq $Rows[-1].PanelId -or $Rows[-1].PanelId -ne $Rows[-3].PanelId) {
        throw 'Expected a new persistent panel after the two swaps.'
    }
}

function Assert-MonsterEvents($Events) {
    $owners = @($Events | Group-Object Actor)
    if ($owners.Count -ne 3) { throw 'Expected three managed monster instances.' }
    if ((($Events | Where-Object Event -CEQ 'BeginPlay').Health | Sort-Object) -join ',' -cne '100,180,180') {
        throw 'Expected one native and two Blueprint health defaults at BeginPlay.'
    }
    foreach ($owner in $owners) {
        $calls = $owner.Group
        $max = [int]$calls[0].Health
        if (($calls.Event -join ',') -cnotin 'BeginPlay,Reload,Reload', 'BeginPlay,Reload,Reload,EndPlay' -or
            ($calls[0..2].Version -join ',') -cne '1,2,1' -or ($calls[0..2].Reloads -join ',') -cne '0,1,2' -or
            $max -notin 100,180 -or $calls[1].Health -ne "$($max - 7)" -or $calls[2].Health -ne "$($max - 21)" -or
            [int]$calls[2].Ticks -le [int]$calls[1].Ticks -or $calls.Begins -cne '1') {
            throw "Incorrect monster lifecycle or state for $($owner.Name)."
        }
        if ($calls.Count -eq 4 -and ($calls[3].Version -ne '1' -or $calls[3].Reloads -ne '2' -or
            ($calls[3].Health -ne "$($max - 28)" -and !($max -eq 180 -and $calls[3].Health -eq '151')))) {
            throw "Unexpected final state for $($owner.Name)."
        }
    }
    $destroyed = @($Events | Where-Object { $_.Event -ceq 'EndPlay' -and $_.Health -ceq '151' })
    if ($destroyed.Count -ne 1) { throw 'The UE-spawned monster must receive EndPlay exactly once.' }
}

function Write-MonsterReport([string] $Directory) {
    $report = Get-Content -LiteralPath "$Directory\results.json" -Raw | ConvertFrom-Json
    $data = $report | ConvertTo-Json -Depth 6 -Compress -EscapeHandling EscapeHtml
    $template = @'
<!doctype html>
<html lang="zh-CN">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MonsterLab · UE 脚本热更实测</title>
<style>
*{box-sizing:border-box}body{background:#07121f;color:#eaf4ff;margin:0 auto;padding:28px 18px 46px;max-width:1100px;font:15px/1.6 "Segoe UI","Microsoft YaHei",sans-serif}
header,nav{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
header{font-size:13px;letter-spacing:1px;color:#75e8d9;font-weight:700}h1{margin:14px 0 2px;font-size:clamp(23px,3vw,34px)}
p{margin:5px 0 16px;color:#bed6e8}a{color:#8ceee0;text-underline-offset:4px}
figure{margin:0}img{display:block;border-radius:10px;width:100%;border:1px solid #29445c;aspect-ratio:16/9}
nav{justify-content:start;margin:12px 0 8px}button{font:inherit;padding:7px 13px;border:1px solid #34516c;border-radius:7px;background:#102538;color:inherit;cursor:pointer}
button:hover,button[aria-pressed=true]{background:#67efdc;color:#07121f}
article{overflow:auto}table{width:100%;border-collapse:collapse;text-align:left;white-space:nowrap;font-variant-numeric:tabular-nums}
th,td{padding:9px 12px;border-bottom:1px solid #28425d}th{color:#a8bed1;font-size:13px}tr.active{background:#163c47}
small{display:block;color:#aac5d8}strong{color:#75e8d9}footer{margin-top:22px}
</style>
<header><span>ORBIT　/　MONSTER LAB</span><span id="proof"></span></header>
<h1>关掉界面，怪物继续运行和热更</h1>
<p>只带 V1 启动。关闭 UI 并调用 Hit(7) 后，现场编译并载入 V2。第二次攻击扣 14，切回 V1 后第三次攻击又扣 7。两次换版都保留了血量和 Tick 计数。</p>
<figure><img id="preview" alt=""><nav id="photos" aria-label="实测截图"></nav></figure>
<p>表格高亮与截图对应的采样。场景中的两只怪物来自同一份蓝图，C# 直接创建的原生怪物没有网格。</p>
<article><table><thead><tr><th>步骤</th><th>版本</th><th>顶层控件</th><th>关卡预放</th><th>C# 创建</th><th>UE 动态创建</th></tr></thead><tbody id="samples"></tbody></table></article>
<p>每格显示剩余血量与 Tick。界面重建后，测试对 UE 动态创建的怪物额外造成 1 点伤害，再将它销毁。该实例以 151 点血量执行了一次 EndPlay，另外两个实例继续运行。</p>
<footer><a href="frames.csv">原生读数</a>　<a href="monsters.csv">C# 生命周期</a>　<a href="unloads.csv">旧版回收</a>　<a href="results.json">完整结果</a></footer>
<script>
const report=__MONSTER_DATA__, el=id=>document.getElementById(id);
el("proof").textContent="Win64 Shipping　PID "+report.Pid+"　旧版回收 "+report.Unloads.at(-1).Collected+" / 2";
const stages=["界面已挂载","关闭后攻击","切换至 V2","再次攻击","恢复 V1","第三次攻击","重建界面","销毁后"];
const rows=stages.map((label,i)=>{
 const group=report.Frames.filter(f=>+f.Step===i), row=el("samples").insertRow();
 row.insertCell().textContent=label;row.insertCell().textContent="V"+(i===2||i===3?2:1);
 row.insertCell().textContent=group[0].Widgets;
 for(const name of ["Placed","Managed","UE"]){
  const f=group.find(sample=>sample.Source===name), cell=row.insertCell();
  if(!f){cell.textContent="已销毁";continue}
  const hp=document.createElement("strong"), ticks=document.createElement("small");
  hp.textContent=f.Health+" / "+f.MaxHealth;ticks.textContent="Tick "+f.Ticks;
  cell.append(hp,ticks);cell.title="Actor "+f.ActorId+"/"+f.Serial+" · BeginPlay "+f.Begins+" · Reload "+f.Reloads;
 }
 return row;
});
for(const [i,file,label] of [[0,"mounted","初始界面"],[3,"world","无 UI · V2"],[6,"reopened","重建界面"]]){
 const button=document.createElement("button");button.textContent=label;el("photos").append(button);
 button.onclick=()=>{
  el("preview").src=file+".png";el("preview").alt=label;
  for(const b of el("photos").children)b.setAttribute("aria-pressed",String(b===button));
  rows.forEach((row,j)=>row.classList.toggle("active",j===i));
 };
}
el("photos").children[1].click();
</script>
</html>
'@
    $template.Replace('__MONSTER_DATA__', $data) | Set-Content -LiteralPath "$Directory\report.html" -Encoding utf8NoBOM
}

if (!(Test-Path -LiteralPath "$Package\Orbit\Binaries\Win64\Managed\Orbit.Game.dll")) {
    throw 'Run Build.ps1 to package the game first.'
}
New-Item -ItemType Directory -Path $evidence | Out-Null
Write-Host "Evidence: $evidence"
$before = @(Get-MonsterManifest $Package)
$before | Set-Content -LiteralPath "$evidence\before.sha256"
& {
    $PSNativeCommandUseErrorActionPreference = $false
    & robocopy.exe $Package $game /E /XD Saved Patch /NFL /NDL /NJH /NJS /NP /R:1 /W:1
    if ($LASTEXITCODE -ge 8) { throw "Robocopy failed with code $LASTEXITCODE." }
}
if (Compare-Object $before @(Get-MonsterManifest $game)) { throw 'The isolated package differs from the supplied build.' }
$v1 = (Get-FileHash "$bin\Managed\Orbit.Game.dll").Hash
$patch = "$bin\Managed\Patch\Orbit.Game.dll"
if (Test-Path -LiteralPath $patch) { throw 'The isolated package must start with V1 only.' }

$oldProbe = $env:ORBIT_PROBE
$oldMonsterProbe = $env:ORBIT_MONSTER_PROBE
try {
    $env:ORBIT_PROBE = $null
    $env:ORBIT_MONSTER_PROBE = $evidence
    $process = Start-Process -FilePath $exe -WorkingDirectory $bin -PassThru -WindowStyle Hidden -ArgumentList @(
        '/Game/Orbit/Maps/MonsterLab', '-windowed', '-ResX=1280', '-ResY=720', '-NoSplash',
        '-unattended', '-nosound', '-NoScreenMessages')
} finally {
    $env:ORBIT_PROBE = $oldProbe
    $env:ORBIT_MONSTER_PROBE = $oldMonsterProbe
}
try {
    $gamePid = $process.Id
    $started = $process.StartTime.ToUniversalTime()
    $deadline = [datetime]::UtcNow.AddSeconds(90)
    while (!(Test-Path -LiteralPath "$evidence\v1-hit.txt")) {
        if ($process.HasExited -or [datetime]::UtcNow -ge $deadline) {
            if (Test-Path "$evidence\error.txt") { throw (Get-Content "$evidence\error.txt" -Raw) }
            throw "Did not reach the first hit without UI. See $evidence."
        }
        Start-Sleep -Milliseconds 50
    }
    $first = @(Import-Csv -LiteralPath "$evidence\frames.csv" | Where-Object Step -CEQ '1')
    if ($first.Count -ne 3 -or $first.Widgets -cne '0' -or $first.Mounted -cne '0' -or
        $first.Pid -cne "$gamePid" -or $process.HasExited -or (Test-Path -LiteralPath $patch)) {
        throw 'Expected V1 to be running with the UI closed and no patch installed.'
    }
    $compileStart = [datetime]::UtcNow
    & "$PSScriptRoot\Build-Patch.ps1" -Destination "$bin\Managed" -Artifacts "$run\NewBuild" *> "$evidence\patch-build.log"
    $compileEnd = [datetime]::UtcNow
    $v2 = (Get-FileHash $patch).Hash
    if ($v1 -eq $v2 -or $process.HasExited -or $compileStart -le $started) { throw 'Expected a new patch while V1 is running.' }
    $v2 | Set-Content -LiteralPath "$evidence\patch.ready"
    if (!$process.WaitForExit(90000) -or $process.ExitCode -ne 0) { throw 'Monster probe did not exit cleanly.' }
} finally {
    if (!$process.HasExited) {
        $null = $process.CloseMainWindow()
        if (!$process.WaitForExit(6000)) { $process.Kill() }
    }
    $process.Dispose()
}
foreach ($log in 'error.txt', 'script-errors.txt') {
    if (Test-Path -LiteralPath "$evidence\$log") { throw (Get-Content -Raw -LiteralPath "$evidence\$log") }
}
$frames = @(Import-Csv -LiteralPath "$evidence\frames.csv")
$events = @(Import-Csv -LiteralPath "$evidence\monsters.csv")
$unloads = @(Import-Csv -LiteralPath "$evidence\unloads.csv" -Header 'Switches', 'Collected')
$runtime = ConvertFrom-StringData (Get-Content -Raw -LiteralPath "$evidence\runtime.txt")
if ($runtime.pid -cne "$gamePid" -or $runtime.rid -cne 'win-x64' -or $runtime.framework -notmatch '^\.NET 11\.') {
    throw 'Expected .NET 11 inside the same Win64 UE game process.'
}
Assert-MonsterFrames $frames $gamePid
Assert-MonsterEvents $events
foreach ($photo in 'mounted.png', 'world.png', 'reopened.png') {
    if ((Get-Item -LiteralPath "$evidence\$photo").Length -lt 1024) { throw "Incomplete screenshot $photo" }
}
if (($unloads.Switches -join ',') -cne '1,2' -or ($unloads.Collected -join ',') -cne '1,2') {
    throw 'Expected both retired assembly contexts to be collected.'
}
$after = @(Get-MonsterManifest $game)
$after | Set-Content -LiteralPath "$evidence\after.sha256"
if ((Compare-Object $before $after) -or (Compare-Object $before @(Get-MonsterManifest $Package))) {
    throw 'The executable, game modules or cooked assets changed.'
}
[ordered]@{
    Passed = $true
    Pid = $gamePid
    StartedUtc = $started
    CompileStartUtc = $compileStart
    CompileEndUtc = $compileEnd
    V1 = $v1
    V2 = $v2
    Runtime = $runtime
    StableFiles = $before.Count
    Frames = $frames
    Events = $events
    Unloads = $unloads
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$evidence\results.json"
Write-MonsterReport $evidence
$evidence | Set-Content -LiteralPath "$PSScriptRoot\out\MonsterRun.path"
Write-Host "PASS  3 monsters, 5 steps without UI, V1 -> V2 -> V1, 2 contexts collected, rebuilt panel and explicit EndPlay. $evidence"
