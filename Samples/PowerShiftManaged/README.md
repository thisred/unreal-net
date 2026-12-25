# Power Shift · UnrealBindings 版

这个项目和 [C++ 版](../PowerShiftNative/) 使用同一份[三间房设计](../../Docs/PowerShift/Rooms-01-03.md)。从 [APowerRules.cs](Managed/APowerRules.cs) 的 `AdvanceFrame` 看关卡规则，从 [GameEntry.cs](Managed/GameEntry.cs) 看宿主版本和绑定校验。

关卡和测试代码全部在 [Managed](Managed/) 中。[Source](Source/) 沿用 CLI 模板，唯一的 C++ 文件是 [3 行模块入口](Source/PowerShiftManaged/PowerShiftManaged.cpp)。插件在构建时生成 UE 的反射类和原生调用，示例无需编写游戏 C++ 或维护 `Managed/Api.json`。

## 在编辑器里玩

使用 Windows x64、UE 5.9、UE 的 MSVC 工具链、.NET 11 x64 SDK 和 PowerShell 7.2+。在仓库根目录执行以下命令。第一行改为本机安装目录。

```powershell
$engine = 'C:\Users\K\Epic Games\UE_5.9'
$game = './Samples/PowerShiftManaged'
./unreal-net.ps1 compile $game -Engine $engine -Open
```

本示例只需通用的 OrbitBridge 插件。升级 SDK 后关闭原编辑器并重新运行上面的 `compile`，无需复制其他示例的源码。

编辑器中选择单人 PIE。`compile` 会判断是否需要执行 `prepare` 生成插件、C++ 反射声明和本地 CLR。成功后可打开项目内 `out/OpenEditor.lnk` 重建，或直接打开已有编译产物所对应的 `.uproject`。

## 体验巡逻、技能与战斗

在现有 Win64 打包版后加 `-ShiftChallenge`，或者启动编辑器时传入该参数再进入单人 PIE。第一间房增加一个往返巡逻的扫描单位，玩家靠近时激活短时技能。通关面板显示次数和最佳用时。默认启动保留原解谜路线，不写挑战存档。

加 `-ShiftCombat` 可在第一间房开启单人战斗。完成上面的编译后，也可以在编辑器关闭时从仓库根目录直接启动战斗版。

```powershell
& "$engine/Engine/Binaries/Win64/UnrealEditor.exe" "$((Resolve-Path $game).Path)/PowerShiftManaged.uproject" -ShiftCombat
```

- 瞄准无人机，出现 LOCKED 后按住鼠标左键。命中时准星旁出现 HIT，无人机后仰，中央镜片闪白。打中三次即可继续三间房解谜。
- 红色瞄准线出现后有 1.35 秒预警。看到倒计时或听到加速的提示音时按住鼠标右键，等蓝色 PULSE BLOCKED 出现后再松开还击。举盾期间无法射击。
- 初始生命值为 30。第一次未格挡时，屏幕边缘闪红，出现 −19 HP，剩余 11 点生命值。再中一次会倒下，按住 R 一秒重新挑战。

[Combat](Content/PowerShift/Combat/) 已包含骨骼网格体、材质和五种音效。模型源文件由 [MakeSentinel.py](../PowerShiftShared/MakeSentinel.py) 在 Blender 5.x 后台生成。需要重做美术时，在测试副本中把 `SHIFT_ART_DIR` 环境变量指向包含 `SK_Sentinel.fbx` 的目录，通过 UE 5.9 的 `-run=pythonscript -AllowCommandletRendering -RenderOffscreen` 运行 [ImportSentinel.py](../PowerShiftShared/ImportSentinel.py)。脚本会生成音效并覆盖同名资产。

从仓库根目录运行下面的命令，可在已有打包版上用专用的测试目录验证战斗失败、重试、格挡、胜利、挑战通关、同进程版本切换、UE 存档和包含 UMG 的截图。

```powershell
./Samples/PowerShiftShared/Test-Play.ps1 -Project ./Samples/PowerShiftManaged -Edition Managed -Challenge -HotReload
```

查看[绑定和验收说明](../../Docs/PowerShift/Interop.md)，了解行为树、动画通知、GAS、主资源和异步调用的用法与边界。

## 哪些改动只写 C#

| 要改的行为 | 修改位置 |
|---|---|
| 房间尺寸、墙面、路标、顶灯与碰撞范围 | [FacilityLayout.cs](Managed/FacilityLayout.cs) 的 `Build`、`BuildBay`、`BuildCorridor` |
| 门、开关、灯带、压力板、箱子的形状、位置与标签 | [FacilityDevices.cs](Managed/FacilityDevices.cs) 的 `BuildDevices` |
| 组件挂接、按钮碰撞、箱子质量与旋转锁定 | [APowerRules.Facility.cs](Managed/APowerRules.Facility.cs) 的 `BuildArchitecture` |
| 通电动画、按钮下压、压力板反馈、提示闪烁 | [APowerRules.Visuals.cs](Managed/APowerRules.Visuals.cs) 的 `UpdateVisuals` |
| 房间进度、准星、交互提示、重置进度 | [APowerRules.Hud.cs](Managed/APowerRules.Hud.cs) 的 `PresentHud` |
| 结算面板、进度条、重玩按钮 | [UPowerSummary.cs](Managed/UPowerSummary.cs) |
| 巡逻、动画、扫描技能、Niagara 和异步等待 | [AShiftSentinel.cs](Managed/AShiftSentinel.cs) |
| 无人机悬浮、瞄准线、发光和受击动作 | [AShiftSentinel.Visuals.cs](Managed/AShiftSentinel.Visuals.cs) |
| 射击、脉冲预警、护盾和战斗状态 | [APowerRules.Combat.cs](Managed/APowerRules.Combat.cs) |
| 挑战完成次数和最佳成绩 | [UShiftRecord.cs](Managed/UShiftRecord.cs) |
| E/R 输入、相机射线、物理手柄、放置阻挡和吸附 | [APowerRules.Interaction.cs](Managed/APowerRules.Interaction.cs) 的 `UpdateLab` 和 `Carry` |
| 感应区、房间分界、落板速度和高度、箱子越界 | [APowerRules.cs](Managed/APowerRules.cs) 的 `Contacts` |
| 可用按钮、拾取与放下条件、提示触发范围 | 同文件的 `Interaction`，提示和按键共用同一份判定 |
| 通电、落稳、松板延时和重置 | 同文件的 `Step` |
| 胶囊体、角色移动、相机、WASD、鼠标和退出 | [AShiftPlayer.cs](Managed/AShiftPlayer.cs) 的角色默认值和控制器映射 |
| 蓝图门驱动、玩家重置、通关输入锁和音效 | [APowerRules.Devices.cs](Managed/APowerRules.Devices.cs) 的 `BuildLab` 和 `UpdateDevices` |
| 44 步自动回放和截图 | [APowerRules.Walkthrough.cs](Managed/APowerRules.Walkthrough.cs) |
| 门的升降曲线、行程和防夹响应 | [APowerGate.cs](Managed/APowerGate.cs) 的 `Drive` 和 `UpdateMotor` |

`UpdateLab` 在物理模拟前读取玩家和箱子状态，检测交互目标，执行抓放并更新场景和 HUD。`AdvanceFrame` 处理采样值，`Advance(int)` 供原有蓝图和 [PIE 回归](../PowerShiftShared/TestRules.py) 调用，两者共用 `Step`。

项目使用插件生成的 `OrbitPlayerGameMode`，自动选择 `AShiftPlayer`、`AShiftController` 和 `AOrbitHUD`。[APowerLab.cs](Managed/APowerLab.cs) 是 `BP_Calibration` 的父类，保留了原有的 `Facility` 根组件、关卡标签、交互距离和灯光倍率。`RulesClass`、`GateClass` 从关卡实例读取蓝图选择。`Tick` 在物理模拟前调用规则脚本，状态变化后通知 `OnCircuitChanged`。蓝图仍可调用 `RestartChamber`。角色和相机默认值可以在停止 PIE 后用「编译 C#」更新。WASD 和鼠标由增强输入系统同帧处理，E 和 R 在 C# 中读取原始键状态。

移动压力板时，同步修改 `BuildPad` 的位置、`Contacts` 的判定范围、`PadCenter` 的吸附点和 `UpdateVisuals` 的下压位置。状态位集中定义在 [APowerRules.cs](Managed/APowerRules.cs)，回放直接使用相同常量。

第一间进入感应区即保持开门。第二间按下圆钮后等待 250 毫秒通电。第三间玩家站上压力板或放开的箱子稳定落板 150 毫秒都能开门，通关时需要箱子继续压板。谜题状态、计时和灯带动画进度用 `UProperty` 保存在 UE Actor 上，换版时能继续沿用。

## 场景生成与预览

[FacilityPlan.cs](Managed/FacilityPlan.cs) 汇总建筑和设备布局。1,685 个建筑方块按材质与碰撞设置分成 28 批，5 段线槽单独成批。加上 9 块文字牌、17 盏点光源和 245 个设备组件，共 300 个 `FacilityPart` 组件。示例使用 SDK 自动发现的 UE 5.9 接口，无需创建 `Managed/Api.json`。

**编辑器预览**使用同一份 C# 布局。`prepare` 或编辑器的「编译 C#」会调用 [APowerLab.cs](Managed/APowerLab.cs) 的 `[EditorPreview]` 工厂，用 [FacilityPreview.cs](Managed/FacilityPreview.cs) 导出 `Intermediate/UnrealNet/Facility.preview`。成功编译后，当前关卡的预览会按实例的 `LightScale` 自动刷新。无需单独的预览工程，也无需手动编辑或打包预览文件。

项目的五个 C# Actor 均可由编辑器描述。原地图里的 `BP_Calibration`、`BP_Rules` 和 `BP_Lift` 保留原生父类和资产路径。修改工厂内容不需要重建原生类。如果修改反射布局时已加载了原生实例，编辑器会阻止替换，按提示关闭编辑器并执行 `prepare`。

**开始游戏**时清除临时预览。`BuildArchitecture` 通过 `PowerShift.Lab` 找到关卡，在第一次物理模拟前创建所有组件，最后启用箱子的物理模拟、旋转锁定和连续碰撞检测，设置质量为 12 kg。热更新沿用场景组件与动态材质。改完布局后先停止 PIE，编译 C#，再重新打开地图或重新执行构造脚本来刷新预览。

[DefaultEngine.ini](Config/DefaultEngine.ini) 中的 `PackageRedirects` 让已有地图和蓝图能从 `/Script/OrbitBridge` 解析旧的 `/Script/PowerShiftManaged` 引用。此项目的游戏模块已无原生反射类。含其他原生类的项目应按实际迁移范围设置重定向。

在 `Calibration` 地图的编辑器世界和单人 PIE 场景加载完成后，分别用 UE Python 运行 [CheckFacility.py](Tests/CheckFacility.py)。脚本检查组件数量、挂接、碰撞、箱子质量及重复构建，PIE 还会核对玩家与控制器类型、相机、移动速度、四个门和八个声音资产，成功时输出 `POWER SHIFT FACILITY PASSED Editor` 或 `POWER SHIFT FACILITY PASSED PIE`。

在隔离副本上运行[整体验收](../../Docs/PowerShift/Acceptance.md#p0-6原地图和打包回放)可自动执行这两个场景以及 `TestRules.py`。

## 对照一次热更新

**开发期方法更新**　在单人 PIE 中打开 [APowerRules.Hud.cs](Managed/APowerRules.Hud.cs)，把 `PresentHud` 里的标题 `"POWER  SHIFT"` 改成 `"LIVE  TEST"`。保存后点「工具 → C# · Unreal .NET → 编译 C#」。下一次绘制时标题会变化，脚本对象、私有字段和当前关卡进度保留。改回原文后可以再次更新。此操作不切换 `GAME_PATCH`，不触发 `OnReload`。停止播放后再点一次「编译 C#」才会更新下次 PIE 使用的 DLL。

**整包替换**　在第三间放箱压板，确认门保持开启。无需修改代码，点「手动热更 → 替换 C# DLL」，保留当前关卡与箱子，再取走箱子并离开压力板。预置的 `GAME_PATCH` 把松板延迟从 120 毫秒调到 200 毫秒。想更直观地观察时，可把当前生效分支的延迟临时改为 1000 毫秒并点「编译 C#」。用「恢复 C# 原版」回到上次编译的 V1。修改反射声明时，按「编译 C#」的提示停止播放或运行 `prepare`。

在上述 PowerShell 会话中可用以下命令打包并从独立的开发会话验证换版。默认打包路径是 `out/Package/Windows/`。

```powershell
./unreal-net.ps1 build $game -Engine $engine
./unreal-net.ps1 run $game
./unreal-net.ps1 hotfix $game
./unreal-net.ps1 hotfix $game -Restore
./unreal-net.ps1 stop $game
```

直接运行打包的游戏即可游玩。`run` 额外开启仅供本机开发的补丁通道，供 `hotfix` 和 `stop` 使用。仓库的 `verify` 只检查原始 FirstGame 模板。

打包并退出游戏后，可从仓库根目录运行 44 步自动回放。回放由 `-ShiftTest` 启用，通过 `SendInputKey` 向本地控制器发送 W、E 和 R，按检查点行走、转动相机。进度随 `AActor<TState>` 跨热更保留，截图和结果保存在 UE 的 `Saved/ShiftTest`。脚本在箱子压板时切换 V1 → V2 → V1，成功时输出 `PASS step=44`。

```powershell
./Samples/PowerShiftShared/Test-Play.ps1 -Edition Managed -HotReload -Engine $engine
```

## 版本适配

UE 5.9 的头文件工具运行在随引擎安装的 .NET 10 上，游戏使用打包到项目的 .NET 11。仓库 [Export-Uht.ps1](../../Export-Uht.ps1) 读取 UnrealBuildTool 的运行时配置，选择匹配的 SDK 并按引擎版本定位清单。需要新建空项目时，`./unreal-net.ps1 init ./MyGame -Engine $engine` 会为 5.9 设置 V8 构建规则和 Unreal5_9 头文件顺序。
