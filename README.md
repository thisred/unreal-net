# Orbit · UE 5.7 与 .NET 11

Orbit 是独立的 UE 5.7 示例。UE 原生 UMG 负责控件与雷达绘制，C# 订阅事件、保存扫描进度、更新文字和样式。游戏进程内使用一套本地 CoreCLR 11，调用按代码顺序立即生效。

Win64 Shipping 已跑通 UMG、按路径加载 Actor 蓝图和场景组件读写。另有 [iOS 接入和复验步骤](iOS/README.md)。iOS 的 UIKit 验证程序复用插件的 CoreCLR 入口和 C# 业务。新增蓝图绑定后只在 Windows 复测了 UIKit 函数表隔离，尚未复测模拟器或部署 UE iOS 整包。

## 在 Windows 直接运行

启动 [Orbit.exe](out/Package/Windows/Orbit.exe)，或解压 [完整 Windows 包](out/Orbit-Win64.zip) 后运行根目录的 Orbit.exe。请保留同级 Engine 和 Orbit 目录。包内附带 x64 .NET 11，仍需要正常的 UE Windows 运行环境、显卡驱动和 VC++ 运行库。

1. 点击两次 **Scan**，信号从 0% 到 24%。
2. 点击 **Load V2 patch**。雷达变为紫色，标题变为 Pulsar sweep，信号仍为 24%，次数仍为 02。
3. 再次扫描得到 49%。点击 **Restore V1**，下一次扫描得到 61%。
4. 扫描到 100% 后按钮禁用，**Reset** 清零并恢复。重新启动从 V1 开始。
5. 在 V2 点 **Reset**，再点 **Scan**。状态栏显示 `BP_ScanRelay`、1.5 倍缩放和 163.75 cm 高度。点 **Restore V1**，同一立方体恢复到 1 倍和 123.75 cm。UMG 占满视口，状态栏显示 UE 读数。可在交互报告中查看截图、组件示意图和对象编号。

## 写业务代码

用 Rider 打开 [UnrealBindings.slnx](UnrealBindings.slnx)。先读 [ScanScreen.cs](Managed/Game/ScanScreen.cs)，面板字段和控件包装都是生成的。事件回调和同步调用可以直接写成下面这样。

```csharp
view.Scan.OnClicked += Scan;
view.Signal.SetPercent(percent / 100f);
view.PercentLabel.SetText($"{percent}%");
view.Scan.SetIsEnabled(!complete);
```

[ScanRules.cs](Managed/Game/ScanRules.cs) 是 V1，[V2.cs](Managed/Versions/V2.cs) 是 V2。两者编译出的文件都叫 Orbit.Game.dll。版本号保持为 2，试着修改 V2 的标题、配色或增量。在 PowerShell 7.2 以上版本进入项目目录，保持游戏运行，执行下面的命令。

```powershell
./Build-Patch.ps1
```

脚本只向已打包游戏的 Managed/Patch 发布一份 DLL。游戏里点 **Load V2 patch** 载入新版本。如果已经处于 V2，先点 **Restore V1**。要投到其他解压目录，给脚本传入 `-Destination 'D:\Demo\Orbit\Binaries\Win64\Managed'`。测试固定断言原始的标题、增量和进度，改业务后需要同步调整预期或还原示例值。

## 从 C# 创建 Actor 蓝图并访问场景组件

在 [ScanScreen](Managed/Game/ScanScreen.cs) 中，C# 用 `view.World` 创建真实的蓝图实例。切换 DLL 时复用当前 Actor 和组件，重新应用位置偏移、缩放和可见性。重置时用当前版本指定的类创建新对象，确认存在 `SignalMesh` 后再销毁旧对象。V1 指定球体 `BP_ScanTarget`，V2 指定立方体 `BP_ScanRelay`。

```csharp
if (view.World is { } world)
{
    var type = world.LoadActorClass("/Game/Orbit/Blueprints/BP_ScanTarget.BP_ScanTarget_C");
    var target = world.SpawnActor(type, new FVector(240.125, -5, 123.75));
    try
    {
        var mesh = target.FindSceneComponent("SignalMesh")
            ?? throw new InvalidOperationException("Missing SignalMesh");
        mesh.SetRelativeLocation(new FVector(0, 0, 40));
        mesh.SetRelativeScale3D(new FVector(1.5, 1.5, 1.5));
        mesh.SetVisibility(true);
        FVector center = mesh.GetComponentLocation();
    }
    finally
    {
        target.Destroy();
    }
}
```

- [ActorWorld](Managed/Bindings/ActorWorld.cs) 的生命周期和当前面板一致。仅在 UE 游戏线程调用。UIKit 验证程序没有 UE 世界，`view.World` 为 `null`。
- 使用完整的 `/Game/目录/资产名.资产名_C` 生成类路径。支持可实例化的 Actor 蓝图，保留原有 `SpawnTargetPoint`。类同步加载，在面板挂载期间由 UE 强引用。找不到类或类不可实例化会抛出 `TypeLoadException`。蓝图的默认碰撞策略等设置可能阻止生成。
- [原生注册表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitActors.cpp) 用弱引用跟踪创建的 Actor 和组件，通过挂载代数和不复用的序号识别对象。UE 从其他路径销毁 Actor 时，销毁回调会撤销登记。卸载时清理其余目标，释放类缓存。
- `GetClassPath()` 查询实际类路径。`GetRootComponent()` 返回根组件，`FindSceneComponent(name)` 按运行时名称区分大小写查找，缺失返回 `null`。支持 `USceneComponent` 及派生类共有的位置、缩放和可见性操作。设置位置和缩放采用相对坐标，查询返回世界值。父 Actor 销毁后，组件的 `IsValid()` 返回 `false`，读写抛出 `ObjectDisposedException`。
- 同一 Actor 的 C# 代理仍被引用时，`FindActor` 和 `GetOwner` 复用该实例。销毁后 `FindActor` 返回 `null`，旧引用的读写、重复销毁或作为另一个调用的参数都会抛出 `ObjectDisposedException`。未登记的外部 Owner 不归此注册表管理，查询会报告不支持。
- `FVector` 以三个 double 传递，位置单位为厘米。`SetActorLocation` 返回移动结果，可选 `teleport`。目前固定关闭 Sweep，没有暴露碰撞命中结果。接口还支持缩放、前向向量、碰撞开关、隐藏、Owner 设置和距离查询。

### 接入自己的蓝图

在 UE 编辑器中把 Actor 蓝图放入 [Content/Orbit/Blueprints](Content/Orbit/Blueprints)，或将其目录加入 [DirectoriesToAlwaysCook](Config/DefaultGame.ini)。这两个示例资产可用 [New-ScanBlueprints.ps1](Tools/Assets/New-ScanBlueprints.ps1) 重建，已有文件需要显式指定 `-Replace`。运行游戏不需要 Python。

如要沿用扫描示例，请使用可移动根组件和名为 `SignalMesh` 的可移动子组件。它们是扫描界面的约定，通用 `SpawnActor` 没有这两个要求。更改 [V2.cs](Managed/Versions/V2.cs) 中的 `TargetClass`，运行 `./Build-Patch.ps1`，切到 V2 后重置。前提是目标资产已随包烘焙。添加全新 uasset 需要另行烘焙和分发。当前未实现动态挂载资源包、任意蓝图变量或自定义蓝图函数调用。

## 如何自动生成

1. [OrbitPanel.h](Source/Orbit/OrbitPanel.h) 用 `UPROPERTY(meta=(OrbitBind))` 选择要导出的控件。[OrbitLayout.cpp](Source/Orbit/OrbitLayout.cpp) 以同名 FName 创建实际 UMG 实例。新增已支持类型的控件时，两处名字、类型要匹配。
2. [UHT 扩展](Tools/UhtExport/OrbitExport.cs) 运行于 UE 自带的 .NET 8 构建工具。它从 UHT 读取项目字段、UMG 公开方法、属性访问器和无参事件，写入 `Intermediate/Bindings/surface.json`。例如进度条 GetPercent 从属性访问器获得。
3. [Api.json](Tools/Generator/Api.json) 决定导出哪些方法。UMG 有 13 个方法、5 种按钮事件和 13 个控件。[ActorEmitter](Tools/Generator/ActorEmitter.cs) 为 11 个 AActor 方法和 6 个 USceneComponent 方法生成双端包装。另有 8 个固定入口负责类加载、实例化、查询与生命周期。试着在 USceneComponent 清单加入 `GetForwardVector` 后执行 `./Generate.ps1`。未知签名或重复选择会在生成时被拒绝。
4. [生成器](Tools/Generator/Program.cs) 输出 [C# 代理](Managed/Bindings/OrbitBindings.g.cs) 和 [C++ 函数表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl)。两端校验同一份接口指纹。生成物随项目保留，不要手改。
5. [OrbitBridge](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBridge.cpp) 按名字查找控件并保存弱引用。C# 仅拿到带挂载代数的句柄，读写通过 [WidgetHandle](Managed/Bindings/WidgetHandle.cs) 的 Cdecl 函数指针进入原生访问器。按钮走常驻 UObject，再由当前面板分发 C# 事件。

## 热更边界

[PanelSession](Managed/Host/PanelSession.cs) 持有共享状态并在事件返回后切换模块。[GameModule](Managed/Host/GameModule.cs) 从字节流加载新 DLL，每个版本单独使用可回收的 AssemblyLoadContext。新版本接入前检查程序集名称、版本和绑定指纹，使用状态副本和新的托管包装。成功后解绑旧回调并请求卸载。坏 DLL 被拒绝时旧版继续响应。UE 面板及原生按钮始终复用。

当前只支持单个活动面板、游戏线程、无参按钮事件和一组选定的签名。示例将 FText 转为普通字符串，未保留本地化键。控件布局、原生函数表、宿主和共享契约变化需重新构建。当前没有通用批量提交、方法差分或性能验证。仅运行可信本地 DLL，接口指纹不验证发布者。任意补丁的外部副作用和执行期间的故障没有通用回滚保证。

状态副本中保留了同一个 Actor 引用。补丁在 `Open()` 中对原生对象产生的副作用不会随状态副本一起回滚。建议把破坏性操作放在明确的游戏事件中，避免在换版初始化时销毁共享对象。

## 构建和复验

本机使用 UE 5.7.4、VS 2026 的 MSVC 14.44、Windows SDK 10.0.26100、.NET SDK 11.0.100 x64。默认 UE 根目录是 `C:\Program Files\Epic Games\UE_5.7`，可传入 `-Engine` 更改。入口地图为引擎自带的 Entry。

| 命令 | 用途 |
|---|---|
| `./Build.ps1` | 重新导出、生成、构建、打包、自动验证，然后把验证通过的 V2 附到演示目录 |
| `./Generate.ps1` | 单独扫描 UHT、生成双端代码 |
| `dotnet build UnrealBindings.slnx -c Release` | 编译 C# 解决方案，默认使用已生成的绑定 |
| `./Test-Generator.ps1` | 复测生成一致性、添加方法、UIKit 表隔离、重复成员、未知类型和 out 参数变化 |
| `./Build.ps1 -SkipUE` | 仅用于托管层改动。对比原生绑定和已打包 EXE 的哈希，再更新托管端并复验 |
| `./Verify.ps1` | 隔离一份现有包重新验证，默认不更新演示目录 |
| `./Report.ps1` | 重新生成最近一次通过的交互式报告 |

[最近一次运行路径](out/LastRun.path) 指向 `out/Test-*/Evidence`。打开 `report.html` 可逐步查看 28 张截图、进度、蓝图类、Actor 和组件读数。验证脚本在隔离包中先排除 Patch，经过真实的 Slate 命中测试、按下与抬起，先试损坏的 DLL，再在游戏运行中编译并投放 V2。对照进程号、7 个 UI 对象 ID、程序和资源哈希及每次切换后的弱引用。测试专用的主动 GC 只在设置 ORBIT_PROBE 的验证进程启用。

UE 通过世界遍历单独核对场景，`actors.txt` 和 `components.txt` 记录托管代理校验。第 10 步由 C# 销毁，第 23 步先由 UE 主动销毁，再点击重置。第 25 步在 V2 创建立方体，第 27 步切回 V1 继续控制同一组件。六次换版和三次重置均检查身份和有效性。退出前主动卸载面板，确认没有残留的受管目标。
