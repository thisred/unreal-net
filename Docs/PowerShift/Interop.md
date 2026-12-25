# UE 5.9 绑定扩展与验收

以 `3b65e90` 的 PowerShiftManaged 为基线。使用未设置项目级 `Managed/Api.json` 的独立副本，保留原地图和游戏代码。新增的 C++ 只用于模拟项目或插件已经提供的 UE 反射声明。用户调用这些接口只写 C#。

## P0-1 共享反射类型表

UHT、C# 源生成器和独立绑定生成器共用 [FrameCodec.cs](../../Tools/Generator/FrameCodec.cs)。同一条记录描述 UE 类型、C# 类型、读写方法和签名编号。引擎和外部模块已经拥有的直接包装继续优先，以保留参数检查和现有签名。未能直接生成的组件函数如能从 UHT 获得完整的反射签名，则复用 `BlueprintProxy` 的调用帧。方法名、参数方向、实际实现和返回类型在调用前检查，所有输出读取成功后才写回调用方。

在项目副本中执行下列命令。`-Clean` 会检查注入文件的哈希，只移除未被改动的测试输入。可连续复用同一个副本。

```powershell
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -Engine $engine -Prepared
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -Clean
```

验证插件组件 `UShiftRelay` 的自动绑定及手写代理。两次调用均往返中文字符串，分别将整数从 3 改为 4、从 4 改为 5，输出两个独立的整数数组。初次启用时新增了 75 个原有引擎和插件组件方法，测试组件的 Relay 另计。命中共享路径的条目在绑定报告中标作“共享反射调用”。该数字仅统计生成结果，不意味着已逐一执行这些方法。

## 后续验收顺序

- P0-2 到 P0-4 依次扩展原生引用、值类型与容器、委托与接口。
- P0-5 到 P0-8 依次覆盖函数库与世界上下文、原生基类、原生事件及覆盖报告。
- P1-1 到 P1-3 验证蓝图资产生成、编辑器动态注册与 UI。
- P1-4 到 P1-8 验证动画、AI、技能、特效与存档、异步调用。
