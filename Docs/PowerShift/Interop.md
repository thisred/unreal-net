# UE 5.9 绑定扩展与验收

以 `3b65e90` 的 PowerShiftManaged 为基线，在同一份独立副本中复用原地图，无需项目级 `Managed/Api.json`。绑定实现、引擎回调与 UE 验收包含原生代码。游戏逻辑在 [Managed](../../Samples/PowerShiftManaged/Managed/) 中，游戏模块只保留 [UE 启动入口](../../Samples/PowerShiftManaged/Source/PowerShiftManaged/PowerShiftManaged.cpp)。

## 如何验证

在 Windows 的源码仓库根目录运行。首次使用或升级插件需要 `prepare`，下方综合测试会自动执行。测试不修改正式工程，默认创建一次性副本，成功后清理。要保留截图，可用 `-Project` 指定一份位于 `out` 内、内容匹配当前提交的测试副本。

```powershell
$engine = Join-Path $HOME 'Epic Games/UE_5.9'
./Tools/Tests/Run-PowerShiftAcceptance.ps1 -Engine $engine -Phase All
./Tools/Tests/Test-SdkCompatibility.ps1
```

- 编辑器依次验证原关卡、冷重开、动画、异步加载、存档、技能、导航和方法增量更新。下文涉及额外测试类型、模块和蓝图的脚本在功能开发时单独运行。
- Shipping 回放原版和挑战模式，箱子压住压力板时在同一进程切至 V2 并恢复 V1，再通关并重置。挑战模式单独检查 UE 存档。独立游戏加 `-UnrealNetCaptureUI` 可在截图中保留 UMG。测试创建独立的 `-UserDir`，回放不接触常用存档。
- 在已有打包版上体验挑战模式，启动 PowerShiftManaged.exe 时加 `-ShiftChallenge`。保留原有关卡和通关规则，额外加载巡逻单位、GAS 扫描、Niagara 和成绩记录。

## 如何读覆盖率

最终 PowerShiftManaged 示例未注入临时模块。UE 5.9 的运行时清单统计到 209 个模块、52,975 条唯一声明，其中 36,942 条为类成员。可调用或访问的成员为 12,632 个，占 34.19%，包含自动生成的 12,590 个和指定的 42 个。此外还有 130 个仅支持重写，24,180 个跳过。全部跳过项均记录原因，主要包括未公开的字段和编辑器条件编译内容。这个比例描述本项目的生成范围，不能作为与其他插件的性能比较，也不意味着所有入口都已逐项运行。P0-8 的数据包含测试工程注入的额外声明。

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

## P0-3 原生枚举、结构体和容器

UHT 扫描公开运行时签名，按模块在 `Orbit.Bindings.Native` 下生成值类型。枚举保存原始整数，省略隐藏项、废弃项和占位上限。带标志位或无法求值的枚举暂不生成。自动结构体限于无父类、反射字段均公开且可读写的 `BlueprintType`。按字段名序列化，避免依赖原生偏移或对齐。只有反射字段参与转换。包含私有状态、特殊构造语义或隐藏资源句柄的类型需要专用绑定。

数组、Map、Set 分别映射为 `T[]`、`Dictionary<TKey, TValue>`、`HashSet<T>`。键支持 int、long、byte、string、FName 和可生成的枚举。结构体可持有集合，数组及字典值可引用结构体、Actor、组件和 UObject。签名校验包含集合参数，即使空集合也区分类型。每个新值参数的编码上限为 64 KiB。生成代理和手写 `[BlueprintMember]` 共用该约定。

```csharp
var rank = EShiftRank.Low;
var result = relay.TransformSamples(
    new Dictionary<FName, FShiftSample>
    {
        [new FName("First")] = new() { Rank = EShiftRank.High, Label = "原生", Changes = [3, 11] }
    }, ref rank, out var labels);
```

ShiftModules 用同一份 Map 输入，核对 UE 返回的结构体数组、64 位整数、双精度数、数组字段、枚举写回和字符串集合。还检查了空数组声明的类型不匹配、无效枚举、组件与 Actor 数组中的空项和实例身份。

## P0-4 接口调用

`TScriptInterface<IShiftPower>` 可用于 C# 反射函数和蓝图代理的输入、返回值、`ref` 及 `out`。调用帧保留 Actor、组件、UObject 各自的句柄类型。托管脚本绑定、原生接口地址和具体契约均须匹配。空引用使用 `default`，纯蓝图实现没有对应的托管实例。

`Tools/Tests/Test-ShiftInterfaces.ps1` 在 PowerShift PIE 里用两个充能器验证原生接口派发、属性选取、接口参数交换和空值。C# 代理调用 UE 函数，再回到托管实现，每次同时核对 `ref`、`out` 和返回对象身份。另用同一 Actor 的代理调用自身函数，验证同步回调。代理沿用蓝图调用的 16 层深度限制，退出后恢复外层调用状态。

## P0-4 动态委托和事件

公开 `BlueprintAssignable` 动态多播事件生成 `Subscribe事件名`，蓝图代理也可以调用 `SubscribeEvent("事件名", handler)`。原生函数的单播动态委托输入映射为 `DynamicDelegate`。接收者为同一游戏世界内的 Actor、组件或 UObject，回调需为和委托签名匹配的公开 UE 反射方法。业务脚本可直接用 `[UFunction]`，传入方法名时用 `nameof` 保留重命名检查。

```csharp
[UFunction] public void ReceivePulse(int amount) => _total += amount;
[UFunction] public int DoubleInput(int amount) => amount * 2;

// 在游戏线程订阅，离开作用域后只移除本次绑定。
using var listener = relay.SubscribeOnPulse(new(this, nameof(ReceivePulse)));
relay.SendPulse(6);
int answer = beacon.Evaluate(new(this, nameof(DoubleInput)), 11);
```

UE 保存弱对象引用和方法名。长时间订阅请保留返回的 `IDisposable`，在接收者退出时解除。重复绑定会被拒绝。签名不兼容的委托在调用原生函数前被拒绝。暂不接收任意 C# 闭包、委托类型返回值及 `ref/out` 委托。

ShiftModules 覆盖单播返回值、同 Actor 的同步多播回调、重复订阅、重复释放、解除后再广播以及签名不匹配时原生函数的执行次数。

## P0-5 静态函数库和 WorldContext

UE 公开运行时 `UBlueprintFunctionLibrary` 的同步静态方法按模块生成同名静态类。使用当前 `ActorWorld` 作为第一个参数。调用端据此选择游戏实例和句柄表。在 UHT 标记了 `WorldContext` 的方法中，插件在原始参数位置自动填入对应的 UWorld。

```csharp
using UE = Orbit.Bindings.Native.Engine;

var level = UE.UGameplayStatics.GetCurrentLevelName(World, true);
UE.UGameplayStatics.GetAllActorsWithTag(World, new FName("Shift.Modules.Beacon"), out var actors);
double value = UE.UKismetMathLibrary.Sqrt(World, 2.25);
```

调用前检查函数库类型、静态标记、参数方向和世界生命周期。忽略自定义 thunk、泛型占位引脚、网络调用和 Latent 函数。手写的直接包装与已有项目函数库继续可用。

ShiftModules 在 PowerShift 的 Calibration 地图上核对关卡名、世界时间、按标签返回的 Actor 数组、双精度平方根与 UTF-16 字符串长度。测试插件额外声明一个上下文位于参数列表中间的函数，核对传入的世界与关卡 Actor 所在世界一致。

## P0-6 自动发现原生父类

UHT 在当前目标的引擎和插件模块中查找公开、已导出的 Actor 与 UObject。C# 在 `Orbit.Bindings.Native.<模块>.Bases` 下选择同名抽象基类。生成器带入头文件、模块、插件和需保留的原生反射成员名。项目只会为实际用作父类的类型增加 UBT 依赖。现有 `Orbit.Bindings` 下带专用行为的基类仍然可用。

```csharp
using Roots = Orbit.Bindings.Native.Engine.Bases;

[UClass]
public sealed partial class ACheckpoint : Roots.ATargetPoint
{
    [UProperty(4, BlueprintReadWrite = true)]
    public partial int MarkerLevel { get; set; }

    public override void BeginPlay() => MarkerLevel += 3;
}
```

首次选择或更换原生父类需要 `prepare`。不要手改生成的插件。自动扫描排除 final、明确禁止派生、特殊 Outer、私有头文件、不可导出类型和依赖方向冲突的项目主模块。组件使用已有的组件继承路径。C++ 构造函数可见性、纯虚方法及可选插件的链接条件仍需由目标构建验证。候选列表不代表每个类型都已编译和创建过。

`Tools/Tests/Test-ShiftActorBases.ps1` 复用原静态网格与摄像机测试。派生 `ATargetPoint` 后在游戏中创建实例，检查 BeginPlay 和属性，再销毁 Actor。派生 `UCurveFloat` 后用引擎代理读取曲线值。跨插件用 `UGameplayEffect` 检查自动模块与插件依赖、实例创建和属性读取。

## P0-7 覆盖 UE 原生函数与事件

在 C# 类中键入 `override` 后查找 `Override_` 前缀。生成器通过 SDK 基类上的标记识别原始 UE 名称和签名，无需在 C# 覆盖方法上重复添加 `[UFunction]`。第一次添加或删除覆盖需要 `prepare`。修改已有实现的逻辑可沿用托管编译流程。

```csharp
[UClass]
public sealed partial class ACheckpoint : Orbit.Bindings.Native.Engine.Bases.ATargetPoint
{
    public bool Visited { get; private set; }
    public override float Override_GetLifeSpan() => 17.25f;
    public override void Override_ReceiveActorBeginOverlap(AActor? otherActor)
    {
        if (otherActor != null) Visited = true;
    }
}
```

普通反射虚函数覆盖原始 C++ 方法，`BlueprintNativeEvent` 覆盖其 `_Implementation`，`BlueprintImplementableEvent` 通过已有事件的 `ProcessEvent` 入口接收。脚本不可用时保留原生路径。只有 C# 实际覆盖的入口才会生成 C++ 代码。C# 基类中的占位方法返回默认值，调用它们不会调用 UE 的 Super。当前范围为游戏线程、已绑定实例和可精确转换的同步值参数，暂不包括任意非反射虚函数、RPC、可写引用和异步物理线程事件。

ShiftActorBases 用真实虚函数调用核对 `GetLifeSpan`，用角色的 `CanJump` 验证 `CanJumpInternal` 的返回值和调用次数，通过 UE 反射派发 `ReceiveActorBeginOverlap` 并核对实例身份。重叠测试直接派发事件，未模拟物理碰撞。

## P0-8 查看声明覆盖率和过滤原因

自动扫描项目运行 `generate` 或 `prepare` 后，从项目的 `out/Bindings/index.html` 进入 `inventory.html`。前者按调用入口统计，后者按运行时模块的 UHT 声明去重。可按状态、模块、类、声明类型和排除原因筛选，或搜索签名和 C# 名称。离线报告每页显示 80 条。

`inventory.json` 的 `members` 只统计类直接声明的函数、字段和事件，包括私有、废弃、带条件编译标记的声明。可直接访问与仅支持重写的入口分开计算，同一函数有两种入口只计一次。类、结构体和枚举单独列在 `kinds`，不计入成员百分比。`excludedModules` 列出未进入清单的模块。此范围限于该目标交给 UHT 的头文件，不覆盖普通 C++、预处理已移除的声明和未启用的插件。过滤信息不参与接口哈希。

UE 5.9 PowerShiftManaged 的 ShiftModules 验收包含临时的项目和插件声明。实测 53,009 条声明、36,969 个类成员，12,605 个可访问（34.10%），130 个仅支持重写、24,234 个跳过。验收逐行检查唯一性、跳过原因与合计，抽查编辑器字段、弃用方法、事件、静态函数及重写入口，并在 PIE 执行跨模块调用。统计代表生成范围，未逐一运行每个入口。

## P1-1 从项目蓝图生成 C# 代理

安装本版插件并完成一次 `prepare` 后，保存蓝图并运行下列命令。以后只修改蓝图签名时，可重新扫描再编译 C#，无需重编原生模块。

```powershell
./unreal-net.ps1 blueprints $Project -Engine $Engine
./unreal-net.ps1 compile $Project
```

`blueprints` 启动无界面的 UE 5.9 编辑器进程，从资产注册表读取已保存的 `/Game` 普通和常量蓝图。扫描只读取资产，命令退出时移除临时清单。结果写入项目的 `Managed/UnrealNetBlueprints.g.cs`，可随业务代码提交，供干净工作区第一次构建使用。重跑时相同内容保持原时间戳，发现手动改动或无关同名文件会停止。扩展代码请写在单独的 partial 文件里。

```csharp
using Orbit.Blueprints.PowerShift.Blueprints;

var lift = new BP_LiftProxy(gate);
lift.OpenSeconds = .5f;
float progress = lift.Drive(.125f, true, false, false);
```

资产注册表中的 `/Game` 用户枚举按 UE 整数值生成。用户结构体按 UE 字段名排序，只有全部字段都能编码与解码时才生成。数组、字典、集合以及已扫描的蓝图 Actor 和 UObject 引用可以出现在支持的成员签名中。缺少依赖、字段类型不支持时跳过整个结构体及其依赖项，并在生成日志中列出。字段名、枚举名称或类型更改后需要重新生成。

代理类按蓝图文件夹分命名空间，公开符合运行时访问规则的实例属性和同步函数，包含游戏父类的成员。读写权限、参数方向、对象约束仍由调用帧复核。原有 UObject、AActor、UActorComponent 和 USceneComponent 的直接类选择器继续使用专用槽位。蓝图结构体字段还可使用 FColor、TSubclassOf、TSoftClassPtr 和 TSoftObjectPtr。目标可以是已扫描的蓝图 Actor、蓝图对象、已生成的原生 Actor 或 UObject 代理以及已登记组件。例如，原生 Pawn 软类引用会生成 `TSoftClassPtr<APawnProxy>`。缺少可用代理时会跳过该类型。未启用的模块、蓝图私有成员、网络和 Latent 函数不自动导出。蓝图数据类型或命名冲突造成生成失败时，修复后重新扫描。

生成的用户结构体可直接用于 `UDataTable.TryGetRow<T>`。扫描会为蓝图结构体和枚举生成布局指纹，覆盖字段顺序、内部名称、类型、软引用目标、嵌套值和枚举项。读取表行、读写蓝图属性或调用函数前，运行时核对路径和布局，空容器也会检查。布局不一致时，表行查询抛出 `InvalidCastException`，属性或函数操作被拒绝。原生 FTableRowBase 行的读取方式保持不变。

布局指纹会递归区分数组和集合的元素、字典的键和值以及其中的对象约束。升级前没有容器字段的结构体和枚举保留原指纹。直接或间接包含容器的结构体需要重扫，运行时会拒绝旧指纹。已有发布包应保留整套原版本二进制文件。

旧版生成文件可用于首次编译。升级后先重建编辑器模块，再运行 `blueprints` 重扫并重新编译，生成带指纹的快照。布局变化需要重建发布包，热更会拒绝混用两版布局。编辑器自动化测试 `UnrealNet.Editor.ContainerLayouts` 检查同名字段的容器及约束变化。`Tools/Tests/Test-BlueprintEmitter.ps1 -Project <已准备的工程目录>` 验证绑定生成、类型约束、布局变化和依赖缺失的跳过行为。

`Test-ShiftProxies.ps1 -Scan` 在已准备的 PowerShiftManaged 副本上检查地图和蓝图哈希，动态编译测试 Actor，验证 BP_Calibration、BP_Rules、BP_Lift 的类选择、属性读写、函数返回和错误签名拒绝。另建的 K2 图仅驻留内存，继续使用手工代理覆盖未保存的蓝图场景。

## P1-2 编辑器动态注册受击覆盖

Actor、Pawn、Character 和 PlayerController 的 C# 继承链可以在编辑器编译时加入 `TakeDamage`，不再仅因这个覆盖要求 `prepare`。第一次接入本版插件要先更新编辑器宿主。RPC、原生基类和其他需要原生虚函数的声明仍按原有规则处理，打包仍生成原生代码。

动态类在默认对象上保存是否派发受击，子类继承这项能力。没有托管实现时直接调用 UE。托管方法中的 `base.TakeDamage(amount)` 沿 C# 继承链调用，并将当前伤害事件、控制器和伤害来源交给 UE 的父类实现。同步调用期间仍限制父类调用次数和重入。

`Test-ShiftProxies.ps1` 的父类将伤害减半后调用 UE 并加 1，子类再加 0.25。对同一个 PIE Actor 先后造成 10、4 点伤害，校验 6.25、3.25 及两次调用计数。动态模式在准备完成后才加入两个 C# 类，要求生成头和两个编辑器 DLL 哈希不变。另以预生成模式复测。玩家类型的继承和原生回退由导出器测试覆盖。

## P1-3 用 C# 创建 UMG 界面

[UPowerSummary.cs](../../Samples/PowerShiftManaged/Managed/UPowerSummary.cs) 直接在运行时构建 PowerShift 通关界面。用 `World.CreateWidget<UPowerSummary>()` 创建托管原生父类实例，首次显示前调用一次 `CreateRoot<UOverlayProxy>`。用 `CreateControl<T>` 构建的控件需要添加到所属面板，类型来自 `Orbit.Bindings.Native.UMG`。UE 控件树持有子控件，业务类通过强引用属性保留顶层面板。按钮事件通过 `SubscribeOnClicked` 连接到带有 `[UFunction]` 的实例方法。重玩会取消订阅、移除面板并恢复游戏输入。保留原有按键和游戏内 HUD。

已有 Widget Blueprint 仍可使用 `World.CreateWidget<T>(path)` 和 `[BindWidget]`。新的 `FindControl<T>` 按设计器名称查找控件，包括列表、滚动框等生成了代理的原生类型。缺失名称返回 null，类型不匹配会报错。`PlayAnimation("Charge")` 立即启动设计器动画，使用 `FindAnimation<UWidgetAnimationProxy>` 获取动画引用后，可通过 `UUserWidgetProxy` 查询、暂停或停止。

`Test-ShiftWidgets.ps1` 使用同一个已准备的隔离副本。默认测试校验两个临时 Widget Blueprint、动画开始和停止、UListView 的对象增删和索引、通关面板构建、重复根节点拒绝、按钮响应、退订与移除。列表仅测试数据操作，动画为有时间范围的临时序列，未测试复杂轨道和虚拟化列表滚动。加 `-Capture` 会启用离屏渲染，将实际关卡规则设为通关，截图保存在报告目录的 `Native/Summary.png`。直接广播 UE 按钮点击事件后检查规则重置和输入恢复，未模拟鼠标命中测试。

## P1-4 骨骼网格、动画实例和通知

[AShiftSentinel.cs](../../Samples/PowerShiftManaged/Managed/AShiftSentinel.cs) 展示了角色、动画实例和动画通知的绑定。角色加载示例自带的 `SK_Sentinel` 骨骼网格体，在已注册网格上调用 `UAnimInstance.Bind<UShiftScanAnimation>(mesh)`。UE 按照 Within 约束创建实例，重复绑定同一类会复用实例。C# 可重写 `Override_NativeInitializeAnimation`、`Override_NativeUpdateAnimation`、`Override_NativeUninitializeAnimation`。只在游戏线程派发，不支持并行动画求值中的任意托管回调。[AShiftSentinel.Visuals.cs](../../Samples/PowerShiftManaged/Managed/AShiftSentinel.Visuals.cs) 用相位驱动无人机悬浮，机身朝向、受击偏转和瞄准光束由 C# 更新。

通过 `UAnimInstanceProxy` 调用 Montage 播放和状态查询。继承 `UAnimNotify` 后实现 `Override_Received_Notify(AActor? owner, UObject? animation)`。UE 在通知期间保存网格上下文，绑定传入该网格的拥有者和动画对象。不要把每个角色的状态放在共享的通知资源上。原生事件引用留在 UE 栈中。新增原生类与绑定入口后需要更新插件和 `prepare`。

`Test-ShiftAnimation.ps1 -Prepared` 在 PIE 生成巡逻单位，验证实例归属、初始化计数、重复绑定、逐帧更新和返回值，创建一秒的临时动画序列和 Montage，并在 0.1 秒处插入 C# 通知。检查从播放到结束只收到一次通知。测试序列未添加骨骼关键帧，未验证复杂动画蓝图或根运动。通用 `World.NewObject` 拒绝直接创建动画实例。

## P1-5 控制器、行为树与导航

PowerShiftManaged 以 `-ShiftChallenge` 启动时，在房间设备就绪后由权威端生成巡逻单位。默认解谜流程不变。C# 通过 `APawnProxy.SpawnDefaultController`、`AAIControllerProxy.UseBlackboard`、`UBlackboardComponent.SetValueAsVector` 和 `RunBehaviorTree` 启动 UE 的行为树。项目已有树和黑板资源时可直接走上述绑定。

纯代码创建路线可用 `World.CreateMoveSequence(count, waitSeconds, usePathfinding)`。支持 1 到 64 个 FVector 黑板键，使用 `route.Key(i)` 获取名称，在运行树之前设置每个目标。相同参数的树按世界复用，黑板值属于各控制器。每个点包含 MoveTo 或 MoveDirectlyToward 和可选 Wait。树模板只针对这种顺序移动。常规障碍规避依赖可用的导航网格，直线模式不会绕障。新增运行时依赖 AIModule、GameplayTasks 和 NavigationSystem，升级后执行一次 `prepare`。

示例在两个端点都能通过 `World.TryProjectToNavigation` 投影时启用寻路。在临时副本上运行 `Test-ShiftAI.ps1 -Prepared`，先在编辑器内临时生成地面、导航体积和 Recast 网格，再用原关卡单独测试无网格分支。两次 PIE 都要求唯一的巡逻单位、有效控制器、运行中的树、正确的黑板、实际移动和 520 厘米路线的折返，校验关卡文件不变。

## P1-6 GAS 即时技能与计时效果

PowerShiftManaged 开启 GameplayAbilities，`-ShiftChallenge` 下的巡逻单位在玩家进入 6 米内施放扫描。C# 创建 UAbilitySystemComponent，调用 `AbilitySystem.Initialize`，以拥有者同时作为 Avatar。首次 `AbilitySystem.TryActivate<UShiftScanAbility>` 授予技能，后续复用同一份能力规格。技能通过 `UGameplayAbilityProxy` 查找拥有者，使用标签库检查信号，再通过 `AbilitySystem.ApplyToSelf<UShiftScanEffect>` 施加 1.2 秒的效果和 `PowerShift.Scan.Active` 标签。有效期间不能重施，超时由 GAS 删除标签。巡逻模式播放 Niagara 特效。`-ShiftCombat` 模式在技能激活时记录伤害值，独立显示 1.35 秒瞄准光束和倒计时，结束时再次检查距离、视线和格挡状态。默认解谜流程不开启扫描。

- `[InstantServerAbility]` 用于直接继承生成的 `GameplayAbilities.Bases.UGameplayAbility` 并实现 `Override_K2_ActivateAbility` 的类。原生端每个 Actor 一份实例，服务端执行并自动提交和结束。本入口适用于即时技能，不支持跨帧任务或客户端预测。
- `[TimedGameplayEffect(seconds)]` 直接用于生成的 `UGameplayEffect` 子类。两种标注进入原生类型签名，新增或更改需 `prepare`。生成的基类依赖决定是否编译 GAS 操作，未用相关基类的项目无需新增 GameplayAbilities 依赖。
- `FGameplayTagContainer` 在生成的引擎函数中可作参数和返回值。传输最多 4096 个显式标签，拒绝未注册名称，父标签由 UE 恢复。C# 的 `HasTagExact` 只查显式内容，父级匹配使用标签库的 `HasTag`。
- `Test-ShiftAbility.ps1 -Prepared` 运行真实 PIE，由 UE 从能力组件独立查询标签计数，断言首次施放、拒绝重复、到期移除和再次激活。示例标签见 `Config/DefaultGameplayTags.ini`。

## P1-7 主资源、Niagara 与存档

在项目 `DefaultGame.ini` 的 AssetManagerSettings 中注册 ShiftFX 类型和 Niagara 默认系统。生成的 `UKismetSystemLibrary.GetPrimaryAssetIdList` 可直接返回 `FPrimaryAssetId[]`，并可通过 `GetPrimaryAssetIdFromObject` 反查。用 `World.GetPrimaryAssetPath(id)` 查询路径，未注册时返回 null。`World.LoadPrimaryAsset<UObject>(id)` 允许加载已注册的插件资源，仍拒绝把关卡、Actor 或类当普通资产借用。普通路径加载仍限 /Game 和 /Engine。

挑战模式施放技能时按 ID 解析系统，创建并复用 UNiagaraComponent、绑定模板、设置 User.Radius 并激活。示例沿用引擎 DefaultSystem，验收核对组件注册和资源身份，不对可见粒子数量或特效美术作断言。

挑战通关面板显示次数和最快用时。重置房间保留本次累计时间，通关时停止计时，重玩后清零。C# 的 UShiftRecord 直接继承 USaveGame，经 GameplayStatics 按用户 0、槽位 PowerShift_Challenge 保存和加载。UE 在临时包构建读回对象，插件在首次绑定托管句柄之前把新读回的托管记录归属当前世界。无法识别的已有存档不覆盖。默认解谜模式不写这个槽位。

`Test-ShiftAssets.ps1 -Prepared` 在隔离的 PowerShift 中使用唯一的测试槽位，记录 12345、15432 毫秒，独立读盘检查完成两次、最佳 12345 毫秒，最后清理并验证槽位不存在。加 `-Render` 可在启用离屏渲染的 PIE 中检查同一流程。

## P1-8 Latent Action、异步蓝图节点与 C# 等待

UE 5.9 的静态蓝图函数库若提供明确的 Latent、LatentInfo 和匹配的 FLatentActionInfo 输入，生成器可将其映射为同名 `ValueTask` 方法。入口自动注入 WorldContext 和回调，末尾可传 CancellationToken。限无返回值且无 ref、out 或委托参数的受支持签名。异步完成后 UE 的栈参数已失效。每次调用使用独立的回调目标，因此两次 RetriggerableDelay 也互不覆盖。主动取消、所属脚本结束或模块退役时清理等待与回调。取消等待不保证回滚已开始的游戏行为，例如关卡加载。

`UOrbitAsyncAsset.PreloadPrimaryAsset` 是 C++ 插件提供的 Blueprint 异步节点，带 Completed 和 Failed 两个出口。C# 的 `World.LoadPrimaryAssetAsync<T>` 使用同一个节点，UE 保持引用到回调完成，C# 在游戏线程恢复。资源需要跨 GC 使用时应立刻赋给 UE 组件或 UPROPERTY。预加载不改变 AssetManager 的长期加载策略。

```csharp
var id = new FPrimaryAssetId("ShiftFX", "DefaultSystem");
var asset = await World.LoadPrimaryAssetAsync<UObject>(id, cancellation);
effect.SetAsset(new Orbit.Bindings.Native.Niagara.UNiagaraSystemProxy(asset), true);
effect.Activate(true);
await Orbit.Bindings.Native.Engine.UKismetSystemLibrary.Delay(World, .45f, cancellation);
if (effect.IsValid()) effect.Deactivate();
```

PowerShift 的 `Test-ShiftAsync.ps1 -Prepared` 在 PIE 检查节点成功与无效 ID、UE 潜在动作数量、重启扫描时旧动作取消、新目标计时并恢复，最后没有待处理的扫描动作。本次自动生成 Delay、DelayUntilNextFrame、DelayUntilNextTick、RetriggerableDelay、LoadStreamLevel 和 UnloadStreamLevel，运行时验证的是 Delay 和主资源预加载。未遍历任意第三方异步节点。
