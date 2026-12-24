# UnrealBindings 实测笔记　｜　Power Shift

两个工程各自构建。原生版用 C++ 实现输入与交互，托管版从通用 OrbitBridge 插件取得本地玩家、按键和物理查询结果，再用 C# 操作物理手柄。移植到其他游戏时，只需按[插件示例](../../README.md#用-c-读取按键检测命中和抓取物体)替换按键、标签和交互距离。

## 两版实现对照

| 任务 | 原生版 | 托管版 |
|---|---|---|
| 按键、射线、抓放和阻挡检测 | [PowerLab.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/PowerLab.cpp) | [APowerRules.Interaction.cs](../../Samples/PowerShiftManaged/Managed/APowerRules.Interaction.cs) |
| 判断过关、压板和重置 | [NativeRules.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/NativeRules.cpp) | [APowerRules.cs](../../Samples/PowerShiftManaged/Managed/APowerRules.cs) |
| 判断门洞安全，平滑升降门板 | [NativeGate.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/NativeGate.cpp) | [APowerGate.cs](../../Samples/PowerShiftManaged/Managed/APowerGate.cs) |
| 房间、设备、物理箱和编辑器预览 | [Facility.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/Facility.cpp) | [设备布局](../../Samples/PowerShiftManaged/Managed/FacilityDevices.cs)、[运行时组件](../../Samples/PowerShiftManaged/Managed/APowerRules.Facility.cs)、[预览导出](../../Samples/PowerShiftManaged/Managed/FacilityPreview.cs) |
| 灯带、按钮、门和压板反馈 | [PowerLab.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/PowerLab.cpp) | [APowerRules.Visuals.cs](../../Samples/PowerShiftManaged/Managed/APowerRules.Visuals.cs) |
| 准星、交互提示和结算界面 | [ShiftHUD.cpp](../../Samples/PowerShiftNative/Source/PowerShiftNative/ShiftHUD.cpp) | [APowerRules.Hud.cs](../../Samples/PowerShiftManaged/Managed/APowerRules.Hud.cs) |

托管项目的 [Source](../../Samples/PowerShiftManaged/Source/) 只需 UE 模板的 3 行模块入口。`[ActorDefaults]` 保留原生根组件名、标签和脚本 Tick 分组，`[ActorClassProperty]` 接收原有的蓝图子类选择。

## 一帧交互怎么走

1. [APowerLab.cs](../../Samples/PowerShiftManaged/Managed/APowerLab.cs) 从 `BP_Calibration` 取出规则与门的蓝图类，在物理模拟前调用规则 Actor 的 `TickLab`。[AShiftPlayer.cs](../../Samples/PowerShiftManaged/Managed/AShiftPlayer.cs) 定义角色与相机默认值，控制器用 `AddRuntimeInputMapping` 创建 WASD、鼠标和退出动作。移动和视角在 Enhanced Input 同帧转发，E/R 由 `UpdateLab` 读取。
2. C# 用 [LineTraceSingleByChannel](../../Managed/Bindings/WorldQueries.cs) 忽略玩家，只检查第一个阻挡组件。按钮由组件标签区分，箱子从标记为 `PowerShift.Lab` 的关卡 Actor 上查找。`Contacts` 和 `Interaction` 决定事件和提示，`Step` 更新关卡状态。默认交互距离为 280 厘米。
3. 物理手柄通过 `AddComponent<UPhysicsHandleComponent>()` 创建。持有时先扫掠盒体，再检查目标落点是否被阻挡。两项查询都忽略玩家和正在搬运的箱子。切换 DLL 后，C# 通过 `GetComponent<UPhysicsHandleComponent>()` 复用规则 Actor 上的手柄。
4. 松手后，箱子需要落稳 150 毫秒才能持续供电。C# 更新场景材质和 HUD，[UpdateDevices](../../Samples/PowerShiftManaged/Managed/APowerRules.Devices.cs) 根据状态变化播放音效并驱动门。门脚本通过 `SetActorLocation` 移动根组件。现有老签名不执行扫掠，其他项目需要命中信息时可以使用 `SetActorLocation(position, out var hit)`。

PowerShiftManaged 使用 UE 5.9 自动发现组件，无需维护 `Managed/Api.json`。本次生成扫描 2047 个世界方法，42 项必选、1735 项自动绑定、270 项跳过。空项目可用 [Test-WorldQueries.ps1](../../Tools/Tests/Test-WorldQueries.ps1) 独立验证查询和物理手柄。

## 这次已修的兼容性问题

| 观察到的问题 | 处理方式 | 验证 |
|---|---|---|
| UE 5.7 版 UHT 工具链写死 .NET 8 SDK | [Export-Uht.ps1](../../Export-Uht.ps1) 读取 UBT 的目标框架，选择引擎自带匹配 SDK，适配 5.9 的清单位置 | 5.9 使用 .NET 10 生成绑定，业务程序集仍为 .NET 11。另用 5.7 模板验证过 generate |
| 新建工程默认使用 5.7 目标配置 | [CLI](../../Tools/CLI/Project.ps1) 的 init 接受显式 -Engine，按 5.9 写 V8 和 Unreal5_9 | 两版本初始化检查，5.9 工程构建通过 |
| 原生插件和编辑器扩展碰到引擎 API 变化 | 对 Actor 生成前回调、委托调用、枚举设置与结构体字段构造做版本适配 | 5.9 的编辑器模块和 Shipping 均成功链接，未对旧引擎跑全套回归 |
| 烹饪时 Landmass 的预览材质依赖编辑器资源 | 两个示例仅在自己的 DefaultGame.ini 中排除未使用的地形画笔材质目录 | 两版 BuildCookRun 通过，无需改引擎 |

### 一项本次设计带来的额外成本

原生版和两个工程的蓝图测试仍可用 `Advance(int)`。低 16 位存事件，高位存毫秒。托管版主循环通过 `UpdateLab` 和 `AdvanceFrame` 传递具名参数。两版仍按帧取整到毫秒。托管工程的 [C# 回放](../../Samples/PowerShiftManaged/Managed/APowerRules.Walkthrough.cs) 与规则共用常量，跨版本对照时仍需维持两份示例的事件和状态位兼容。

## 插件更新后的验证

- [场景检查](../../Samples/PowerShiftManaged/Tests/CheckFacility.py) 在编辑器和单人 PIE 分别核对 300 个组件，包含 28 组建筑实例、9 个标牌、17 盏灯、245 个设备节点和 1 组线槽实例。建筑的 1685 个实例中有 56 个参与阻挡。最新的 Win64 Shipping 回放保留截图，在箱子压板时完成 V1 → V2 → V1，通关并重置至 `step=44`。
- UE 5.7 的 FirstGame 空项目通过了查询、移动命中、物理抓放和失效引用检查。V1、V2 和回退的 V1 在同一进程内依次执行，保留同一 UE Actor。
- UE 5.9 的托管示例通过单人 PIE 的 49 项检查和 [Win64 Shipping 回放](PowerShiftManaged/GameplayBindings.txt)。箱子压板期间完成 V1 → V2 → V1，随后通关并重置。这次回放关闭了声音与截图。

## 初版 MCP 与验证证据

- Epic Launcher V2 的 UE_5.9 条目标记安装完成。引擎实际版本来自 Build.version 和服务握手，均为 5.9.0-61469031。
- 先在隔离空工程显式启动官方 ModelContextProtocol 服务，连接本机回环地址。initialize 返回 unreal-mcp，协商协议 2025-06-18。依次调用 tools/list、list_toolsets 和编辑器 Python 工具。首次无渲染实例不能编译材质，切换到有渲染的离屏编辑器后完成生成。
- 随后分别连接两个游戏工程的编辑器，创建蓝图、配置类引用、保存关卡、重开查询并执行单人 PIE。临时服务已随测试编辑器退出。没有改动用户此前打开的 5.7 编辑器工程。官方接入方式见 [Epic 的 Unreal MCP 文档](https://dev.epicgames.com/documentation/unreal-engine/unreal-mcp-in-unreal-editor)。
- [原生回放](PowerShiftNative/Walkthrough.txt) 与 [托管回放](PowerShiftManaged/Walkthrough.txt) 记录通关后重置结果。托管版在同一个 PID 40100 中收到 V2 和 V1 两次应用成功的响应，随后带着仍被箱子压住的板完成通关。V2 的设计差异为松板延迟从 120 调到 200 毫秒，这轮热更测试侧重状态延续，没有额外计量 V2 的实际松板时长。
- 在开发中，最初的自动回放要求走到终点线后 50 厘米，但过线后角色已经锁定，导致测试等待超时。改为按实际的通关标志判定，保留游戏中的结算锁定。最终另用 [原生入口](PowerShiftNative/Launcher.txt) 和 [托管入口](PowerShiftManaged/Launcher.txt) 再跑一次无热更通关。

[返回试玩指南](README.md)
