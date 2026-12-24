# Power Shift　｜　双版本试玩与开发记录

这是两个独立的 UE 5.9.0 第一人称游戏工程。三个房间连在一张地图中，首次探索预计 2–3 分钟。**建议先玩原生版，再在托管版试一次运行中换版。** 两版的关卡、美术、操作、声音一致，左上角显示 C++ 或 C#。

[打开七组实机截图对照](Review.html)　·　[设计图](Rooms-01-03.svg)　·　[原始设计与资源清单](Rooms-01-03.md)　·　[库的使用反馈与改进](Bindings.md)

![原生版第二间的圆形按钮、地面线路和出口](PowerShiftNative/02-Circuit.png)

## 本机直接运行

| 版本 | 已验证的 Windows 入口 | UE 工程 | 查看代码 |
|---|---|---|---|
| 原生 | [PowerShiftNative.exe](../../Samples/PowerShiftNative/out/Package/Windows/PowerShiftNative.exe) | [PowerShiftNative.uproject](../../Samples/PowerShiftNative/PowerShiftNative.uproject) | [规则](../../Samples/PowerShiftNative/Source/PowerShiftNative/NativeRules.cpp) · [门](../../Samples/PowerShiftNative/Source/PowerShiftNative/NativeGate.cpp) |
| 托管 | [PowerShiftManaged.exe](../../Samples/PowerShiftManaged/out/Package/Windows/PowerShiftManaged.exe) | [PowerShiftManaged.uproject](../../Samples/PowerShiftManaged/PowerShiftManaged.uproject) | [规则](../../Samples/PowerShiftManaged/Managed/APowerRules.cs) · [门](../../Samples/PowerShiftManaged/Managed/APowerGate.cs) |

本机也可以打开 [Power Shift 启动目录](../../out/PowerShift/)。游戏包本身不需要启动编辑器。移动游戏时请复制对应的整个 `Windows` 文件夹。编译产物位于各工程的 `out`，不随 Git 源码分发。

**WASD** 移动，**鼠标** 观察，**E** 交互、拿起、放下。长按 **R** 一秒重置当前房间，通关后长按 **R** 从第一间重玩。**Esc** 退出独立游戏。提示文字和场内标牌使用英文。

<details>
<summary>卡关时再看解法</summary>

1. **Orientation / 转角**　顺右箭头绕过隔墙，移动到门前，门会升起。
2. **Circuit / 常亮**　沿灰色断线找橙色按钮，靠近并对准圆钮按 E。线路一段段变亮，门会一直开着。
3. **Counterweight / 替身**　踩板能开门，离开后门会关上。按右侧储物柜的圆钮，对准箱子按 E。转身搬回入口，接近地面方框，看到 `Place on pad` 时再按 E。离开后若灯带仍亮着，就可以走到出口了。手持时若提示 `Blocked`，先离开墙边。

</details>

## 从编辑器学习

用 UE 5.9 打开任意工程。启动图是 `/Game/PowerShift/Calibration`，单人 Play 即可运行。大纲中选择 `Power Shift  |  Calibration` 可查看交互距离、灯光倍率、门类和规则类。在内容浏览器打开 `PowerShift/Blueprints`，重点看这三个蓝图。

- **BP_Calibration** 组合房间、设备和两种类引用。原生版使用 [Architecture.inl](../../Samples/PowerShiftNative/Source/PowerShiftNative/Architecture.inl)。托管版的 [建筑布局](../../Samples/PowerShiftManaged/Managed/FacilityLayout.cs) 和 [设备布局](../../Samples/PowerShiftManaged/Managed/FacilityDevices.cs) 同时用于编辑器预览和运行时创建。两个工程可单独编译。墙地板等静态形状用实例化网格合并绘制。
- **BP_Rules** 是持续存在的规则 Actor。进入游戏后查看 `StateFlags` 和计时值，观察人、箱子同时压板再拿起箱子时的状态。托管版父类由本库从 C# 生成。
- **BP_Lift** 定义门的行程和时长。试着把 `CloseSeconds` 从 0.55 调到 1.5，编译后再踩一次第三间的板。出口 D3 的开启时长由关卡单独设为 0.4 秒。

[ShiftPlayer.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/ShiftPlayer.cpp) 负责 Enhanced Input 与相机。[PowerLab.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/PowerLab.cpp) 的 Tick 从相机射线、角色和物理箱收集状态，调用规则 Actor，再按返回值驱动抓取、灯带和门。用 [Facility.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/Facility.cpp) 对照场景组件、动态材质和光照。托管版的 [UpdateLab](../../Samples/PowerShiftManaged/Managed/APowerRules.Interaction.cs) 直接调用 SDK 读取 E/R 和执行射线、抓放及放置检测。两边的桥接边界见[使用反馈](Bindings.md)。

## 重建和回归

Windows PowerShell 7.2+，MSVC、Windows SDK、UE 5.9。托管工程还需要 .NET 11 SDK。以下命令从仓库根目录运行。首次从 Git 获取时，先执行托管工程的 `prepare`，它会把本库生成到该工程中。编译前关闭对应项目的编辑器。

```powershell
$ue = Join-Path $HOME 'Epic Games/UE_5.9'
$native = (Resolve-Path ./Samples/PowerShiftNative/PowerShiftNative.uproject).Path
& "$ue/Engine/Build/BatchFiles/Build.bat" PowerShiftNativeEditor Win64 Development "-Project=$native" -WaitMutex
./unreal-net.ps1 prepare ./Samples/PowerShiftManaged -Engine $ue
```

按顺序打出两套 Shipping 包，再跑自动化。两次打包共享同一引擎的 AutomationTool，不能同时运行。

```powershell
./Samples/PowerShiftNative/Package.ps1 -Engine $ue
./unreal-net.ps1 build ./Samples/PowerShiftManaged -Engine $ue
./Samples/PowerShiftShared/Test-Play.ps1 -Edition Both -HotReload -Engine $ue
```

[Test-Play.ps1](../../Samples/PowerShiftShared/Test-Play.ps1) 从独立游戏启动回放。跑完后，查看 `%LOCALAPPDATA%\PowerShiftNative\Saved\ShiftTest` 或 `%LOCALAPPDATA%\PowerShiftManaged\Saved\ShiftTest` 下的 Result.txt 和截图。加 `-NoScreenshots` 可省去图像文件。托管版用 `-HotReload` 时，箱子压住压力板后暂停回放，同一进程中切到 V2 再切回 V1，然后继续离开房间。手动操作见[热更说明](../../Samples/PowerShiftManaged/README.md)。

## 通用插件更新后的验证

托管版在 UE 5.9 通过 49 项单人 PIE 检查和 [44 步 Shipping 回放](PowerShiftManaged/GameplayBindings.txt)，包括压板期间热更新、回退、通关和重置。原生版保留作对照。详见[插件实测笔记](Bindings.md)。

## 初版截图与验证记录

| 检查 | 原生 C++ | UnrealBindings C# |
|---|---|---|
| 编辑器重开后查询关卡 | BP_Calibration，319 个组件 | BP_Calibration，319 个组件 |
| 单人 PIE 自动门开到顶 | Z=268 cm | Z=268 cm |
| 开门过程中连续重置十轮 | 每轮角色回 X=120、门回 Z=0 | 同样通过 |
| 规则与门防夹检查 | 29 项通过 | 29 项通过 |
| Shipping 回放，含截图、开门中重置和通关重玩 | [通过，35.96 秒](PowerShiftNative/Walkthrough.txt) | [通过，37.24 秒，含两次热更](PowerShiftManaged/Walkthrough.txt) |
| Windows 根目录启动器再次回放 | [通过](PowerShiftNative/Launcher.txt) | [通过](PowerShiftManaged/Launcher.txt) |
| 本机整个 Windows 输出目录，未压缩 | 366.59 MiB | 450.09 MiB，含 .NET 运行时 |

测试机使用 Windows、RTX 4060、D3D11，UE 的构建版本为 5.9.0-61469031。画面为独立 Shipping 版 1440×810 的原始截图。[回放](../../Samples/PowerShiftNative/Source/PowerShiftNative/Walkthrough.cpp) 向 PlayerController 送入 W、E、R，使用角色移动组件沿检查点行走、自动转动相机，实际执行射线、物理抓取、开门、重置与结算。回放时长包含固定停顿和截图，不能用于推断语言性能。测试未覆盖真人鼠标手感与音效听感，自动测试期间使用了静音参数。

[规则检查](../../Samples/PowerShiftShared/TestRules.py) 在单人 PIE 刚开始、玩家尚未移动时通过编辑器 Python 执行。它对实际 BP_Rules 和 BP_Lift 调用函数，重点检查过早通关、重复按键、149/150 毫秒落稳、119/120 毫秒松板、双重占用、持物重置、箱子丢失和门洞防夹。新版托管工程还会检查 `AdvanceFrame` 的 20 个区域、提示和交互边界用例。请在 V1 原版运行。

## 资源从哪里来

没有引入第三方资源包或付费素材。墙面、门框、按钮、箱体、房号由 UE 自带 Cube、Cylinder 与自建几何组合，字体来自引擎。一个自制材质和八条原创声音的 uasset 在两工程中逐个核对过哈希。关卡与三个蓝图持有各自工程的父类引用，所以各自保存。

[MakeSounds.py](../../Samples/PowerShiftShared/MakeSounds.py) 生成原始 WAV。[MakeContent.py](../../Samples/PowerShiftShared/MakeContent.py) 在临时编辑器工程中生成材质、导入音效和建立起点。[Assemble.py](../../Samples/PowerShiftShared/Assemble.py) 在各自工程里创建派生蓝图与放置实例。成品已经随工程保存，日常打开或重新编译无需重复生成资源。
