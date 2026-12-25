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

本轮结束时复测同一份 UE 5.9 PowerShiftManaged，未安装测试模块。公开运行时分母仍为 25,738，已开放 13,088（50.85%），比初始多 461 项。方法 9,017 / 12,776，属性 3,610 / 12,498，多播事件 461 / 464。另有 68 个仅可重写和 12,582 个跳过。主要缺口为未对蓝图开放字段 6,774、缺少参数转换 1,325、运行时类型或父类筛选 914。全部类成员口径为 13,093 / 36,942（35.44%）。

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

## P0-3 原生结构体继承、动态值与位标志

生成器沿父结构体收集可导出的反射字段。派生值在 C# 中保持值类型，直接读写继承字段，字段传输顺序与 UE 端一致。只处理当前可生成的父结构体和没有反射字段的 FTableRowBase。父级包含不支持的字段、字段同名或总数超过 128 时跳过。不会把非反射的私有状态复制到 C#。

带 `UENUM(Flags)` 的原生枚举生成 `[Flags]`，允许公开掩码的组合。仅有编辑器 Bitflags 元数据、未解析、负值或超过 int.MaxValue 的声明不自动转换。发给 UE 前验证掩码，普通枚举仍仅允许已声明值。

```csharp
var value = new FInstancedStruct(new FVector(3, 7, 11));
if (value.TryGet<FVector>(out var point)) { /* 使用坐标 */ }
```

`FInstancedStruct` 是值快照，支持空值、FVector、FRotator、FTransform、FLinearColor 和 FGameplayTag。未知载荷会导致调用报错。带 BaseStruct 限制或 TInstancedStruct 模板的参数和属性不自动绑定。不能用此 API 修改正在被 UE 引用的原生内存。

测试在隔离插件中定义 FShiftReading3D 和父结构体 FShiftReading。PIE 传入 Power 与 Signal 标志的组合，UE 检查父类字符串和标志、修改子类向量后传回。测试还检查非法位拒绝、空值、五种载荷往返，以及带约束字段未导出。

## P0-4 数学参数和动态委托回写

引擎反射调用和蓝图代理支持 `FVector2D`、`FVector4`、`FQuat` 的输入、输出和返回值。各分量传输为有限 double，不复制 UE 的 SIMD 对齐填充。单独的四元数可以是运算中间值，在 FTransform 中仍须归一化。

`DynamicDelegate` 可作为同步函数返回值、ref 或 out 参数。用 `HasTarget` 区分空结果和有目标的结果，实际调用时还会检查接收者、方法与签名。只支持可追踪的 UE 实例和公开的 BlueprintCallable 方法。UE 侧持有弱引用，不能用它延长对象寿命。空结果不能当作有效订阅或回调输入，也不接收任意 C# 闭包。

PowerShift 的跨模块测试通过自动生成的普通函数返回委托，交回 UE 执行并验证结果。UE 5.9 的默认 C++ thunk 给动态委托引用构造临时值，无法编译常见的可写引用形式。测试插件为此使用保留原始参数引用的 CustomThunk，经显式 `[BlueprintMember]` 代理验证 ref 清空、out 和返回值再次调用。CustomThunk 仍不自动导出。另验证了三种数学类型在同一个函数内的往返，以及 NaN 被拒绝。

每次新增源码可先执行 `./Tools/Tests/Test-SdkCompatibility.ps1 -ArchiveOnly`，检查两次打包一致、SDK 文件清单、源码哈希和脚本语法。去掉参数才能执行完整的托管兼容性测试。

## P0-5 原生虚函数和 BlueprintNativeEvent 的父类调用

对于自动生成的 `Virtual` 和 `NativeEvent`，C# 子类可以在当前覆盖中调用 `base.Override_方法名(...)`。C# 继承链按常规顺序执行，生成的最底层实现直接调用 UE 父类的同名函数或 `_Implementation`。新增声明或升级本版 SDK 需要重新执行一次 `prepare`。

```csharp
public override float Override_GetLifeSpan() => base.Override_GetLifeSpan() + 17.25f;
public override void Override_SetLifeSpan(float seconds) => base.Override_SetLifeSpan(seconds + 5);
```

同一覆盖最多调用原生父实现一次，必须在当前对象的游戏线程同步回调内调用。原生端校验对象、方法、参数和返回类型，并为嵌套入口保存上一层上下文。父实现已执行后若托管调用失败，原生回退复用父结果，避免再次执行。普通 BlueprintImplementableEvent 没有原生父实现。此约定只覆盖自动生成的重写，手写专用动画回调仍按其原有约定处理。可扫描的重写签名新增 FGameplayTag 和 int 数组，仍要求 UHT 能精确重建 C++ 签名。

[Test-ShiftActorBases](../../Tools/Tests/Test-ShiftActorBases.ps1) 在真实 PIE 中验证 ACharacter 的 CanJumpInternal 调用父实现，摄像机 Actor 的寿命从 40 秒经父调用变成 45 秒，读回再加 17.25 秒。测试还验证同一回调内错调父方法及重复调用被拒绝。

## P0-6 动态接口与多参数声明

在已准备的 UE 5.9 编辑器中，新增单层 `[UInterface]` 和多个 `[UClass]` 实现后直接编译。编辑器按接口全名和签名共享临时 Blueprint Interface，校验 UE 函数签名后绑定到生成类与骨架类。实现方法参数名需和接口一致。支持按值传递 int、float、bool、string、FVector、FName、FText，返回同类值或 void。含接口继承、TScriptInterface 引脚、ref/out、原生依赖或修改已有接口形状时使用 prepare。临时接口用于 PIE，保存实现类前先切回原生类型。打包继续输出 UINTERFACE 和原生实现。

`Test-ShiftProxies.ps1` 在准备完成后新增两个实现，验证两个类的 ImplementsInterface、无返回值状态更新、整数调用与多参数字符串返回，随后继续跑 Calibration、Rules、Lift 和 K2 代理。只在隔离项目运行。

## P0-7 原生父类与条件复制

准备一次新版插件后，普通 C# 类可直接继承 `ACameraActor` 或 `AStaticMeshActor`，保留 UE 相机、静态网格组件和原生根节点。多层 C# 子类沿用同一宿主。Actor 的 `[UProperty(Replicated = true, Condition = LifetimeCondition.OwnerOnly)]` 等条件会同步到蓝图变量及编译后的属性。原生构建继续从同一声明生成 DOREPLIFETIME_CONDITION。其他未提供蓝图宿主的原生父类、原生虚函数、带旧值的 RepNotify、组件与子对象网络声明仍需 prepare。

`Test-ShiftNet.ps1` 在准备后新增 C# 相机与网格类，检查临时类的原生组件，再把相机类保存为蓝图。在监听服务器与客户端两端核对 OwnerOnly 令牌 26、SkipOwner 观察值 71 / 0、两次 RepNotify，以及 Server、Client、NetMulticast。重开编辑器后用派生蓝图重复，校验源资产和生成蓝图哈希不变。

## P0-8 保存蓝图后同步 C# 代理

在 UE 5.9 编辑器的工具菜单选择“同步蓝图到 C#”，或运行一次 `unreal-net blueprints`。项目存在 `Managed/UnrealNetBlueprints.g.cs` 时，编辑器监听蓝图保存、磁盘更新、重命名和删除，合并短时间内的变动，PIE 或 C# 编译结束后再处理。首次同步建立会话缓存，以后仍查询资产注册表，只重新读取新资产、改动项及继承受影响的蓝图。手动再次同步可强制全量读取。外部生成器在后台按固定顺序合并输出，内容相同时不写文件，签名校验保护手工修改，失败时保留上次输出。新接口在下次编译进入 DLL。

PowerShift 的 `Test-ShiftProxies.ps1 -Scan` 验证真实磁盘资产的新增、二次保存与删除。测试中扫描量依次为 4/4、1/4、0/3，最后输出与原始全量扫描逐字一致。重命名监听和祖先依赖失效未单独做资产实测。

## P0-9 Roslyn 诊断和快速修复

更新 SDK 并重新生成项目引用后，现有 Analyzer 引用包含四条实时规则。ORBIT101 校验 Actor 的 A 前缀和对象、组件的 U 前缀，修复使用语义重命名并更新引用。ORBIT102 校验实时属性声明，简单公共自动属性可一次补齐类和属性的 partial。保留用户自定义访问器、初始化器和受限 setter，此时只提示。ORBIT103 可为复制条件补 Replicated，ORBIT104 可在两个冲突标记中保留 BlueprintReadWrite。快速修复由支持 Roslyn CodeFixProvider 的 IDE 提供，命令行编译只报告问题。

`dotnet run --project Tools/Tests/Roslyn -- <项目>/Intermediate/UnrealNet/References` 以当前项目编译引用创建双文档工作区，执行四个修复，再运行源码生成器和 C# 编译器。已用 PowerShift 的 UE 5.9 引用验证，未逐一验证 IDE 的交互界面。

## P0-10 统一编译入口

关闭编辑器后使用 `./unreal-net.ps1 compile <项目> -Engine <UE5.9>`，加 `-Open` 可在成功后进入编辑器。首次运行、插件或工具源码变化、原生输入和静态声明变化会自动走原生构建。仅 C# 逻辑变化走 Managed，可动态注册的声明变化走 Layout，在后台 UE 实例复用编辑器的发布和回滚流程。删除已有反射类等明确需要 prepare 的变更自动走 Native。已有工程的快捷方式会在下一次原生构建时更新。显式 `prepare` 仍可强制重建，尤其适用于变更未被自动识别的外部引擎模块或第三方插件。

编辑器运行期间仍使用菜单“编译 C#”。离线命令检查插件 DLL 占用，不会自动关闭编辑器。编译器错误、写入错误和一般资产校验失败不会被当作原生构建请求。隔离验收 `Tools/Tests/Test-ShiftCompile.ps1` 依次检查动态类、方法变化、错误代码、独占冲突、真实 PIE 和移除类型后的原生回退。已验证 PowerShift Win64，未实测交互式快捷方式启动。

## P1-1 GAS 属性、效果、任务与 GameplayCue

在生成的 `GAS.Bases.UAttributeSet` 子类上用 `[GameplayAttribute("ScanPower", 10f)]` 声明 UE 属性。使用 `AbilitySystem.RegisterAttributes<T>` 注册，`SetAttributeBase<T>` 写入基础值，`GetAttribute<T>` 读取当前值或基础值。`[GameplayModifier(typeof(UShiftAttributes), "ScanPower", 7f)]` 与 TimedGameplayEffect 搭配，使用 GAS 加法修饰器。用 `[DelayedServerAbility(.18f)]` 等待原生 WaitDelay 任务，任务成功后进入 C# 的 Override_K2_ActivateAbility。首次授予下一个技能需等当前激活返回，避免 GAS 的能力列表锁延后注册。AddCue 与 RemoveCue 使用已注册的 GameplayCue 层级标签。

PowerShift 在 ShiftChallenge 模式下实测服务端属性 12 → 19 → 12、技能再激活、任务延迟和 Cue 标签生命周期。入口为 `Test-ShiftAbility.ps1 -Prepared`。当前范围为服务端技能、加法效果、WaitDelay 和 Cue 的添加移除，未验证客户端预测、属性集网络复制和独立 Cue 特效资产。

## P1-2 C# 行为树任务与感知

在 `AIModule.Bases.UBTTaskNode` 子类加 `[UClass, BehaviorTask(nameof(VisitWaypoint))]`，用 `[UFunction] public bool VisitWaypoint(AActor? pawn)` 决定本次执行成败。`World.CreateMoveSequence<TTask>` 会在每个 MoveTo 前插入任务。UE 节点按行为树实例创建，模板缓存区分任务类型。当前支持同步任务，异步完成、Service 和 Decorator 不在此接口内。

在有 AIController 的 Pawn 上调用 `ConfigurePerception` 配置视距和听距，使用 `Sees` 与 `Hears` 查询感知，声源通过 `ReportNoise` 发出刺激。该配置会设置控制器上的视觉和听觉参数，包括友军、中立和敌军。PowerShift 挑战模式中玩家发出听觉刺激，哨兵记录感知结果。`Test-ShiftAI.ps1 -Prepared` 在 NavMesh 和直接移动两种情况下分别完成往返，两次均执行 2 个 C# 节点，观察到视觉及听觉两位均为真。

## P1-3 动画状态、姿势评估和蒙太奇结束事件

C# 的 `UAnimNotifyState` 可重写 Received_NotifyBegin、Received_NotifyTick、Received_NotifyEnd 对应的 Override 方法。参数为当前网格的拥有者、动画，开始及更新分别附带总时长或帧间隔。只在游戏线程回调期间提供当前网格的 World，返回后恢复。通知对象可能跨角色共享，状态应放在角色或动画实例上。`UAnimInstance` 新增 Override_NativePostEvaluateAnimation 和 Override_MontageEnded，后者可区分自然结束和中断。重复 Bind 使用唯一委托。

PowerShift `Test-ShiftAnimation.ps1 -Prepared` 用同一个网格和运行时蒙太奇，核对逐帧姿势评估、单次通知、持续窗口开始/更新/结束、播完一次和主动中断一次。未验证工作线程动画图回调或多人网络蒙太奇同步。

## P1-4 UMG、CommonUI 与 MVVM

C# 仪表盘可继承 `UCommonActivatableWidget`，沿用 BindWidget、动画、列表与视口接口，调用 ActivateWidget、DeactivateWidget、IsActivated 控制激活。继承 `UMVVMViewModelBase` 后，使用 VisibleInstanceOnly 的 int、float、bool 属性会导出 UE FieldNotify，托管 setter 通过 UE_MVVM_SET_PROPERTY_VALUE 按值变化通知。用 `model.Bind(nameof(model.Charge), Meter)` 推送初始值与变更，Unbind 停止更新。每个字段和目标控件只保留一条弱引用订阅。依赖由生成的原生基类清单引入，未使用的项目不需要这些可选模块。

`Test-ShiftWidgets.ps1` 在两种真实 Widget Blueprint 中验证整数文本、进度条、按钮可用状态、解绑后保持旧值和 CommonUI 激活/停用，也复测原有控件、动画和动态报告。当前提供上述单向绑定，未覆盖任意转换表达式、双向绑定或 CommonUI 多层输入路由。

## P1-5 异步蓝图节点

UHT 扫描 UBlueprintAsyncActionBase 派生类上公开、静态、原生、BlueprintCallable 且返回自身的工厂函数，为受支持的输入类型生成静态入口、强类型返回代理与 ActivateNode。先订阅代理的 BlueprintAssignable 事件再激活，部分节点会立即广播。用 IDisposable 解除监听，可取消节点另有 Cancel。异步节点可能不自行注册到 GameInstance，跨帧使用时把 Target 保留在 UE 属性上，结束后释放。

UE 5.9 PowerShift 当前生成 15 类 18 个入口，覆盖 Engine、GameplayAbilities、MovieSceneTracks、OnlineSubsystemUtils 和 UMG。Test-ShiftAbility.ps1 用 WaitGameplayTagRemoveFromActor 在冷却结束时核对一次回调，再次施放。Test-ShiftAsync.ps1 另测预加载和 latent 取消。未逐一运行其余工厂，不展开自定义 K2 编译器节点及不支持的回调签名。

## P1-6 异步资源的持有与卸载

需要跨帧使用资源时，可写 `using var lease = await World.AcquirePrimaryAssetAsync<UObject>(id, token)`，或对路径调用 AcquireAsync。通过 lease.Asset 访问资源。每次请求有独立句柄，成功前取消走原有清理逻辑。交付后由使用者在游戏线程 Dispose，脚本销毁后随世界轮询清理，模块替换和世界关闭时统一清理。重复 Dispose 安全，释放后读取 Asset 会抛 ObjectDisposedException。World.RetainedAssetCount 统计当前模块保留的句柄。

PowerShift 首次脉冲在 latent 等待期持有一个主资源，Test-ShiftAsync.ps1 验证取消后归零且可再次激活，Test-ShiftAssets.ps1 检查组件的资源 ID、路径和保存读取。释放只移除该请求的引用，其他组件、预加载器或 UE 缓存仍可保留资源。实际回收取决于 UE GC，没有强制卸载包。

## P1-7 自定义结构体复制和 FastArray

在 Replicated 属性上可使用包含整数、浮点、布尔、字符串、名称、向量、旋转、标签、枚举及其嵌套值的 [UStruct]，这类声明通过原生生成路径。Actor 上的高频条目用 `[UProperty(Replicated = true, FastArrayKey = nameof(FShiftLine.EntryId))] public partial FShiftLine[] Lines { get; set; }`。用唯一 int 键作为标识，从服务端赋完整快照，读取顺序没有保证。生成的 FFastArraySerializer 对比同键数据，仅新增和变更项调用 MarkItemDirty，删除调用 MarkArrayDirty。重复键整批拒绝。快照写入有线性开销，网络按 UE 增量机制发送。未提供 FastArray 的 Live 视图、蓝图写入、RepNotify 或自定义 NetSerialize。

Test-ShiftReplication.ps1 在双端 PIE 中核对原生增量序列化标记、Summary 自定义结构、三个条目的新增、保留、更新、替换和清空，另验重复键、复制条件、组件和子对象。尚未针对 Iris 或独立服务器测量流量。

## P1-8 批量 GC 清理与方法热更

原生 GC 后每帧处理最多 512 个托管 UObject 键，跨边界批量查询一次，按世界标识拒绝外部键。清理失效对象的代理及注册表记录，保留 UE 仍引用的实例。脚本版本之间继续使用独立注册表。

Test-ShiftStress.ps1 每次收集创建 4,096 个临时对象并抽样弱引用，同时保留 UE 属性持有的对象。20 帧后触发托管 GC，核对抽样释放和存活实例的身份、数值。一次 15 秒三轮 PIE 记录 12 次 UE GC、49,152 个批次临时对象、906,752 次标量和 56,672 次嵌套调用。Test-ShiftMethods.ps1 每次调用另建 512 个记录，在连续方法修改、编译失败及恢复间强制 UE GC，检查旧代理失效和原有委托状态，9 次结果匹配。此为短时压力回归，未做长时间内存浸泡。

## P1-9 同场景位置查询

`World.GetActorLocations(actors, positions)` 一次读取最多 512 个 Actor。复用数组或 Span，先检查容量、对象寿命和所属世界，全部有效才按输入顺序写入。空输入直接返回。超出上限时分段调用。

Test-ShiftStress.ps1 使用同一 PIE 帧的 128 个真实目标点。原生 C++ 直接从已解析指针调用 K2_GetActorLocation，C# 逐个调用 GetActorLocation 或批量查询。每个路径读取并计算同一校验和，每组 512 遍，轮换顺序，预热 3 组后取 9 组的中位数，Stress.json 保存每轮结果。下表为本机 UE 5.9 Win64 编辑器的一次三轮回归，每个位置的耗时单位为 ns。

| PIE | C++ 直接读取 | C# 逐个 | C# 批量 | 逐个耗时 / 批量耗时 |
|---|---:|---:|---:|---:|
| 1 | 1.87 | 43.84 | 21.52 | 2.04 |
| 2 | 1.94 | 31.49 | 19.77 | 1.59 |
| 3 | 1.86 | 31.67 | 20.67 | 1.53 |

原生路径不含托管代理、句柄解析和世界校验。结果仅适用于本次位置查询，不能推算整帧性能、Shipping、移动端或与 Lua、TypeScript 的相对速度。

## P1-10 PowerShift 战斗与完整通关

默认路线保留三间房解谜。`-ShiftChallenge` 单独启用巡逻和存档。`-ShiftCombat` 开启单人战斗与挑战存档，[APowerRules.Combat.cs](../../Samples/PowerShiftManaged/Managed/APowerRules.Combat.cs) 使用 GAS 扫描结果和当前属性伤害、距离、视线及瞄准判定。右键格挡会暂停射击，左键射击间隔 0.3 秒，命中三次解除封锁。倒下后按住 R 一秒重试，获胜后继续原关卡。战斗数值通过 UE 属性存储。业务和输入回放均由 C# 编写，项目 Source 下仅保留通用 C++ 模块入口。

`Tools/Tests/Run-PowerShiftAcceptance.ps1 -Phase All -Engine $engine` 从仓库创建临时工程，也可传入位于 out 下且与示例输入一致的 `-Project` 复用。先验证蓝图冷启动、预览刷新、动画、异步、资源、技能、AI、增量更新，再打包运行 Win64 Shipping。战斗脚本使用本地控制器输入，等待受击倒下、重试、成功格挡、瞄准并击败哨兵。检查 Combat.txt 中的次数、生命值、44 步通关后的状态、热更标记、UMG 截图及独立 GVAS 存档。热更发生在第三间房，未验证正在交战时更换战斗逻辑或多人战斗。

### 本轮综合验收记录

UE 5.9 Win64 的 All 回归通过。Cook 完成 573 包，0 个错误、0 个警告。Shipping 默认路线第 44 步用时 37.38 秒，战斗路线第 44 步用时 47.91 秒。战斗记录为失败 1 次、格挡 1 次、命中 3 次、剩余生命 30。两次运行都完成热更、通关与重置，保留原蓝图，结算截图均为 1440 × 810。另通过 Test-Generator.ps1 和 Test-SdkCompatibility.ps1 完整测试，Win64 源码 SDK 的 BuildId 是 `901E8B325C7AD24B`。本轮未重跑 iOS 和专用服务器。
