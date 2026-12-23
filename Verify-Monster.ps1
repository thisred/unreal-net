#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Package = "$PSScriptRoot\out\Package\Windows",
    [switch] $TestCallFailure
)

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
    # Each path begins with the initial health and records both reloads before the next attack.
    $paths = [Collections.Generic.List[string]]@('100,93,79', '180,173,159', '180,173,159', '100,83,76', '180,148,141')
    if ($owners.Count -ne $paths.Count) { throw 'Expected three main monsters and two event probes.' }
    foreach ($owner in $owners) {
        $calls = $owner.Group
        if (($calls.Event -join ',') -cnotin 'BeginPlay,Reload,Reload', 'BeginPlay,Reload,Reload,EndPlay' -or
            ($calls[0..2].Version -join ',') -cne '1,2,1' -or ($calls[0..2].Reloads -join ',') -cne '0,1,2' -or
            [int]$calls[2].Ticks -le [int]$calls[1].Ticks -or $calls.Begins -cne '1') {
            throw "Incorrect monster lifecycle or state for $($owner.Name)."
        }
        $path = $calls[0..2].Health -join ','
        if (!$paths.Remove($path)) { throw "Unexpected health at BeginPlay and reloads for $($owner.Name) ($path)." }
        $final = switch ($path) {
            '100,93,79'   { '72' }
            '180,173,159' { '152', '151' }
            '100,83,76'   { '83' }
            '180,148,141' { '148' }
        }
        if ($calls.Count -eq 4 -and ($calls[3].Version -ne '1' -or $calls[3].Reloads -ne '2' -or
            $calls[3].Health -cnotin $final)) {
            throw "Unexpected final state for $($owner.Name)."
        }
    }
    $destroyed = @($Events | Where-Object { $_.Event -ceq 'EndPlay' -and $_.Health -ceq '151' })
    if ($destroyed.Count -ne 1) { throw 'The UE-spawned monster must receive EndPlay exactly once.' }
}

function Assert-MonsterWorldTime($Samples, $Canceled, $Events, $Frames) {
    $frame = @{}
    foreach ($row in $Frames) { $frame[[int]$row.Step] = [uint64]$row.Frame }
    $thread = $Samples[0].Thread
    $reloads = @($Events | Where-Object Event -CEQ 'Reload')
    if ($Samples.Count -ne $reloads.Count -or [int]$thread -le 0) { throw 'Expected one time sample per reloaded monster.' }
    foreach ($event in $reloads) {
        $step = if ($event.Version -ceq '2') { 2 } else { 4 }
        $rows = @($Samples | Where-Object { $_.Actor -ceq $event.Actor -and $_.Version -ceq $event.Version })
        if ($rows.Count -ne 1) { throw "Missing or duplicate time sample for $event." }
        $row = $rows[0]
        if ($row.Outcome -cne 'Completed' -or $row.Thread -cne $thread -or [int]$row.Worker -le 0 -or
            $row.Worker -ceq $thread -or $row.Guarded -cne 'True' -or $row.Resumed -cne $thread) {
            throw "Expected a guarded worker read followed by a successful game thread read. $row"
        }
        $before = [double]::Parse($row.Before, [Globalization.CultureInfo]::InvariantCulture)
        $after = [double]::Parse($row.After, [Globalization.CultureInfo]::InvariantCulture)
        if ([uint64]$row.Start -ne $frame[$step] -or [uint64]$row.Switched -lt $frame[$step] -or
            [uint64]$row.First -le [uint64]$row.Switched -or [uint64]$row.Second -le [uint64]$row.First -or
            ![double]::IsFinite($after - $before) -or $after - $before -lt (0.01 - 1e-9)) {
            throw "Expected two successive UE frame advances and at least 10 ms of game time. $row"
        }
    }

    # The final four survivors may also be canceled during world teardown. Check the victim while the world is live.
    $victim = ($Events | Where-Object { $_.Event -ceq 'EndPlay' -and $_.Health -ceq '151' }).Actor
    foreach ($event in $Events) {
        if ($event.Event -ceq 'BeginPlay') { $step = 2 }
        elseif ($event.Event -ceq 'Reload' -and $event.Version -ceq '2') { $step = 4 }
        elseif ($event.Event -ceq 'Reload' -and $event.Actor -ceq $victim) { $step = 6 }
        else { continue }
        $rows = @($Canceled | Where-Object {
            $_.Actor -ceq $event.Actor -and $_.Phase -ceq $event.Event -and $_.Version -ceq $event.Version
        })
        if ($rows.Count -ne 1 -or $rows[0].Outcome -cne 'Canceled' -or $rows[0].Thread -cne $thread -or
            $rows[0].LifetimeCanceled -cne 'True' -or [uint64]$rows[0].Frame -lt $frame[$step] -or
            [uint64]$rows[0].Frame -ge $frame[$step + 1]) {
            throw "Expected the pending wait for $event to cancel during step $step. $rows"
        }
    }
}

function Assert-MonsterCallbacks($Samples, $Frames) {
    if ($Samples.Count -ne 6) { throw 'Expected three pairs of callback samples.' }
    $ids = @{}
    $health = @{Native = 100; Armored = 180}
    $notified = @{Native = 0; Armored = 0}
    foreach ($index in 0..2) {
        $step = 1 + 2 * $index
        $reference = ($Frames | Where-Object Step -ceq "$step")[0]
        $version = if ($step -eq 3) { 2 } else { 1 }
        $pair = @($Samples | Where-Object Step -ceq "$step")
        if (($pair.Source -join ',') -cne 'Native,Armored') { throw "Missing callback pair at step $step." }
        foreach ($row in $pair) {
            $source = $row.Source
            $label = "Step $step $source"
            $armored = $source -ceq 'Armored'
            $class = if ($armored) { '/Game/Orbit/Blueprints/BP_ArmoredMonster.BP_ArmoredMonster_C' } else { '/Script/OrbitBridge.Monster' }
            $key = "$($row.ActorId)/$($row.Serial)"
            if (!$index) {
                if ($key -notmatch '^[1-9]\d*/[1-9]\d*$' -or $ids.ContainsValue($key) -or $row.ActorId -in $Frames.ActorId) {
                    throw "$label requires an independent live Actor."
                }
                $ids[$source] = $key
            }
            if ($row.Pid -cne $reference.Pid -or $row.Frame -cne $reference.Frame -or $ids[$source] -cne $key -or
                $row.Class -cne $class -or $row.Begins -cne '1' -or $row.Reloads -cne "$index" -or
                $row.Before -cne "$($health[$source])" -or $row.NotifiedBefore -cne "$($notified[$source])") {
                throw "$label lost identity, state or event history. $row"
            }
            $assigned = if ($armored) { 160 } else { 90 }
            if ($row.Assigned -cne "$assigned" -or $row.Readback -cne "$assigned" -or $row.ScaleRead -cne '125' -or
                [double]::Parse($row.ScaleAfter, [Globalization.CultureInfo]::InvariantCulture) -ne 1 -or
                $row.Disabled -cne '1' -or $row.BlockedHit -cne "$assigned" -or $row.Enabled -cne '1') {
                throw "$label failed synchronous int, float, bool property access. $row"
            }
            $damage = 7 * $version + 5 * [int]$armored
            $health[$source] = $assigned - $damage
            if ($armored) { $notified[$source] = $health[$source] }
            if ($row.Computed -cne "$damage" -or $row.Hit -cne "$($health[$source])" -or
                $row.Health -cne $row.Hit -or $row.ReadAfter -cne $row.Hit -or $row.Notified -cne "$($notified[$source])") {
                throw "$label failed the default, Blueprint override or notification path. $row"
            }
            if ($row.ParentCalls -cne '1' -or $row.ParentArgs -cne '1' -or
                [double]::Parse($row.ParentDamage, [Globalization.CultureInfo]::InvariantCulture) -ne 3 -or
                [double]::Parse($row.VirtualResult, [Globalization.CultureInfo]::InvariantCulture) -ne (3 + $version)) {
                throw "$label expected one AActor damage broadcast and V$version override. $row"
            }
        }
    }
}

function Assert-MonsterLoot($Samples, $Callbacks, $PlacedId) {
    if ($Samples.Count -ne 6) { throw 'Expected three pairs of typed property samples.' }
    $empty = @{Label = ''; Offset = '0|0|0'; Counts = ''; Actor = '0'; Stance = '0'}
    $previous = @{Native = $empty; Armored = $empty}
    foreach ($index in 0..5) {
        $row = $Samples[$index]
        $reference = $Callbacks[$index]
        $label = "Step $($reference.Step) $($reference.Source)"
        foreach ($key in 'Step', 'Pid', 'Frame', 'Source', 'ActorId', 'Serial') {
            if ($row.$key -cne $reference.$key) { throw "$label typed sample has a different $key." }
        }
        $prior = $previous[$row.Source]
        foreach ($name in $empty.Keys) {
            if (![string]::Equals($row."Before$name", $prior.$name, [StringComparison]::Ordinal)) {
                throw "$label unexpected initial or restored $name. $row"
            }
        }
        $version = if ($row.Step -ceq '3') { 2 } else { 1 }
        $bonus = if ($row.Source -ceq 'Native') { 3 } else { 5 }
        $total = 10 + $bonus * $version
        $offset = "1.25|-2.5|$(65536 + $bonus).125"
        if ($row.InputActor -cne $PlacedId -or $row.Bonus -cne "$bonus" -or
            ![string]::Equals($row.Label, "宝箱📦/V$version", [StringComparison]::Ordinal) -or
            $row.Offset -cne $offset -or $row.Counts -cne "2|3|5|$($bonus * $version)" -or
            $row.Actor -cne $row.ActorId -or $row.Stance -cne '2') {
            throw "$label expected updated string, vector, array, Actor and enum values. $row"
        }
        if ($row.Returned -cne "$total" -or $row.Calls -cne '1' -or $row.Total -cne "$total") {
            throw "$label expected one LootChanged($total) and the same return value. $row"
        }
        $previous[$row.Source] = $row
    }
}

function Assert-RewardCalls($Calls, $Loot) {
    if ($Calls.Count -ne 6) { throw 'Expected six reflected reward calls.' }
    foreach ($index in 0..5) {
        $row = $Calls[$index]
        $reference = $Loot[$index]
        foreach ($key in 'Step', 'Pid', 'Frame', 'Source', 'ActorId', 'Serial') {
            if ($row.$key -cne $reference.$key) { throw "Call $index mismatched $key." }
        }
        $blueprint = [int]($row.Source -ceq 'Armored')
        $expectedLabel = $reference.Label
        if ($blueprint) { $expectedLabel += "#$($reference.Total)" }
        if ($row.Initial -cne "$([int]$reference.Bonus * 2)" -or $row.Quantity -cne $reference.Total -or
            $row.Rewards -cne $reference.Counts -or $row.Blueprint -cne "$blueprint" -or
            ![string]::Equals($row.Returned, $expectedLabel, [StringComparison]::Ordinal) -or
            ![string]::Equals($row.Display, $expectedLabel, [StringComparison]::Ordinal) -or
            $row.Total -cne $reference.Total -or $row.ArrayMatches -cne '1' -or $row.Calls -cne '1') {
            throw "Reward call $index lost a return value, ref/out argument or delegate payload. $row"
        }
    }
}

function Install-FailingRewardPatch {
    # Inject after the method computes ref/out, before its return is marshalled. The source tree stays unchanged.
    $source = Get-Content -LiteralPath "$PSScriptRoot\Managed\Game\AMonster.Rewards.cs" -Raw
    $match = 'quantity = (int)total;'
    if ($source.Split([string[]]@($match), [StringSplitOptions]::None).Length -ne 2) { throw 'Expected one reward assignment.' }
    $source.Replace($match, $match + ' if (itemLabel == "ProbeInvalidOutput") { return "bad\0output"; }') |
        Set-Content -LiteralPath "$run\AMonster.Rewards.cs" -NoNewline
    @'
<Project>
  <Target Name="ReplaceRewardScript" BeforeTargets="CoreCompile" Condition="'$(MSBuildProjectName)' == 'Orbit.Game'">
    <ItemGroup>
      <Compile Remove="AMonster.Rewards.cs" />
      <Compile Include="$(MSBuildThisFileDirectory)AMonster.Rewards.cs" />
    </ItemGroup>
  </Target>
</Project>
'@ | Set-Content -LiteralPath "$run\Failure.targets"
    & dotnet build "$PSScriptRoot\Managed\Game\Orbit.Game.csproj" -c Release -p:PatchVersion=2 `
        "-p:CustomAfterMicrosoftCommonTargets=$run\Failure.targets" --artifacts-path "$run\NewBuild" *> "$evidence\patch-build.log"
    if ($LASTEXITCODE) { throw 'Failed building the isolated failure fixture.' }
    New-Item -ItemType Directory -Force (Split-Path -Parent $patch) | Out-Null
    Copy-Item "$run\NewBuild\bin\Orbit.Game\release\Orbit.Game.dll" -Destination $patch
    'Reject invalid UTF-16' | Set-Content -LiteralPath "$evidence\test-failure"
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
<h2>游戏线程与等待取消</h2>
<p>每次换版后，5 个怪物分别在线程池尝试读取 UE 帧号。调用被拦截后，任务切回游戏线程，连续等待两帧，再等待至少 10 毫秒游戏时间。线程列使用 .NET 线程编号。</p>
<article><table><thead><tr><th>版本</th><th>Actor 句柄</th><th>游戏 → 工作 → 游戏线程</th><th>换版帧</th><th>切回帧 → 第一次 → 第二次</th><th>游戏时间间隔</th></tr></thead><tbody id="worldTime"></tbody></table></article>
<p>两次换版各取消 5 个未传显式令牌的长等待。重建界面后，额外验证了单独销毁怪物时的取消。<a href="world-time.csv">查看帧号与时钟</a>　<a href="world-cancellations.csv">查看取消记录</a></p>
<h2>同一帧里的蓝图与 C# 调用</h2>
<p>镜头外另有两个实例。原生实例由 UE 直接改血量，装甲怪由蓝图改血量并立即读取 C# 的返回值。两者都先把倍率写成 1.25，再由 C# 读回并重置为 1。禁用伤害时血量不变。</p>
<article><table><thead><tr><th>版本</th><th>实例</th><th>写入 → 读回</th><th>禁伤时血量</th><th>伤害</th><th>扣后血量</th><th>蓝图通知值</th><th>父类广播 → 返回</th></tr></thead><tbody id="callbacks"></tbody></table></article>
<p>装甲怪的 ComputeDamage 调用 C# 父实现后再加 5，OnHealthChanged 把扣后血量写入蓝图可读属性。单独调用 TakeDamage(3) 时，UE 父类每次广播一次，保留原伤害值和来源。C# 覆盖方法再把版本号加到返回值。</p>
<h2>掉落物属性和多播委托</h2>
<p>UE 先核对上轮保留的值，再写入「宝箱📦」、偏移量 (1.25, −2.5, 65536.125)、数量 [2, 3, 5]、关卡预放的怪物引用和 Alert。调用 CollectLoot 后，C# 写回五个属性，并通过 LootChanged 通知 UE。原生实例的奖励为 3，装甲怪为 5，V2 将追加的数量翻倍。</p>
<article><table><thead><tr><th>版本</th><th>实例</th><th>标签</th><th>偏移量</th><th>数量</th><th>引用 ID</th><th>姿态</th><th>返回值 / 广播值</th><th>广播次数</th></tr></thead><tbody id="loot"></tbody></table></article>
<h2>同一次调用里的参数和返回值</h2>
<p>UE 通过反射调用 ResolveLoot。C# 让 RollLoot 计算奖励，把总量写回 ref 参数，把明细写到 out 数组。装甲怪还会执行 DecorateLoot 蓝图，把数量拼在名称后。最后一列对照 UE 收到的多播数据。</p>
<article><table><thead><tr><th>版本</th><th>实例</th><th>ref 数量</th><th>out 明细</th><th>字符串返回值</th><th>多播校验</th></tr></thead><tbody id="calls"></tbody></table></article>
<footer><a href="frames.csv">原生读数</a>　<a href="events.csv">属性与事件</a>　<a href="types.csv">掉落物读数</a>　<a href="calls.csv">函数参数和返回值</a>　<a href="monsters.csv">C# 生命周期</a>　<a href="unloads.csv">旧版回收</a>　<a href="results.json">完整结果</a></footer>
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
for(const sample of report.WorldTime){
 const row=el("worldTime").insertRow();
 for(const value of ["V"+sample.Version,sample.Actor,[sample.Thread,sample.Worker,sample.Resumed].join(" → "),
  sample.Start,[sample.Switched,sample.First,sample.Second].join(" → "),((sample.After-sample.Before)*1000).toFixed(2)+" ms"]){
  row.insertCell().textContent=value;
 }
}
for(const c of report.Callbacks){
 const armored=c.Source==="Armored",row=el("callbacks").insertRow();
 for(const value of [+c.Step===3?"V2":+c.Step===5?"恢复 V1":"V1",armored?"装甲蓝图":"原生",
  c.Assigned+" → "+c.Readback,c.BlockedHit,c.Computed,c.Health,armored?c.Notified:"未实现",c.ParentDamage+" → "+c.VirtualResult]){
  row.insertCell().textContent=value;
 }
}
for(const item of report.Loot){
 const row=el("loot").insertRow();
 for(const value of [+item.Step===3?"V2":+item.Step===5?"恢复 V1":"V1",item.Source==="Armored"?"装甲蓝图":"原生",
  item.Label,item.Offset.replaceAll("|",", "),item.Counts.replaceAll("|",", "),item.InputActor+" → "+item.Actor,
  ["Idle","Alert","Defending"][+item.Stance],item.Returned+" / "+item.Total,item.Calls]){
  row.insertCell().textContent=value;
 }
}
for(const c of report.RewardCalls){
 const row=el("calls").insertRow();
 const match=c.Returned===c.Display && c.Quantity===c.Total && +c.ArrayMatches===1;
 for(const value of [+c.Step===3?"V2":+c.Step===5?"恢复 V1":"V1",+c.Blueprint?"装甲蓝图":"原生",
  c.Initial+" → "+c.Quantity,c.Rewards.replaceAll("|",", "),c.Returned,c.Calls+" 次 · "+(match?"一致":"不一致")]){
  row.insertCell().textContent=value;
 }
}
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
    if ($TestCallFailure) {
        Install-FailingRewardPatch
    } else {
        & "$PSScriptRoot\Build-Patch.ps1" -Destination "$bin\Managed" -Artifacts "$run\NewBuild" *> "$evidence\patch-build.log"
    }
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
if (Test-Path -LiteralPath "$evidence\error.txt") { throw (Get-Content -Raw -LiteralPath "$evidence\error.txt") }
$errors = "$evidence\script-errors.txt"
if ($TestCallFailure) {
    $failures = @(Select-String -Path $errors -Pattern '^Script .* callback ')
    if ($failures.Count -ne 2 -or $failures[0].Line -notmatch 'callback -2 failed: .*Invalid String value for argument 16' -or
        $failures[1].Line -notmatch 'callback -2 failed: .*InvalidOperationException' -or
        (Get-Content -LiteralPath "$evidence\preserved.txt" -Raw).Trim() -cne '37,123|456') {
        throw 'Expected exactly the nested return conversion failure and its propagation, preserving both original outputs.'
    }
    Write-Host 'PASS  nested failure preserved ref 37 and out [123, 456].'
} elseif (Test-Path -LiteralPath $errors) {
    throw (Get-Content -Raw -LiteralPath $errors)
}
$frames = @(Import-Csv -LiteralPath "$evidence\frames.csv")
$events = @(Import-Csv -LiteralPath "$evidence\monsters.csv")
$callbacks = @(Import-Csv -LiteralPath "$evidence\events.csv")
$loot = @(Import-Csv -LiteralPath "$evidence\types.csv")
$calls = @(Import-Csv -LiteralPath "$evidence\calls.csv")
$unloads = @(Import-Csv -LiteralPath "$evidence\unloads.csv" -Header 'Switches', 'Collected')
$runtime = ConvertFrom-StringData (Get-Content -Raw -LiteralPath "$evidence\runtime.txt")
if ($runtime.pid -cne "$gamePid" -or $runtime.rid -cne 'win-x64' -or $runtime.framework -notmatch '^\.NET 11\.') {
    throw 'Expected .NET 11 inside the same Win64 UE game process.'
}
Assert-MonsterFrames $frames $gamePid
Assert-MonsterEvents $events
$worldTime = @(Import-Csv -LiteralPath "$evidence\world-time.csv")
$worldCancellations = @(Import-Csv -LiteralPath "$evidence\world-cancellations.csv")
Assert-MonsterWorldTime $worldTime $worldCancellations $events $frames
Write-Host 'PASS  10 worker switches, two frame waits and a game-time delay per switch, 10 reload cancellations and explicit EndPlay cancellation.'
$monsterAssets = @(Import-Csv -LiteralPath "$evidence\monster-assets.csv" -Header Actor, Version, Mesh, Texture)
$reloads = @($events | Where-Object Event -CEQ 'Reload')
if ($monsterAssets.Count -ne $reloads.Count) { throw 'Expected two chained async loads for every monster reload.' }
foreach ($event in $reloads) {
    $samples = @($monsterAssets | Where-Object { $_.Actor -ceq $event.Actor -and $_.Version -ceq $event.Version })
    if ($samples.Count -ne 1 -or $samples[0].Mesh -cne 'Cylinder' -or $samples[0].Texture -cne 'T_SignalB') {
        throw "Async loading failed for monster $($event.Actor) on V$($event.Version) without UI."
    }
}
$placed = (Get-Content -LiteralPath "$evidence\placed.txt" -Raw).Trim()
if (@($events | Where-Object { $_.Actor -ceq $placed -and $_.Event -ceq 'BeginPlay' -and $_.Health -ceq '180' }).Count -ne 1) {
    throw 'C# did not resolve the preplaced monster by its UE tag.'
}
Assert-MonsterCallbacks $callbacks $frames
Assert-MonsterLoot $loot $callbacks $frames[0].ActorId
Assert-RewardCalls $calls $loot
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
    Callbacks = $callbacks
    Loot = $loot
    RewardCalls = $calls
    MonsterAssets = $monsterAssets
    WorldTime = $worldTime
    WorldCancellations = $worldCancellations
    TestedFailure = [bool]$TestCallFailure
    Unloads = $unloads
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$evidence\results.json"
Write-MonsterReport $evidence
$output = if ($TestCallFailure) { 'CallFailureRun.path' } else { 'MonsterRun.path' }
$evidence | Set-Content -LiteralPath "$PSScriptRoot\out\$output"
Write-Host "PASS  3 monsters, 2 event probes, 5 steps without UI, V1 -> V2 -> V1, typed loot properties, multicast delegates, Blueprint and native overrides, 2 contexts collected, rebuilt panel and explicit EndPlay. $evidence"
