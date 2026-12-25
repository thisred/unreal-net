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

## P0-2 精确的原生对象类型

对于本次 UHT 目标中可见的运行时类，自动代理现在保留对象和 Actor 子类的完整脚本路径。组件使用已有的组件包装类型。普通对象和 Actor 使用 `Orbit.Bindings.Native.<模块>.<类名>Proxy`。包装器的 `Target` 是原始托管对象，包装器本身不阻止 UE 回收实例。

```csharp
var anim = character.GetMesh().GetAnimInstance();
var owner = anim?.TryGetPawnOwner();
var screen = widgetComponent.GetUserWidgetObject();
```

签名约束由生成器写入调用描述，UE 在进入函数前对声明和实际实现分别核对。即使输入为空，也不能把另一类型的参数声明当作匹配。声明某个基类的引脚可传入其实例或派生实例。编辑器和 Shipping 的两端协议都更新到 v9，使用旧 SDK 的项目需要运行一次 `prepare`，发行时重新构建。

复用上述 ShiftModules 验收。项目 UObject 的具体类属性、函数返回值和空值通过，插件 Actor 的参数和返回保持对象身份，原生组件通过生成接口及手写代理来回传递。故意让代理把 AShiftBeacon 引脚声明为 AShiftReceiver，传入 null，检查 UE 调用次数保持不变。动画和 UMG 三个示例调用已检查生成签名，实际业务行为在各自专题验收。

## 后续验收顺序

- P0-3 到 P0-4 扩展值类型与容器、委托与接口。
- P0-5 到 P0-8 依次覆盖函数库与世界上下文、原生基类、原生事件及覆盖报告。
- P1-1 到 P1-3 验证蓝图资产生成、编辑器动态注册与 UI。
- P1-4 到 P1-8 验证动画、AI、技能、特效与存档、异步调用。
