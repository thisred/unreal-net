# Orbit · UE 5.7 与 .NET 11

Orbit 是独立的 UE 5.7 示例。UE 原生 UMG 负责控件与雷达绘制，C# 订阅事件、保存扫描进度、更新文字和样式。游戏进程内使用一套本地 CoreCLR 11，调用按代码顺序立即生效。

Win64 Shipping 支持从 C# 生成 Actor 蓝图父类、挂载脚本组件、实时读写属性、覆盖蓝图事件和原生 `TakeDamage`，以及在关闭 UMG 面板后替换业务 DLL。iOS 模拟器覆盖 UIKit 与 C# 业务换版，UE 的 Actor 和组件只在 Windows 上验证运行。详见 [iOS 接入和复验步骤](iOS/README.md)。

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

## 用 C# 定义 Actor 和蓝图父类

看 [AMonster.cs](Managed/Game/AMonster.cs) 和 [MonsterState.cs](Managed/Contracts/MonsterState.cs)。脚本通过 `[UClass]` 声明，属性和方法直接出现在怪物本体上。导出属性和方法可使用 `[UProperty]` 和 `[UFunction]`，旧的 `[OrbitProperty]` 和 `[OrbitFunction]` 仍然有效。下面是最简形式。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

[UClass]
public sealed partial class AGuard : AActor
{
    [UProperty(100)]
    public int MaxHealth { get; private set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int Health { get; set; }

    public override void BeginPlay()
    {
        Health = MaxHealth;
    }

    [UFunction]
    public int Hit(int damage)
    {
        Health = Math.Max(0, Health - Math.Max(0, damage));
        return Health;
    }
}
```

1. 关闭编辑器，在 `Managed/Game` 中写脚本。使用 A 开头的公开类，直接继承 `AActor` 或 `AActor<TState>`。需要保留的数据放在共享程序集的无托管引用值类型 `TState` 中。构造函数执行时尚未关联 UE 实例，访问场景请从 `BeginPlay` 开始。
2. 运行 `./Generate.ps1` 并编译 `OrbitEditor Win64 Development`。生成器写出 [OrbitScriptTypes.h](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h)，UHT 注册可作为蓝图父类的原生 Actor。创建蓝图时搜索 `Monster` 或新生成的 `Guard`。C# 的 sealed 只约束托管子类，生成的原生 Actor 允许蓝图继承。
3. 在蓝图默认值中配置 `Max Health`，添加模型和碰撞体，从蓝图直接调用 `Hit`。内置 [BP_Monster](Content/Orbit/Blueprints/BP_Monster.uasset) 的父类路径为 `/Script/OrbitBridge.Monster`，默认血量从 100 调为 180。引擎内部使用默认子组件传递生命周期，无需手动挂脚本。
4. 关卡中可以直接摆放蓝图。C# 代码也可调用 `world.SpawnActor<AMonster>(position)` 创建原生实例。泛型创建返回常驻的 `AActor` 代理，热更时按同一对象句柄重建 C# 行为实例。要使用蓝图中的网格和默认值，请按下一节加载蓝图类后创建。

### 让蓝图和 C# 共用属性、覆盖事件

上例的 `MaxHealth` 是配置，绑定时和换版时各读一次。`Health` 保存在 UE 对象上。[Roslyn 生成器](Tools/BehaviorGenerator/BehaviorGenerator.cs) 为 `partial` 属性生成访问器，每次读写直接访问 UE。蓝图设置新值后，同一张图紧接着调用 C# 就能读到。换版时保留 UE 对象及其当前值。基础数值支持 `int`、`float` 和 `bool`，其他类型见下方掉落示例。

打开 [BP_ArmoredMonster](Content/Orbit/Blueprints/BP_ArmoredMonster.uasset)，它继承自 `BP_Monster`。结合 [AMonster.cs](Managed/Game/AMonster.cs) 和 [AMonster.Rewards.cs](Managed/Game/AMonster.Rewards.cs) 查看四张图。

| 蓝图函数或事件 | C# 与蓝图如何协作 |
|---|---|
| `SetAndReadHealth` | 蓝图先写 `Health`，再调用 C# 的 `QueryHealth()` 读回 |
| `ComputeDamage` | C# 声明 `[UFunction(BlueprintNativeEvent = true)] public partial int ComputeDamage(int damage);`。蓝图调用父节点进入当前 DLL 的 `ComputeDamage_Implementation`，再加 5。没有覆盖时直接执行 C# 默认实现 |
| `DecorateLoot` | C# 传入物品名和总数，蓝图用 `BuildString_Int` 把两者拼成 `宝箱📦/V2#20` 并返回 |
| `OnHealthChanged` | C# 声明 `[UFunction(BlueprintImplementableEvent = true)] public partial void OnHealthChanged(int remaining);`。扣血后由 C# 调用，蓝图把收到的值写到 `LastNotifiedHealth` |

普通函数和蓝图事件最多接收 16 个参数，支持 `ref` 和 `out`。默认实现必须与事件签名完全一致。类和带事件标记的方法都要写 `partial`。修改导出签名、事件类型、属性读写模式或增加原生覆盖时需重新生成和打包。只改 C# 实现可直接换 DLL。

原生虚函数目前单独适配了 `AActor::TakeDamage`。UE 调用 `public override float TakeDamage(float damage)` 时，C# 可以用 `base.TakeDamage(damage)` 进入 UE 父实现一次，原始伤害事件、控制器和来源对象由原生调用栈保留。此示例用它单独验证虚函数分发，实际扣血走 `Hit`。

脚本回调期间不能同步换版。`OnReload` 可以读实时值，恢复中的候选脚本不能通过生成的属性写入、调用蓝图事件或调用伤害父实现。其他场景操作产生的副作用仍需业务自行管理。`EndPlay` 时实时绑定已失效，需要保留的托管状态请在此前写入 `State`。

### 用 C# 发放掉落并通知蓝图

[AMonster.Loot.cs](Managed/Game/AMonster.Loot.cs) 演示了完整写法。让 `LootSource` 指向另一个已登记的 Actor，把 `Stance` 设为 `Alert`，再在蓝图上绑定 `LootChanged` 并调用 `CollectLoot`。成功时 C# 先写回属性，再广播总量。监听者此时就能读到新值。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial int[] LootCounts { get; set; }

[UProperty(BlueprintReadWrite = true)]
public partial AActor? LootSource { get; set; }

[UDelegate]
public partial void LootChanged(int total);
```

| C# 实时属性 | UE 属性 | 读写约定 |
|---|---|---|
| `string` | `FString` | 空串有效，支持非 BMP 字符，拒绝内嵌 NUL 和孤立代理项 |
| `FVector` | `FVector` | 三个有限的双精度数 |
| `int[]` | `TArray<int32>` | getter 返回副本，修改后要赋回属性 |
| `AActor?` | `TObjectPtr<AActor>` | 通过当前世界的登记句柄转换，空引用或已销毁的对象读为 `null`，未登记的有效对象会报错 |
| 标记 `[UEnum]` 的枚举 | `UENUM(BlueprintType)` | 公开、E 开头、底层为 `byte`，必须含零值，拒绝别名和 255 |

以上五种属性使用无参的 `[UProperty(BlueprintReadWrite = true)]`。字符串最多 65,536 个 UTF-16 代码单元，整数数组最多 65,536 项。枚举成员名和数值都参与接口校验。改枚举、字段类型或委托签名要重建原生包。当前支持的对象引用限于已登记的 Actor。

`[UDelegate]` 会导出 `BlueprintAssignable` 动态多播委托，C# 用方法调用触发广播，UE 或蓝图负责订阅。委托最多支持 8 个输入参数，返回 `void`，不接受 `ref` 或 `out`。此处的实包测试用 UE 的 `AddDynamic` 绑定监听器，验证字段类型、委托标记、参数和广播次数。

### 用一个函数传入多个值、返回数组和更新数量

[AMonster.Rewards.cs](Managed/Game/AMonster.Rewards.cs) 定义了 `ResolveLoot`、`RollLoot`、`DecorateLoot` 和 `LootResolved`。以蓝图调用 `ResolveLoot` 为例，输入名称、权重、来源 Actor、姿态和初始数量，可同时得到字符串返回值、更新的数量和奖励明细。下面的调用发生在怪物脚本中，`sourceActor` 是同一世界中另一只已登记的怪物。

```csharp
int quantity = 10;
string display = ResolveLoot("宝箱📦", new FVector(2.25, 3.5, 5.125), sourceActor,
    EMonsterStance.Alert, ref quantity, out int[] rewards);
```

| 传递环节 | 示例行为 |
|---|---|
| UE → C# | UE 反射调用 `[UFunction]` 方法 `ResolveLoot`。生成的 UE 节点把 `ref` 映射为 `UPARAM(ref)`，把 `out` 映射为输出引脚 |
| C# → UE → C# | `RollLoot` 是八参数的 `BlueprintNativeEvent`。没有蓝图覆盖时，UE 回调当前 DLL 的 `RollLoot_Implementation`，由它计算明细、更新数量和返回版本标签 |
| C# → 蓝图 | `DecorateLoot` 是 `BlueprintImplementableEvent`。装甲蓝图拼接总数，未覆盖时 C# 使用原标签 |
| C# → UE 监听者 | `LootResolved` 广播最终字符串、数量和整数数组。实包用动态委托接收并逐项对照 |

新签名沿用实时属性支持的八类值，包括 `int`、`float`、`bool`、`string`、`FVector`、`int[]`、`AActor?` 和标记了 `[UEnum]` 的字节枚举。函数可用其中一种作为返回值或返回 `void`。字符串和数组须非空引用。使用公开的 `partial` 类，普通函数保留方法体，事件和委托写成 `public partial` 声明。暂不支持重载、可选参数、泛型函数和 `in`。

原有零参数或单个 `int` 且返回 `int` 或 `void` 的签名继续直接调用。复杂签名由 [Roslyn 生成器](Tools/BehaviorGenerator/BehaviorGenerator.Calls.cs) 和 [UE 导出器](Tools/ScriptExport/FunctionEmitter.cs) 生成两端代码。每次同步调用都有自己的参数存储，输入按值复制，所有输出转换成功后才一起写回。这个保证仅限本次调用的返回值和引用参数，已经触发的事件或世界状态变化不会自动撤回。改变参数名、类型、方向或返回类型都需要重新生成并打包。

### 验证界面关闭后的热更

在项目根目录运行 `./Build.ps1`。已有本版本的 Windows 包时，可单独运行 `./Verify-Monster.ps1`。普通启动仍进入扫描界面。自动测试在独立目录启动 [MonsterLab](Content/Orbit/Maps/MonsterLab.umap)，同一进程中有一个预放的蓝图怪物、一个 UE 动态创建的蓝图怪物和一个 C# 创建的原生怪物。前两个有网格，第三个没有网格。

| 实例 | 初始血量 | 无 UI 的 V1 攻击 | 换 V2 后攻击 | 切回 V1 后攻击 |
|---|---:|---:|---:|---:|
| 预放、UE 动态创建的 BP_Monster | 180 | 173 | 159 | 152 |
| C# 创建的 AMonster | 100 | 93 | 79 | 72 |

三次攻击的参数都是 7。脚本在关闭界面且第一次攻击完成后才编译 V2。测试检查进程号、顶层控件数量、Actor 编号和序号、Tick、BeginPlay、换版和旧上下文回收。重建 UI 后再单独销毁一只怪物。打开报告可切换三张实测截图。

同一进程另创建两个镜头外的实例。每轮先检查上一轮血量是否保留，再分别设为 90 和 160，测试禁用伤害、恢复伤害、倍率和事件回调。原始记录在报告旁的 `events.csv`。

| 验证项 | V1 | V2 | 回到 V1 |
|---|---:|---:|---:|
| 原生怪物扣血量 | 7 | 14 | 7 |
| 护甲蓝图扣血量 | 12 | 19 | 12 |
| 蓝图收到的新血量 | 148 | 141 | 148 |
| `TakeDamage(3)` 的返回值 | 4 | 5 | 4 |
| 每次调用触发的原生伤害事件数 | 1 | 1 | 1 |
| 原生怪物掉落总数，奖励参数为 3 | 13 | 16 | 13 |
| 护甲怪物掉落总数，奖励参数为 5 | 15 | 20 | 15 |
| 装甲蓝图 `ResolveLoot` 返回值 | 宝箱📦/V1#15 | 宝箱📦/V2#20 | 宝箱📦/V1#15 |
| `ref quantity`，初始值 10 | 15 | 20 | 15 |
| `out rewards` | [2,3,5,5] | [2,3,5,10] | [2,3,5,5] |

`calls.csv` 记录通过 UE 反射调用的六次结果和多播回读。运行 `./Verify-Monster.ps1 -TestCallFailure` 会另建隔离包，在临时 V2 中让内层函数计算出新值后返回带 NUL 的非法字符串。测试检查异常传到外层、原生调用方的两个缓冲值仍为 `37` 和 `[123,456]`，并继续验证回到 V1。这个开关不会改写项目源码和普通测试报告。

`types.csv` 记录两只怪物各三次采样。每轮先读取上轮的标签、向量、数组、来源对象和枚举，再从 UE 设置本轮输入。C# 读取数组 `[2, 3, 5]`，追加奖励乘以版本号，广播一次总数。脚本核对每个字段及两次换版前后的对象身份。

```powershell
$evidence = (Get-Content out/MonsterRun.path -Raw).Trim()
Invoke-Item "$evidence/report.html"
```

需要重新创建示例资产时，先编译编辑器，再运行 `./Tools/Assets/New-MonsterBlueprint.ps1 -Replace` 重建父蓝图和地图，随后用 `./Tools/Assets/New-ArmoredMonster.ps1 -Replace` 重建子蓝图。后者会在另一个编辑器进程重载子蓝图并执行四张图。两条命令都会覆盖对应的示例资产。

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

- [ActorWorld](Managed/Bindings/ActorWorld.cs) 随世界会话启动和释放，关闭面板后仍可用。仅在 UE 游戏线程调用。UIKit 验证程序没有 UE 世界，`view.World` 为 `null`。
- 使用完整的 `/Game/目录/资产名.资产名_C` 生成类路径。支持可实例化的 Actor 蓝图，保留原有 `SpawnTargetPoint`。类同步加载，在世界会话期间由 UE 强引用。找不到类或类不可实例化会抛出 `TypeLoadException`。蓝图的默认碰撞策略等设置可能阻止生成。
- [原生注册表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitActors.cpp) 用弱引用跟踪创建的 Actor 和组件，通过挂载代数和不复用的序号识别对象。UE 从其他路径销毁 Actor 时，销毁回调会撤销登记。卸载时清理其余目标，释放类缓存。
- `GetClassPath()` 查询实际类路径。`GetRootComponent()` 返回根组件，`FindSceneComponent(name)` 按运行时名称区分大小写查找，缺失返回 `null`。支持 `USceneComponent` 及派生类共有的位置、旋转、缩放、方向、子组件数量、插槽查询和可见性操作。`GetRelativeTransform()` 查询相对变换，`GetComponentToWorld()` 查询世界变换。父 Actor 销毁后，组件的 `IsValid()` 返回 `false`，读写抛出 `ObjectDisposedException`。
- 同一 Actor 的 C# 代理仍被引用时，`FindActor` 和 `GetOwner` 复用该实例。销毁后 `FindActor` 返回 `null`，旧引用的读写、重复销毁或作为另一个调用的参数都会抛出 `ObjectDisposedException`。未登记的外部 Owner 不归此注册表管理，查询会报告不支持。
- `FVector` 以三个 double 传递，位置单位为厘米。`SetActorLocation` 返回移动结果，可选 `teleport`。目前固定关闭 Sweep，没有暴露碰撞命中结果。`FRotator` 以度表示俯仰、偏航和翻滚。接口还支持缩放、方向、速度、碰撞、隐藏、Owner、标签、距离、点积、Tick 间隔和寿命。

### 接入自己的蓝图

在 UE 编辑器中把 Actor 蓝图放入 [Content/Orbit/Blueprints](Content/Orbit/Blueprints)，或将其目录加入 [DirectoriesToAlwaysCook](Config/DefaultGame.ini)。扫描界面使用两个示例蓝图。需要重建时，先编译 `OrbitEditor Win64 Development`，再运行 [New-ScanBlueprints.ps1](Tools/Assets/New-ScanBlueprints.ps1)。已有文件需要显式指定 `-Replace`。脚本把已编译的 OrbitBridge 编辑器模块复制到临时项目，重载资产并验证组件。运行游戏不需要 Python。

如要沿用扫描示例，请使用可移动根组件和名为 `SignalMesh` 的可移动子组件。它们是扫描界面的约定，通用 `SpawnActor` 没有这两个要求。更改 [V2.cs](Managed/Versions/V2.cs) 中的 `TargetClass`，运行 `./Build-Patch.ps1`，切到 V2 后重置。前提是目标资产已随包烘焙。添加全新 uasset 需要另行烘焙和分发。当前未实现动态挂载资源包、任意蓝图变量或自定义蓝图函数调用。

## 在蓝图里挂载 C# 脚本

1. 用 UE 5.7 打开 `Orbit.uproject`，在 `Content/Orbit/Blueprints` 中打开 `BP_ScanTarget`，选中 `ManagedScript`。新 Actor 蓝图可在 **Add Component** 搜索 `Orbit Scan Target Script`，脚本类型由生成的组件指定。
2. 在 **Details** 中设置 `Max Charge`、`Charge Scale`、`Can Charge`。将当前蓝图的场景组件从 **Components** 拖到 `Signal Source`，或从下拉框选 `SignalMesh`。若拖动时切换了选中项，可先锁定 Details。拖放要求本蓝图将组件暴露为变量，继承的组件可用下拉框。引用保存为 FName，改名后要重新指定。这个示例需要有效引用。
3. 在蓝图图表里拖出 `ManagedScript` 引用，从引脚搜索 `Charge`，给 `Amount` 传 3，返回累计能量。也可调用 `Query Limit`、`Query Height` 和 `Query Ticks`。高度以厘米的百分之一为单位。绑定前调用返回 -1。
4. 两份蓝图共用 [ScanTargetScript.cs](Managed/Game/ScanTargetScript.cs)。在 [V2.cs](Managed/Versions/V2.cs) 中改 `ChargeMultiplier`，按上面的补丁流程更新。无需更改蓝图连线。

| 蓝图 | Max Charge | Charge Scale | V1 单次增量 | V2 单次增量 |
|---|---:|---:|---:|---:|
| BP_ScanTarget | 120 | 1 | 3 | 6 |
| BP_ScanRelay | 240 | 2 | 6 | 12 |

### 从 C# 导出属性和蓝图节点

在 `Managed/Game` 中添加公开、非泛型、具有公开无参构造函数的脚本。例如下面的计数器使用共享的 `int` 作为状态。

```csharp
using Orbit.Contracts;

namespace Orbit.Game;

[OrbitScript]
public sealed class CounterScript : ActorScript<int>
{
    [OrbitProperty(100)]
    public int Capacity { get; private set; }

    [OrbitFunction]
    public int Add(int amount)
    {
        State = Math.Min(Capacity, State + amount);
        return State;
    }
}
```

关闭编辑器后执行 `./Generate.ps1`，再构建 `OrbitEditor Win64 Development` 并重开工程。发布时运行 `./Build.ps1`。生成器先扫描编译后的业务程序集，生成 [OrbitScriptTypes.h](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h)，再交给 UHT 生成 UE 反射代码。

- `[OrbitProperty]` 支持 `int`、`float`、`bool` 和同一个 Actor 上的 `USceneComponent`。标量标记要写同类型默认值，组件不写默认值。属性需要公开 getter，setter 可为 private。默认在首次绑定及换版时读取数值。实时标量需使用 `BlueprintReadWrite = true` 和 `partial` 属性。组件拿到的是可查询实时位置的代理。
- `[OrbitFunction]` 与 `[UFunction]` 支持相同的公开实例方法签名。每个方法生成 `BlueprintCallable` 节点。绑定时创建委托，调用时按槽位分发。旧的通用 [Orbit Script Component](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptComponent.h) 仍可按类名挂载未标记的脚本并用 `Send Script Event` 调用。
- 类名、导出属性及其默认值、节点签名和参数名变化都应重新生成并构建原生包。只改方法实现可以热更。[ScriptBinder](Managed/Host/ScriptBinder.cs) 在恢复活动脚本之前校验接口指纹，拒绝与原生组件不兼容的候选 DLL。没有活动实例的脚本会在首次挂载时检查。

### 生命周期

| 回调 | 触发时机 |
|---|---|
| `BeginPlay()` | 首次绑定到活动世界，每个组件实例独立执行 |
| `Tick(float deltaSeconds)` | UE 组件在游戏线程 Tick，单位为秒 |
| `OnEvent(string name, int value)` | UE 同步调用当前版本的脚本 |
| `OnReload()` | 新 C# 实例接收原 Owner 和状态副本后执行，不会重复 BeginPlay |
| `EndPlay(int reason)` | UE 结束组件生命周期。若宿主先解绑，传 -1，此时 Owner 可能已经失效 |

[ActorScript<TState>](Managed/Contracts/ActorScript.cs) 将跨版本数据保存在 `State`。使用共享程序集中的无托管引用值类型，比如 [ScanScriptState](Managed/Contracts/ScanScriptState.cs)。普通脚本字段会随实例替换而重置。[ActorScripts](Managed/Host/ActorScripts.cs) 以 Actor 句柄和原生组件编号区分实例，先在候选 DLL 中恢复所有活动脚本，再切换界面。缺失类型或状态不兼容会拒绝补丁。请避免在换版回调中产生不可回滚的外部副作用。

[UOrbitWorldSubsystem](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitWorldSubsystem.h) 在世界开始运行时启动 [GameEntry](Managed/Game/GameEntry.cs)。C# 创建的 Actor 在引擎初始化回调中预登记，UE 创建的 Actor 由内部组件发起登记。关闭 UI 只解除面板绑定，世界结束时才释放世界会话。桥接层只负责销毁自己创建的 Actor，UE 创建的 Actor 仍由 UE 管理。

## 如何自动生成

1. [OrbitPanel.h](Source/Orbit/OrbitPanel.h) 用 `UPROPERTY(meta=(OrbitBind))` 选择要导出的控件。[OrbitLayout.cpp](Source/Orbit/OrbitLayout.cpp) 以同名 FName 创建实际 UMG 实例。新增已支持类型的控件时，两处名字、类型要匹配。
2. [UHT 扩展](Tools/UhtExport/OrbitExport.cs) 运行于 UE 自带的 .NET 8 构建工具。它从 UHT 读取项目字段、UMG 公开方法、属性访问器和无参事件，写入 `Intermediate/Bindings/surface.json`。例如进度条 GetPercent 从属性访问器获得。
3. [Api.json](Tools/Generator/Api.json) 指定 13 个 UMG 方法和 42 个必选的 Actor、组件方法。`$auto` 按 UE 声明类启用自动选择。只有公开的原生实例方法进入候选集，自动绑定还需满足蓝图可调用、原生函数可见、可转换且没有名称冲突等条件。[WorldPlanner](Tools/Generator/WorldPlanner.cs) 先按清单顺序分配必选方法，再按类名和方法名排序自动项。必选项缺失、歧义或无法适配会使生成失败。自动项遇到这些限制会写入跳过原因。
4. [生成器](Tools/Generator/Program.cs) 输出 [C# 代理](Managed/Bindings/OrbitBindings.g.cs) 和 [C++ 函数表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl)。两端校验同一份接口指纹。生成物随项目保留，不要手改。
5. [OrbitBridge](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBridge.cpp) 按名字查找控件并保存弱引用。C# 仅拿到带挂载代数的句柄，读写通过 [WidgetHandle](Managed/Bindings/WidgetHandle.cs) 的 Cdecl 函数指针进入原生访问器。按钮走常驻 UObject，再由当前面板分发 C# 事件。

### 查看哪些引擎方法可以直接调用

运行 `./Generate.ps1` 后打开[可搜索的绑定报告](out/Bindings/index.html)，或读取 [coverage.json](out/Bindings/coverage.json)。搜索 UE 名称、C# 声明、类型或跳过原因。例如搜索 `K2_SetRelativeTransform` 可看到去掉 `K2_` 前缀的业务方法。表中的槽位从世界函数表开头计数，前 22 个入口用于对象登记、创建、脚本交互等固定操作。

| UE 5.7.4 声明类 | 扫描 | 必选 | 自动 | 跳过 |
|---|---:|---:|---:|---:|
| `AActor` | 124 | 29 | 65 | 30 |
| `UActorComponent` | 23 | 0 | 19 | 4 |
| `USceneComponent` | 55 | 13 | 39 | 3 |
| `UPrimitiveComponent` | 157 | 0 | 144 | 13 |
| `UMaterialInstanceDynamic` | 26 | 0 | 8 | 18 |
| 合计 | 385 | 42 | 275 | 68 |

统计只覆盖上述五类被 UHT 导出的候选方法。跳过的 68 项中，43 项缺少类型转换，17 项未向蓝图公开调用，5 项已弃用，另有 3 项由注册表或手写代理处理。例如 `GetComponentsByTag` 需要 `TSubclassOf<UActorComponent>` 和非场景组件代理，`GetTextureParameterValue` 需要纹理对象代理。UMG 的 13 个控件、13 个方法和 5 种事件单独计数。

`UActorComponent` 的这 19 个方法目前通过 `USceneComponent` 及其子类调用。普通的非场景组件还没有独立代理。查询到网格时可以直接用 C# 类型匹配，从父节点或按名字查到的同一组件会复用仍存活的代理。

```csharp
if (target.FindSceneComponent("SignalMesh") is UPrimitiveComponent mesh)
{
    var pose = mesh.GetRelativeTransform();
    mesh.SetRelativeTransform(pose with { Scale3D = new FVector(1.5, 1.5, 1.5) });
    string profile = mesh.GetCollisionProfileName();
    int materials = mesh.GetNumMaterials();
}
```

[FTransform](Managed/Bindings/FTransform.cs) 按位置、XYZW 四元数、缩放传递 10 个 double。无旋转用 `FQuat.Identity`，默认的全零四元数会被拒绝。带命中参数的移动方法固定关闭 Sweep，省略 `FHitResult`。调用 `GetActorBounds` 等方法时可直接使用 `out`。

[扫描业务](Managed/Game/ScanScreen.cs) 在两个版本中都调用自动生成的 `SetRelativeTransform`。[实包检查](Managed/Host/AutomaticBindingProbe.cs) 抽测 22 个自动方法，覆盖大坐标、视点、包围盒、网格层级、材质数量和碰撞配置。完整的 317 个方法通过编译、链接和双端槽位检查。生成器重排 UHT 输入后，双端代码、UIKit 表和报告须保持逐字节一致。

### 从 C# 读写网格材质

[ScanScreen.ApplyMaterial](Managed/Game/ScanScreen.cs) 在 V2 上第一次刷新时为网格创建动态材质。后续扫描会修改同一实例的 `Color` 参数，绿色通道随进度变化。切回 V1 后，网格恢复在 [ScanState](Managed/Contracts/IScanScreen.cs) 中记录的原材质。以下片段可在已加载的示例场景中运行。

```csharp
if (target.FindSceneComponent("SignalMesh") is UPrimitiveComponent mesh)
{
    string[] slots = mesh.GetMaterialSlotNames();
    ECollisionEnabled collision = mesh.GetCollisionEnabled();
    var parent = world.LoadMaterial("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
    var active = mesh.CreateDynamicMaterialInstance(0, parent, "");
    if (active != null)
    {
        active.SetVectorParameterValue("Color", new FLinearColor(0.5f, 0.24f, 1f));
        FLinearColor value = active.GetVectorParameterValue("Color");
    }
}
```

- [UObject 代理](Managed/Bindings/UObject.cs) 覆盖关卡、材质接口、动态材质和物理材质。`GetMaterial` 可以返回 `UMaterialInstanceDynamic`，空对象读为 `null`。同一世界中同一原生对象复用仍存活的代理。托管引用不会阻止 UE 回收对象，跨世界或失效句柄不能继续传给 UE。
- `LoadMaterial` 在游戏线程同步加载已烘焙的 `/Game/` 或 `/Engine/` 资产。示例打包时额外烘焙 `/Engine/BasicShapes`。业务调用需确保资源已随包发布，并由 UE 保留需要长期存活的对象。
- [数组](Managed/Bindings/WorldArrays.cs) 支持 Actor、场景组件、图元组件的对象数组和名称数组返回。独立的 `out` 数组直接映射为返回值。每次返回快照，栈缓冲不足时至多重取一次，最多 65,536 个句柄或含长度前缀的 UTF-16 单元。自定义图元数据支持有限的 `float[]`，超出 UE 容量时整次拒绝。
- [枚举表](Tools/Generator/EnumCatalog.cs) 由 UHT 读取，当前为实际绑定方法生成 15 个枚举。公开成员的名称和值参与接口指纹。C# 和 C++ 按允许的实际数值校验输入，包括非连续值。隐藏值只保留返回的原数值。位标志和 UHT 无法确定数值的枚举暂不导出。

[实包探针](Managed/Host/TypedBindingProbe.cs) 用 65 个 Actor 验证数组扩容和引用顺序，用碰撞通道及 Tick 组验证枚举。执行 `./Verify.ps1` 后打开本轮的 `report.html`，可以点击 6 次换版的材质读数回看对应截图。窗口中的 UMG 覆盖场景，色块来自材质参数读回，未包含光照和后处理。

## 热更边界

[WorldSession](Managed/Host/WorldSession.cs) 管理模块和脚本，按需关联 [PanelSession](Managed/Host/PanelSession.cs)。[GameModule](Managed/Host/GameModule.cs) 从字节流加载新 DLL，每个版本单独使用可回收的 AssemblyLoadContext。可以从界面触发换版，也可以在游戏线程通过 `FOrbitBridge::ReloadWorld` 切换到指定版本。换版检查程序集、版本和接口指纹，用状态副本恢复活动对象，成功后解绑旧回调并请求卸载。坏 DLL 被拒绝时旧版继续响应。

当前每个进程支持一个活动游戏世界和至多一个面板。对象访问限游戏线程。暂未支持自定义 Character、Widget 父类、任意虚函数覆盖和运行中新增 UE 反射成员。示例将 FText 转为普通字符串，未保留本地化键。控件布局、原生函数表、宿主和共享契约变化需重新构建。当前没有通用批量提交、方法差分或性能验证。仅运行可信本地 DLL，接口指纹不验证发布者。任意补丁的外部副作用和执行期间的故障没有通用回滚保证。

状态副本中保留了同一个 Actor 引用。补丁在 `Open()` 中对原生对象产生的副作用不会随状态副本一起回滚。建议把破坏性操作放在明确的游戏事件中，避免在换版初始化时销毁共享对象。

## 构建和复验

本机使用 UE 5.7.4、VS 2026 的 MSVC 14.44、Windows SDK 10.0.26100、.NET SDK 11.0.100 x64。默认 UE 根目录是 `C:\Program Files\Epic Games\UE_5.7`，可传入 `-Engine` 更改。普通启动进入引擎自带的 Entry，怪物测试进入 MonsterLab。

| 命令 | 用途 |
|---|---|
| `./Build.ps1` | 重新导出、生成、构建、打包、自动验证，然后把验证通过的 V2 附到演示目录 |
| `./Generate.ps1` | 从 C# 导出 Actor 和脚本组件，扫描 UHT，生成双端绑定 |
| `./Verify-Monster.ps1` | 验证无 UI 换版、复杂函数调用、实时属性、掉落多播、蓝图覆盖、父调用、重建 UI 和单独销毁 |
| `./Verify-Monster.ps1 -TestCallFailure` | 验证嵌套回调失败时的参数保护，报告目录见 `out/CallFailureRun.path` |
| `dotnet build UnrealBindings.slnx -c Release` | 编译 C# 解决方案，默认使用已生成的绑定 |
| `./Test-Generator.ps1` | 检查 Roslyn 诊断、脚本导出、自动选择、双端槽位、报告完整性、重排一致性、UIKit 表隔离和错误签名 |
| `./Build.ps1 -SkipUE` | 仅用于托管层改动。对比原生绑定、生成的脚本组件头文件和已打包 EXE 的哈希，再更新托管端并复验 |
| `./Verify.ps1` | 隔离一份现有包重新验证，默认不更新演示目录 |
| `./Verify.ps1 -TestSchemaMismatch` | 第 28 步仅移除 QueryHeight 的导出标记，验证拒绝不兼容 DLL、旧版状态延续和回收。报告目录见 `out/SchemaRun.path` |
| `./Report.ps1` | 重新生成最近一次通过的交互式报告 |

要复验编辑器功能，在 PowerShell 中从项目根目录执行以下命令。

```powershell
$ue = 'C:\Program Files\Epic Games\UE_5.7\Engine'
./Generate.ps1
& "$ue\Build\BatchFiles\Build.bat" OrbitEditor Win64 Development "-Project=$PWD\Orbit.uproject" -WaitMutex -NoHotReloadFromIDE
& "$ue\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\Orbit.uproject" -unattended -nop4 -nosound -NullRHI -nosplash "-ExecCmds=Automation RunTests Orbit.Editor." "-TestExit=Automation Test Queue Empty" -stdout
```

`CallFrame` 检查参数和返回槽的传输、类型校验和错误状态。`ScriptBuffer` 检查五种类型的原生传输、短缓冲和无效输入。`ComponentReference` 在 Details 控件上模拟拖放，验证同蓝图的场景组件可以写入，跨蓝图同名组件和非场景组件会被拒绝。`BlueprintNodes` 在内存里连接、编译和执行含 `Charge` 的蓝图函数图，验证没有运行时宿主时返回 -1。Shipping 探针通过 UE 的 `ProcessEvent` 调用同一组 UFUNCTION，验证真实 C# 返回值。

[最近一次运行路径](out/LastRun.path) 指向 `out/Test-*/Evidence`。打开 `report.html` 可逐步查看 30 张截图、蓝图类、组件和脚本读数。验证脚本在隔离包中先排除 Patch，经过真实的 Slate 命中测试、按下与抬起，先试损坏的 DLL，再在游戏运行中编译并投放 V2。对照进程号、7 个 UI 对象 ID、程序和资源哈希及每次切换后的弱引用。测试专用的主动 GC 只在设置 ORBIT_PROBE 的验证进程启用。

脚本探针每步向主目标发送 `Charge(3)`。第 11 至 16 步同时向第二个由 UE 创建的目标发送事件。第 14 步两者从各自的 12 和 9 增加到 18 和 15。第 28 步临时编译缺少活动脚本的 V2，检查拒绝、卸载及 V1 继续工作。第 29 步再创建一个 UE 目标，最后验证解绑后它仍存活。详见 `scripts.csv`、`external.csv` 和 `rejected.txt`。常规运行不自动投递这些探针事件。

UE 通过世界遍历单独核对场景，`actors.txt` 和 `components.txt` 记录托管代理校验。第 10 步由 C# 销毁，第 23 步先由 UE 主动销毁，再点击重置。第 25 步在 V2 创建立方体，第 27 步切回 V1 继续控制同一组件。六次换版和三次重置均检查身份和有效性。退出前先卸载面板，再显式停止世界会话，确认没有残留的受管目标。
