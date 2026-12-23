# Orbit · UE 5.7 与 .NET 11

Orbit 是独立的 UE 5.7 示例。UE 原生 UMG 负责控件与雷达绘制，C# 订阅事件、保存扫描进度、更新文字和样式。游戏进程内使用一套本地 CoreCLR 11，调用按代码顺序立即生效。

Win64 Shipping 已跑通 UMG。另有 [iOS 接入和复验步骤](iOS/README.md)。iOS 原生 UIKit 验证程序复用插件的 CoreCLR 入口、生成的绑定和同一份 C# 业务，已在 ARM64 模拟器跑通。UE iOS 整包和 iPhone 签名部署仍需验证。

## 在 Windows 直接运行

启动 [Orbit.exe](out/Package/Windows/Orbit.exe)，或解压 [完整 Windows 包](out/Orbit-Win64.zip) 后运行根目录的 Orbit.exe。请保留同级 Engine 和 Orbit 目录。包内附带 x64 .NET 11，仍需要正常的 UE Windows 运行环境、显卡驱动和 VC++ 运行库。

1. 点击两次 **Scan**，信号从 0% 到 24%。
2. 点击 **Load V2 patch**。雷达变为紫色，标题变为 Pulsar sweep，信号仍为 24%，次数仍为 02。
3. 再次扫描得到 49%。点击 **Restore V1**，下一次扫描得到 61%。
4. 扫描到 100% 后按钮禁用，**Reset** 清零并恢复。重新启动从 V1 开始。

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

## 如何自动生成

1. [OrbitPanel.h](Source/Orbit/OrbitPanel.h) 用 `UPROPERTY(meta=(OrbitBind))` 选择要导出的控件。[OrbitLayout.cpp](Source/Orbit/OrbitLayout.cpp) 以同名 FName 创建实际 UMG 实例。新增已支持类型的控件时，两处名字、类型要匹配。
2. [UHT 扩展](Tools/UhtExport/OrbitExport.cs) 运行于 UE 自带的 .NET 8 构建工具。它从 UHT 读取项目字段、UMG 公开方法、属性访问器和无参事件，写入 `Intermediate/Bindings/surface.json`。例如进度条 GetPercent 从属性访问器获得。
3. [Api.json](Tools/Generator/Api.json) 决定导出哪些方法。首版为 13 个方法、5 种按钮事件和 13 个控件。给 UWidget 清单加入 `IsHovered` 可生成另一个 bool 查询。未知签名在生成时拒绝，新增类型转换需要同时扩展两端。
4. [生成器](Tools/Generator/Program.cs) 输出 [C# 代理](Managed/Bindings/OrbitBindings.g.cs) 和 [C++ 函数表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl)。两端校验同一份接口指纹。生成物随项目保留，不要手改。
5. [OrbitBridge](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBridge.cpp) 按名字查找控件并保存弱引用。C# 仅拿到带挂载代数的句柄，读写通过 [WidgetHandle](Managed/Bindings/WidgetHandle.cs) 的 Cdecl 函数指针进入原生访问器。按钮走常驻 UObject，再由当前面板分发 C# 事件。

## 热更边界

[PanelSession](Managed/Host/PanelSession.cs) 持有共享状态并在事件返回后切换模块。[GameModule](Managed/Host/GameModule.cs) 从字节流加载新 DLL，每个版本单独使用可回收的 AssemblyLoadContext。新版本接入前检查程序集名称、版本和绑定指纹，使用状态副本和新的托管包装。成功后解绑旧回调并请求卸载。坏 DLL 被拒绝时旧版继续响应。UE 面板及原生按钮始终复用。

当前只支持单个活动面板、游戏线程、无参按钮事件和一组选定的签名。示例将 FText 转为普通字符串，未保留本地化键。控件布局、原生函数表、宿主和共享契约变化需重新构建。当前没有通用批量提交、方法差分或性能验证。仅运行可信本地 DLL，接口指纹不验证发布者。任意补丁的外部副作用和执行期间的故障没有通用回滚保证。

## 构建和复验

本机使用 UE 5.7.4、VS 2026 的 MSVC 14.44、Windows SDK 10.0.26100、.NET SDK 11.0.100 x64。默认 UE 根目录是 `C:\Program Files\Epic Games\UE_5.7`，可传入 `-Engine` 更改。入口地图为引擎自带的 Entry。

| 命令 | 用途 |
|---|---|
| `./Build.ps1` | 重新导出、生成、构建、打包、自动验证，然后把验证通过的 V2 附到演示目录 |
| `./Generate.ps1` | 单独扫描 UHT、生成双端代码 |
| `dotnet build UnrealBindings.slnx -c Release` | 编译 C# 解决方案，默认使用已生成的绑定 |
| `./Test-Generator.ps1` | 生成后复测输出一致性、加方法、缺少成员和未知类型 |
| `./Build.ps1 -SkipUE` | 仅用于托管层改动。对比原生绑定和已打包 EXE 的哈希，再更新托管端并复验 |
| `./Verify.ps1` | 隔离一份现有包重新验证，默认不更新演示目录 |
| `./Report.ps1` | 重新生成最近一次通过的交互式报告 |

[最近一次运行路径](out/LastRun.path) 指向 `out/Test-*/Evidence`。打开其中的 `report.html` 可逐步查看 24 张实际截图、进度和按钮状态。验证脚本在隔离包中先排除 Patch，经过真实的 Slate 命中测试、按下与抬起，先试损坏的 DLL，再在游戏运行中编译并投放 V2。对照进程号、7 个 UE 对象 ID、程序和资源哈希及每次切换后的弱引用。测试专用的主动 GC 只在设置 ORBIT_PROBE 的验证进程启用。
