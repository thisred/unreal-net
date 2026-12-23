#requires -Version 7.2
[CmdletBinding()]
param([string] $Evidence = (Get-Content "$PSScriptRoot\out\LastRun.path" -Raw).Trim())
$ErrorActionPreference = 'Stop'
$report = Get-Content -LiteralPath "$Evidence\results.json" -Raw | ConvertFrom-Json
if (!$report.Passed) { throw 'Verification did not pass.' }
$data = $report | ConvertTo-Json -Depth 7 -Compress -EscapeHandling EscapeHtml
$page = @'
<!doctype html>
<html lang="zh-CN">
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Orbit · Win64 热更实测</title>
<style>
*{box-sizing:border-box}body{background:#07121f;color:#eaf4ff;margin:0 auto;padding:30px 18px 48px;max-width:1140px;font:15px/1.6 "Segoe UI","Microsoft YaHei",sans-serif}
header,.bar,.actions,.proof{display:flex;align-items:center;justify-content:space-between;gap:10px;flex-wrap:wrap}
header{font-size:13px;letter-spacing:2px;color:#75e8d9;font-weight:700}h1{margin:12px 0;font-size:clamp(24px,3vw,34px)}
p{margin:4px 0 12px;color:#b2cbe0}a{color:#8ceee0;text-underline-offset:4px}button{font:inherit;padding:7px 13px;border:1px solid #34516c;background:#12263a;border-radius:7px;color:inherit;cursor:pointer}
button:hover,button.on{background:#67efdc;color:#07121f}button:disabled{opacity:.45;cursor:auto}
img{display:block;border-radius:12px;width:100%;margin-top:16px;border:1px solid #29445c}
.card{border:1px solid #28425d;border-radius:12px;background:#0d2033;padding:17px 20px;margin-top:18px}
.bar{margin:12px 0;flex-wrap:nowrap}input{min-width:40px;flex:1;accent-color:#60e9da}
.actions{justify-content:start}.proof b{font:600 20px Consolas,monospace;color:#8cfae7}
.proof>div{padding-right:22px}small{color:#a2bbd2;display:block}.tab{overflow:auto}table{border-collapse:collapse;width:100%;font-size:14px;text-align:left;white-space:nowrap}th,td{border-bottom:1px solid #253f55;padding:7px}
summary{cursor:pointer}tr.current{background:#16423f}#status{color:#ddebf9}#facts{overflow-wrap:anywhere}
#actor{color:#8cfae7;font-variant-numeric:tabular-nums;margin-top:5px}
#scene{background:#081827;border:1px solid #2a455f;border-radius:10px;margin-top:14px;overflow:hidden}
#scene:not([hidden]){display:flex;align-items:center;gap:22px;flex-wrap:wrap;padding:12px 20px}
#scene b{font-variant-numeric:tabular-nums}#scene small{color:#9bb6ce}
#model{width:80px;height:85px;flex:none}#model path{stroke:#304c65;fill:none}
#marker{color:#75e8d9}#scene>div:last-child{flex:1;min-width:145px}
#scripts:not([hidden]){display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));gap:12px;margin:12px 0;font-variant-numeric:tabular-nums}
#scripts div{background:#122a41;border-radius:8px;padding:9px 16px}
#scripts b{font-size:18px;color:#aaf1ec}#scripts div:last-child b{color:#d4bfff}
#materials{display:grid;grid-template-columns:repeat(auto-fit,minmax(146px,1fr));gap:10px;margin:8px 0 12px}
#materials button{padding:11px;text-align:left;min-height:104px;font-variant-numeric:tabular-nums}
#materials i{display:block;height:14px;border-radius:4px;margin:6px 0 8px;border:1px solid #ffffff45}
#materials small{color:inherit;font-size:12px;overflow-wrap:anywhere}
#materials button.on{outline:2px solid #67efdc;outline-offset:2px}
#sensor:not([hidden]){display:flex;gap:18px;align-items:center;flex-wrap:wrap;background:#091827;border:1px solid #2a455f;border-radius:10px;margin:12px 0;padding:10px 14px;font-variant-numeric:tabular-nums}
#sensor svg{width:130px;flex:none}#sensor b{font-size:17px;color:#8cfae7}#sensor small{overflow-wrap:anywhere}
#stillFrames{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:12px}
#stillFrames a{background:#08121e;padding:12px;border-radius:9px;text-align:center}
#stillFrames span{display:block;aspect-ratio:1;background-size:320% auto;background-position:15.909% 48.75%;margin:0 auto 8px;max-width:280px}
</style>
<header><span>ORBIT &nbsp; / &nbsp; WIN64 SHIPPING</span><span>UE 5.7 &nbsp; · &nbsp; CORECLR 11</span></header>
<h1 id="heading">在同一块 UMG 面板上切换 C# 业务代码</h1>
<p id="intro">先在 V1 扫描到 24%，再载入游戏启动后编译的 V2。切换保留读数，下一次扫描从 24% 到 49%。恢复 V1 后再扫一次到 61%。</p>
<div class="proof card" id="proof"></div>
<div class="card">
<div class="actions" id="actions"></div>
<div id="scene" hidden>
<svg id="model" viewBox="0 0 80 85" aria-label="根据 UE 读数绘制的网格示意图">
<defs><radialGradient id="light" cx=".32" cy=".24" r=".79"><stop stop-color="#edffff"/><stop offset=".35" stop-color="#60dfd4"/><stop offset="1" stop-color="#145275"/></radialGradient></defs>
<path d="M3 73H77 M3 78H77 M8 68V83 M24 68V83 M40 68V83 M56 68V83 M72 68V83"/>
<g id="marker"><circle id="sphere" r="16" fill="url(#light)"/>
<g id="cube"><polygon points="0,-17 16,-9 0,-1 -16,-9" fill="#e2dbff"/><polygon points="-16,-9 0,-1 0,17 -16,9" fill="#a38bf5"/><polygon points="0,-1 16,-9 16,9 0,17" fill="#574aab"/></g></g></svg>
<div><small>蓝图实例</small><b id="className"></b><small id="objectId"></small></div>
<div><small>SignalMesh 组件</small><b id="asset"></b><small id="componentId"></small></div>
<div><small>组件缩放与世界高度</small><b id="transform"></b><small>示意图依据 UE 实测值绘制</small></div>
</div>
<div id="scripts" hidden>
<div><small>脚本组件 ID / 序号</small><b id="scriptId"></b></div>
<div><small>累计 Tick 次数</small><b id="ticks"></b></div>
<div><small>主目标 · 累计能量</small><b id="charge"></b></div>
<div><small>UE 创建的目标 · 累计能量</small><b id="external"></b></div>
</div>
<div id="settings" hidden></div>
<div id="assets" style="font-size:14px;color:#aaf1ec" hidden></div>
<div id="sensor" hidden>
<svg viewBox="0 0 140 92" role="img" aria-label="按 UE 读数绘制的盒体俯视图和相机视角">
<path d="M2 46H138 M44 4V88" stroke="#25415a" stroke-dasharray="3 4"/>
<path id="cone" stroke="#d1adff" fill="#a66eff" fill-opacity=".24"/>
<rect id="volume" stroke="#66f1db" stroke-width="1.6" fill="#66f1db" fill-opacity=".12"/>
<circle cx="44" cy="46" r="3" fill="#e8f7ff"/></svg>
<div><small>盒体半尺寸 XYZ（厘米）</small><b id="extent"></b><small id="boxId"></small></div>
<div><small>相机视野角</small><b id="fov"></b><small id="cameraId"></small></div>
<div><small>UE 实测挂接关系</small><b id="attachment"></b><small>俯视图仅示意参数，未切换玩家视角</small></div>
</div>
<img src="15.png" id="preview" width="1280" style="height:auto;aspect-ratio:16/9" alt="实际 UE 窗口截图">
<div class="bar"><button id="prev">上一步</button><input id="step" aria-label="选择测试步骤" type="range" min="0" max="23" value="15"><button id="next">下一步</button></div>
<div id="status"></div>
<div id="actor" hidden></div>
</div>
<p id="facts"></p>
<section class="card" id="asyncAssets" hidden>
<b>热更时，正在加载的贴图去了哪里？</b>
<p id="asyncSummary"></p>
<div class="tab"><table>
<thead><tr><th>回看画面</th><th>操作</th><th>原版本请求</th><th>候选版本请求</th><th>游戏线程 ID</th></tr></thead>
<tbody id="asyncRows"></tbody></table></div>
<p id="asyncStop"></p>
<p id="lateWorkers" hidden></p>
<a id="asyncLink">查看全部异步记录，包括取消、资源缺失和类型错误</a>
</section>
<section class="card" id="stills" hidden>
<b>静止模型上的材质测试</b>
<p id="stillText"></p>
<div id="stillFrames"></div>
</section>
<section class="card" id="queryPanel" hidden>
<b>组件查询与热更前后的对象身份</b>
<p id="queryNote">点步骤回看实测画面。蓝图上有根节点、网格和脚本，只有前两者属于场景组件。测试给网格和脚本加上同一标签，按类型分别查询。换版时三个句柄保持不变，重建时全部更换。</p>
<div class="tab"><table>
<thead><tr id="queryColumns"><th>步骤</th><th>操作</th><th>Actor 句柄</th><th>脚本句柄</th><th>网格句柄</th><th>全部 / 场景</th><th>标签命中 · 总数 / 脚本 / 网格</th></tr></thead>
<tbody id="queries"></tbody></table></div>
<a href="component-queries.csv">组件查询原始读数</a>
<span id="nativeProof" hidden>　<a href="native-components.txt">原生目标点的组件销毁顺序</a>　<a href="external.txt">借用对象的清理结果</a></span>
</section>
<section id="materialPanel" class="card" hidden>
<b>SignalMesh 的材质换版</b>
<a id="assetEvidence" hidden>原生目标点上的资源加载与清空记录</a>
<p id="materialNote">点击任一记录回看换版时的游戏画面。V2 色块由 UE 读回的线性 RGB 转为 sRGB，仅表示参数值。V1 展示恢复的原材质名。</p>
<div id="materials"></div><small id="gc"></small>
<a href="materials.csv">材质读数</a>　<a href="types.txt">代理与数组检查</a>　<a href="material-gc.txt">旧材质失效记录</a>
</section>
<details class="card" id="life" hidden><summary>脚本生命周期与换版记录</summary>
<p>同一行中的编号来自 UE 脚本组件。Reload 在处理下一次 Charge 前发生。Detached 表示解除绑定，场景中的 UE 对象继续存活。</p>
<div class="tab"><table><thead><tr><th>来源</th><th>脚本组件</th><th>事件</th><th>版本</th><th>Tick</th><th>累计秒数</th><th>能量</th></tr></thead><tbody id="records"></tbody></table></div>
<p><a href="scripts.csv">回调记录</a>　<a href="external.csv">UE 创建的目标</a>　<a href="rejected.txt">被拒补丁的回收结果</a></p></details>
<details class="card"><summary>展开每次操作的原生读数</summary><div class="tab"><table>
<thead><tr id="columns"><th>编号</th><th>操作</th><th>版本</th><th>进度条</th><th>文本</th><th>次数</th><th>扫描按钮</th><th>状态</th></tr></thead>
<tbody id="rows"></tbody></table></div></details>
<p>测试在独立副本中运行，开始时仅有 V1。每次切换后，测试代码主动触发 GC 并检查旧加载上下文的弱引用。界面截图来自 UE。</p>
<div class="actions">
<a href="frames.csv">原生读数</a><a href="unloads.csv">回收记录</a><a href="results.json">测试明细</a>
<a href="patch-build.log">V2 编译日志</a><a href="before.sha256">初始哈希</a><a href="after.sha256">结束哈希</a><a href="runtime.json">运行时模块</a>
</div>
<script>
const report=__ORBIT_RESULTS__;
const el=id=>document.getElementById(id);
const frames=report.Frames, first=frames[0];
const hasActors=Array.isArray(report.ActorIdentities);
const hasComponents=Array.isArray(report.ComponentIdentities);
const hasScripts=Array.isArray(report.ExternalFrames);
const hasSettings=first.MaxCharge!=null;
const hasSensor=first.FieldOfView!=null;
const hasAssets=first.Pattern!=null;
const schemaMismatch=report.RejectedScriptCase==="SchemaMismatch";
const componentId=f=>f.ComponentId+"/"+f.ComponentSerial;
const blueprint=f=>f.Blueprint.split(".")[0].split("/").at(-1);
const actorId=f=>f.ActorId+"/"+f.ActorSerial;
const coordinates=f=>[f.ActorX,f.ActorY,f.ActorZ].map(Number).join(", ");
if(hasActors){
 el("actor").hidden=false;
 const labels=["Actor ID / 序号","世界坐标 XYZ（cm）"];
 if(hasComponents)labels.push("蓝图","网格","组件 ID / 序号","可见","缩放","组件高度（cm）");
 if(hasScripts)labels.push("脚本组件","Tick","能量");
 if(hasSettings)labels.push("允许充能","倍率","蓝图上限","C# 上限","绑定组件","C# 高度（cm）");
 if(hasAssets)labels.push("模型资源","基础材质","纹理参数 Pattern","材质类型");
 if(hasSensor)labels.push("盒体 ID / 序号","相机 ID / 序号","半尺寸（cm）","视野角");
 for(const label of labels){
  const th=document.createElement("th");th.textContent=label;el("columns").append(th);
 }
}
const names={Boot:"启动",Scan:"扫描",Reset:"重置",Swap:"切换",Reject:"拒绝损坏的补丁",MissingScript:"拒绝缺少脚本的 DLL",SchemaMismatch:"拒绝蓝图接口不兼容的 DLL"};
const keys=[[9,"进度满"],[12,"坏补丁"],[13,"V1 · 24%"],[14,"换到 V2"],[15,"V2 · 49%"],[16,"恢复 V1"],[17,"V1 · 61%"],[23,"重置"]];
if(hasComponents){
 el("heading").textContent="C# 热更前后，UE 蓝图实例和组件如何变化";
 el("scene").hidden=false;
 keys.splice(0,keys.length,[12,"坏补丁"],[13,"V1 球体"],[14,"V2 放大"],[16,"恢复 V1"],[23,"UE 销毁"],[25,"V2 重置"],[26,"立方体"],[27,"V1 接管"]);
}
if(hasScripts){
 el("heading").textContent="换掉 C# 脚本，保留蓝图实例和运行状态";
 el("scripts").hidden=el("life").hidden=false;
 keys.splice(0,keys.length,[11,"双目标"],[13,"换版前"],[14,"换到 V2"],[16,"恢复 V1"],[23,"UE 销毁"],[25,"换蓝图"],[28,schemaMismatch?"接口不兼容":"缺少脚本"],[29,"继续运行"]);
 for(const e of report.ScriptEvents){
  const tr=document.createElement("tr");
  const source=report.ExternalOwners.includes(e.Actor)?"UE":"C#";
  for(const value of [source,e.ScriptId,e.Event,"V"+e.Version,e.Ticks,Number(e.Seconds).toFixed(3),e.Charge]){
   const td=document.createElement("td");td.textContent=value;tr.append(td);
  }
  el("records").append(tr);
 }
}
if(hasAssets){
 el("heading").textContent="换掉模型和贴图，保留同一个 UE 组件";
 el("intro").textContent="对比第 13、14、16 步的雷达画面。载入 V2 后，网格球换成斜纹立方体，扫描进度仍为 24%。切回 V1，球体和网格纹理恢复，组件编号与序号保持不变。";
 el("materialNote").textContent="点击任一记录回看 UE 实际渲染的模型。下方色块仅示意材质参数。两张纹理已随包烘焙，无需替换资源包。";
 el("assets").hidden=false;
 el("assetEvidence").href="asset-loads.txt";el("assetEvidence").hidden=false;
}
if(report.AsyncAssets?.length){
 const loads=report.AsyncAssets, current=loads.filter(e=>e.Phase==="Current");
 const swaps=frames.filter(f=>["Swap","Reject","MissingScript","SchemaMismatch"].includes(f.Action));
 const canceled=current.filter(e=>e.Outcome==="Canceled").length;
 const result=e=>e?"V"+e.Version+" · "+(e.Outcome==="Canceled"?"已取消":e.Outcome):"DLL 未能加载";
 el("asyncAssets").hidden=false;
 el("asyncLink").href="async-assets.csv";
 el("asyncSummary").textContent="每次尝试换版前，原版本都发起一次贴图请求。"+canceled+" 次换版成功，旧请求取消。其余 "+(current.length-canceled)+" 次补丁被拒，原版本继续加载。";
 for(const e of current){
  const candidate=loads.find(a=>a.Phase==="Candidate"&&a.Attempt===e.Attempt);
  const f=swaps[Number(e.Attempt)-1],i=frames.indexOf(f);
  const row=el("asyncRows").insertRow(),button=document.createElement("button");
  button.textContent="第 "+i+" 步";button.onclick=()=>show(i);
  row.insertCell().append(button);
  for(const value of [names[f.Action],result(e),result(candidate),e.Thread])row.insertCell().textContent=value;
 }
 const stopped=loads.find(e=>e.Phase==="Stopped");
 el("asyncStop").textContent="退出世界时取消最后一次模型请求。UE 原生请求表剩余 "+stopped.Outcome+" 项。";
 if(report.LateWorkers?.length){
  const retired=report.LateWorkers.filter(w=>w.Outcome==="Canceled").length;
  const resumed=report.LateWorkers.filter(w=>w.Outcome==="Resumed").length;
  el("lateWorkers").hidden=false;
  el("lateWorkers").textContent="后台任务等到补丁处理结束才请求切回。"+retired+" 次旧版本任务被取消。补丁被拒后，"+resumed+" 次原版本任务成功切回游戏线程。";
 }
}
for(const [label,value] of [["游戏进程",first.Pid],["UMG 面板",first.PanelId],["Slate 点击",frames.length-1],["旧上下文已回收",report.Unloads.at(-1).Collected+" / "+report.Unloads.length],["哈希未变的文件",report.StableFiles]]){
 const div=document.createElement("div");
 for(const [name,text] of [["small",label],["b",value]]){const t=document.createElement(name);t.textContent=text;div.append(t)}
 el("proof").append(div);
}
for(const [i,title] of keys){const b=document.createElement("button");b.textContent=title;b.dataset.index=i;b.onclick=()=>show(i);el("actions").append(b)}
for(const f of frames){
 const tr=document.createElement("tr");
 const values=[f.Step,names[f.Action],f.ModuleLabel.slice(-2),f.Signal,f.PercentLabel,f.CountLabel,+f.ScanEnabled?"可用":"禁用",f.Status];
 if(hasActors)values.push(actorId(f),coordinates(f));
 if(hasComponents)values.push(blueprint(f),f.Mesh,componentId(f),+f.Visible?"是":"否",Number(f.ScaleX),Number(f.MeshZ));
 if(hasScripts)values.push(f.ScriptId+"/"+f.ScriptSerial,f.ScriptTicks,f.Charge);
 if(hasSettings)values.push(+f.CanCharge?"是":"否",Number(f.ChargeScale),f.MaxCharge,f.ScriptLimit,f.SignalSource,f.ScriptHeight/100);
 if(hasAssets)values.push(f.MeshPath,f.BaseMaterial,f.Pattern,+f.IsDynamic?"动态实例":"静态材质");
 if(hasSensor)values.push(f.BoxId+"/"+f.BoxSerial,f.CameraId+"/"+f.CameraSerial,[f.ExtentX,f.ExtentY,f.ExtentZ].map(Number).join(" × "),Number(f.FieldOfView)+"°");
 for(const value of values){
 const td=document.createElement("td");td.textContent=value;tr.append(td)}
 el("rows").append(tr)
}
const range=el("step");range.max=frames.length-1;
const querySteps=[];
if(Array.isArray(report.ComponentQueries)){
 el("queryPanel").hidden=false;
 if(hasSensor){
  el("queryNote").textContent="C# 在蓝图的三个组件之外添加盒体和相机。点击步骤，对比六次换版保留的句柄与三次重置后新分配的句柄。临时组件只用于验证主动销毁。";
  if(report.NativeComponents?.length===5&&report.ExternalCleanup==="alive,detached,cleaned"){
   el("nativeProof").hidden=false;
   el("queryNote").textContent+="另在原生目标点上创建并销毁了五种组件。世界会话结束后，UE 创建的目标保留了原脚本和网格，动态组件已移除。";
  }
  for(const title of ["盒体句柄","相机句柄","临时盒体 / 相机"]){
   const th=document.createElement("th");th.textContent=title;el("queryColumns").append(th);
  }
 }
 const events={bindings:"启动","native-expired":"UE 销毁后重建",expired:"C# 销毁后重建",reused:"换版复用"};
 frames.forEach((f,index)=>{
  if(!["Boot","Reset","Swap"].includes(f.Action))return;
  const q=report.ComponentQueries[querySteps.length];
  const row=document.createElement("tr"),firstCell=document.createElement("td"),button=document.createElement("button");
  button.textContent=f.Step+" · "+f.ModuleLabel.slice(-2);
  button.onclick=()=>show(index);firstCell.append(button);row.append(firstCell);
  const cells=[events[q.Event],q.Actor,q.Script,q.Mesh,q.All+" / "+q.Scenes,[q.Tagged,q.TaggedScripts,q.TaggedMeshes].join(" / ")];
  if(hasSensor)cells.push(q.Box,q.Camera,q.TemporaryBox?q.TemporaryBox+" / "+q.TemporaryCamera:"—");
  for(const value of cells){
   const cell=document.createElement("td");cell.textContent=value;row.append(cell);
  }
  el("queries").append(row);querySteps.push({row,index});
 });
}
if(report.Preview){
 const p=report.Preview;
 el("stills").hidden=false;
 el("stillText").textContent="第 14 步后固定视角、模型和材质实例。中心 "+p.Pixels+" 个像素中，换贴图后有 "+p.PatternChanges+" 个像素的蓝色通道变化超过 32，换颜色后有 "+p.TintChanges+" 个像素从偏蓝变为偏红。点击查看完整截图。";
 for(const [path,title] of [["14.png","V2 · 斜纹"],["pattern-only.png","只换纹理 · 网格"],["tint-only.png","只改颜色 · 琥珀色"]]){
  const link=document.createElement("a"),area=document.createElement("span");
  link.href=path;area.style.backgroundImage="url("+path+")";link.append(area);link.append(title);el("stillFrames").append(link);
 }
}
const materialSteps=[];
if(Array.isArray(report.MaterialSwaps)){
 el("materialPanel").hidden=false;
 const srgb=v=>Math.round(255*(v<=0.0031308?12.92*v:1.055*Math.pow(v,1/2.4)-0.055));
 frames.forEach((frame,index)=>{
  if(frame.Action!=="Swap")return;
  const m=report.MaterialSwaps[materialSteps.length], dynamic=+m.Version===2;
  const button=document.createElement("button"), swatch=document.createElement("i"), label=document.createElement("small");
  button.textContent="V"+m.Version+"　"+m.Percent+"%";
  if(dynamic)swatch.style.background="rgb("+[m.R,m.G,m.B].map(srgb).join(",")+")";
  else swatch.style.background="repeating-linear-gradient(135deg,#244056 0 6px,#34546a 6px 12px)";
  label.textContent=dynamic?"RGB "+[m.R,m.G,m.B].join(" · "):m.Name;
  if(hasAssets){
   button.textContent+="　"+frame.Mesh;
   if(!dynamic)swatch.style.background="#62ecdf";
   button.title=frame.MeshPath+" · "+frame.Pattern;
  }else button.title=m.Name;
  button.onclick=()=>show(index);
  button.append(swatch);button.append(label);el("materials").append(button);materialSteps.push({button,index});
 });
 el("gc").textContent="UE 回收后，"+report.ExpiredMaterials+" 个旧材质代理已失效，使用旧引用读写均被拒绝。";
}
function show(i){
 for(const item of querySteps)item.row.classList.toggle("current",item.index===i);
 for(const item of materialSteps)item.button.classList.toggle("on",item.index===i);
 const f=frames[i];
 if(hasAssets)el("assets").textContent="UE 资源读回　"+f.Mesh+"　/　"+f.BaseMaterial.split(".").at(-1)+"　/　"+f.Pattern.split(".").at(-1)+"　·　"+(+f.IsDynamic?"动态实例":"静态材质");
 range.value=i;el("preview").src=String(i).padStart(2,"0")+".png";
 if(hasSensor){
  el("sensor").hidden=false;
  const angle=Number(f.FieldOfView),half=angle*Math.PI/360;
  const x=44+54*Math.cos(half),y=54*Math.sin(half);
  el("cone").setAttribute("d","M44 46 L"+x+" "+(46-y)+" A54 54 0 0 1 "+x+" "+(46+y)+" Z");
  const w=f.ExtentX*2.75,h=f.ExtentY*2.75;
  for(const [k,v] of Object.entries({x:44-w,y:46-h,width:2*w,height:2*h}))el("volume").setAttribute(k,v);
  el("extent").textContent=[f.ExtentX,f.ExtentY,f.ExtentZ].map(Number).join(" × ");
  el("fov").textContent=angle+"°";
  el("boxId").textContent="UE "+f.BoxId+" / "+f.BoxSerial;
  el("cameraId").textContent="UE "+f.CameraId+" / "+f.CameraSerial;
  el("attachment").textContent=+f.BoxOnRoot&&+f.CameraOnBox&&+f.BoxRegistered&&+f.CameraRegistered?"根节点 → 盒体 → 相机":"挂接或注册异常";
 }
 el("status").textContent=(i+1)+" / "+frames.length+"　"+names[f.Action]+"　"+f.Headline+"　"+f.PercentLabel+"　"+f.Status;
 if(hasActors){
  const state=f.Action==="Boot"?"已创建":f.Action==="Reset"?"已重建":f.Action==="Scan"?"已移动":"对象和位置保持不变";
  el("actor").textContent=(hasComponents?blueprint(f):"ATargetPoint")+"　"+actorId(f)+"　XYZ ("+coordinates(f)+") cm　"+state;
 }
 if(hasComponents){
  el("className").textContent=blueprint(f);
  el("objectId").textContent=actorId(f);
  el("asset").textContent=f.Mesh+(+f.Visible?" · 可见":" · 已隐藏");
  el("componentId").textContent=componentId(f);
  el("transform").textContent=Number(f.ScaleX).toFixed(1)+" ×　"+Number(f.MeshZ)+" cm";
  el("marker").setAttribute("transform","translate(40 "+(51-(f.MeshZ-f.ActorZ)*.46)+") scale("+Number(f.ScaleX)+")");
  el("marker").setAttribute("opacity",+f.Visible?1:.16);
  el("sphere").style.display=f.Mesh==="Sphere"?"":"none";
  el("cube").style.display=f.Mesh==="Cube"?"":"none";
 }
 if(hasScripts){
  const other=report.ExternalFrames.find(row=>+row.Step===i);
  const gain=(f.ModuleLabel.endsWith("V2")?6:3)*Number(f.ChargeScale??1);
  if(hasSettings){
   el("settings").hidden=false;
   el("settings").textContent="蓝图倍率 ×"+Number(f.ChargeScale)+"　充能上限 "+f.MaxCharge+"　C# 读取上限 "+f.ScriptLimit+"　"+f.SignalSource+" 的世界高度 "+(f.ScriptHeight/100)+" cm";
  }
  el("scriptId").textContent=f.ScriptId+"/"+f.ScriptSerial;
  el("ticks").textContent=f.ScriptTicks;
  el("charge").textContent=f.Charge+"  (+"+gain+")";
  el("external").textContent=other?other.Charge+"  (+"+gain+")":"未在场";
 }
 for(const b of el("actions").children)b.classList.toggle("on",+b.dataset.index===i);
 for(const [j,tr] of Array.from(el("rows").children).entries())tr.classList.toggle("current",j===i);
 el("prev").disabled=i===0;el("next").disabled=i===frames.length-1;
}
el("facts").textContent="进程启动后 "+((Date.parse(report.CompileStartUtc)-Date.parse(report.StartedUtc))/1000).toFixed(2)+" 秒开始编译 V2。扫描、重置和换版按钮的对象 ID 保持为 "+[first.ScanId,first.ResetId,first.SwapId].join("、")+"。";
if(hasComponents)el("facts").textContent+="UE 独立读取了蓝图类、网格、位置和可见性。六次换版均保留 Actor 和组件。第 25 步在 V2 重置并创建立方体，第 27 步由 V1 接管。ID 与弱引用序号共同标识每个实例。";
else if(hasActors)el("facts").textContent+="每个步骤都从 UE 场景读取一个目标点。四次换版保持同一对象，两次重置分别创建新对象。ID 与弱引用序号共同标识每个实例。";
if(hasScripts){
 el("facts").textContent+="每次采样都由 UE 通过 ProcessEvent 调用 Charge(3)。两个目标各自保存状态。"+(hasSettings?"球体在 V1 和 V2 每次分别加 3 和 6，立方体配置了双倍倍率，每次分别加 6 和 12。":"V1 每次加 3，V2 每次加 6。");
 el("facts").textContent+="第 28 步的 DLL "+(schemaMismatch?"移除了 QueryHeight 的导出标记":"缺少正在使用的脚本类")+"，拒绝后 V1 继续执行。";
}
range.oninput=()=>show(+range.value);el("prev").onclick=()=>show(+range.value-1);el("next").onclick=()=>show(+range.value+1);show(hasScripts?14:15);
</script>
</html>
'@
$page.Replace('__ORBIT_RESULTS__', $data) | Set-Content -Encoding utf8NoBOM -LiteralPath "$Evidence\report.html"
