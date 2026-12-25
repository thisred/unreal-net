# PowerShift 的 UE 5.9 运行时绑定与验收

本轮以 `638a385` 为基线，沿用[上一轮的隔离工程与综合验收流程](Interop.md#如何验证)。在副本中增加的测试类和插件不进入示例。除非明确指出，数据来自 Win64。

## P0-1 公开运行时成员覆盖率

对未添加测试模块的 PowerShiftManaged 执行 `prepare`，打开工程下的 `out/Bindings/inventory.html`，选择“公开运行时成员”。选择“跳过”后可以按模块、声明类型、原因和签名缩小范围。选“其余类成员”可逐行检查排除依据。

| UE 5.9 初始基线 | 声明数 | 可调用、访问或订阅 | 仅可重写 | 跳过 | 覆盖率 |
|---|---:|---:|---:|---:|---:|
| 方法 | 12,776 | 8,587 | 68 | 4,121 | 67.21% |
| 属性 | 12,498 | 3,579 | 0 | 8,919 | 28.64% |
| 多播事件 | 464 | 461 | 0 | 3 | 99.35% |
| 公开运行时成员 | 25,738 | 12,627 | 68 | 13,043 | 49.06% |
| 全部类成员 | 36,942 | 12,632 | 130 | 24,180 | 34.19% |

分母取当前目标 UHT 扫描到的引擎和游戏运行时模块（不含 OrbitBridge）。统计公开头文件中的类直接声明的公开反射成员，每项只计一次。排除编辑器和开发专用、条件编译、废弃、接口声明、委托签名与非成员字段。C++ 公开但未对蓝图开放、缺少类型转换、模块依赖不符的成员仍计入分母。分子只计能调用、订阅或至少能读取的成员，覆盖入口和直接绑定不重复计数。这里不统计未反射 C++ API，也不代表这些入口都已实际执行。

在 `inventory.json` 中，`publicRuntime` 与 `publicKinds` 给出汇总，`modules[].publicRuntime` 可以按模块比较。`runtimeExclusions` 列出分母外原因，`runtimeGaps` 仅汇总分母内被跳过的成员。初始基线中最大三项为未对蓝图公开的字段 6,774 个、缺少参数转换 1,570 个、类型或父类不满足当前运行时筛选 914 个。全量的 12,632 项包含 3 个开发专用入口和 2 个废弃字段，故分子也有差异。

[跨模块测试](../../Tools/Tests/Test-ShiftModules.ps1) 额外加入公开非蓝图函数、正常可调函数、私有字段、编辑器字段和废弃函数，独立复算计数、百分比及原因总和，并运行 PIE。报告分类不参与 ABI 指纹计算。

## P0-2 在脚本和原生 API 之间传递对象

生成的原生基类有同类代理时，使用 `NativeView` 访问该 UE 实例，视图按脚本实例复用。例如技能在 `Override_K2_ActivateAbility` 中直接调用 `NativeView.GetAvatarActorFromActorInfo()`。Actor、UObject 或脚本子类传给需要对应原生代理的参数时，自动构造受检查的视图，空引用仍为空。原生视图的 `Target` 返回 AActor 或 UObject。

```csharp
if (GetController() == null) SpawnDefaultController();
if (GetController<AI.AAIControllerProxy>() is not { } controller) return;
if (controller.UseBlackboard(route.Blackboard, out var board) && board != null)
    controller.RunBehaviorTree(route.Tree);
```

显式选择视图用 `source.As<TView>()`。同一写法支持原生代理和标记了 `[BlueprintProxy]` 的生成类。组件可通过该方法访问蓝图代理，原生组件使用已有强类型。视图按创建时的世界和实例校验，类型错误抛出 `InvalidCastException`。隐式转换不保证任意 UE 对象能匹配所需类型。重复使用时保留局部变量即可，视图不会阻止 UE 回收对象。

[巡逻与技能](../../Samples/PowerShiftManaged/Managed/AShiftSentinel.cs)、[存档](../../Samples/PowerShiftManaged/Managed/UShiftRecord.cs) 和 [UMG](../../Samples/PowerShiftManaged/Managed/UPowerSummary.cs) 使用上述 API。跨模块测试同时验证同一对象、空值、错误类型和组件蓝图代理。
