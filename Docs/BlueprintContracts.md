# 让蓝图向游戏逻辑提供契约

## 先确定状态由谁持有

同一个 C# 父类需要支持多个独立蓝图子类时，把玩法状态声明为父类或可复用组件的 `[UProperty]`。需要可选的表现回调时使用 `BlueprintImplementableEvent` 或组件委托。需要无蓝图实现时也能执行的行为时，使用带默认实现的 `BlueprintNativeEvent`。必需的原生组件用 `[BindComponent]` 声明，让编辑器、命令行和 Cook 都能检查组件模板。

`BlueprintContract` 适用于消费已有外部对象的接口。如果父类必须对自身或所属 Actor 调用 `Resolve`，且所有注册项都指向它的具体蓝图子类，运行时仍然依赖这些子类。可以新建一个直接继承该父类的蓝图，只添加必需组件，在没有代理注册项的情况下验证完整玩法。

## 适配外部蓝图

游戏代码用 C# 接口描述需要的数据和回调。每个参与的蓝图通过独立的 `partial` 声明实现该接口。代理仍由 `blueprints` 命令生成，重扫保留独立文件。若蓝图删除了接口依赖的属性或函数，更新生成代码后 C# 编译器会指出缺少的实现。

例如，假设项目已有两个位于 `/Game/Doors` 下的蓝图，均提供整数属性 `Health` 和无参函数 `Open`。在游戏中定义契约和使用它的规则。

```csharp
namespace Game;

public interface IDoor
{
    int Health { get; }
    void Open();
}

internal static class DoorRules
{
    internal static void TryOpen(IDoor door)
    {
        if (door.Health > 0) door.Open();
    }
}
```

在单独的适配文件中注册具体视图。此例假定两个代理都由扫描生成。若字段名不同，可以在同一个分部类里显式实现接口成员。

```csharp
using Game;
using Orbit.Bindings;

namespace Orbit.Blueprints.Doors;

public sealed partial class BP_VaultProxy : IDoor;
public sealed partial class BP_DoorProxy : IDoor;

internal static class DoorBindings
{
    private static readonly BlueprintContract<IDoor, AActor> Doors =
        new BlueprintContract<IDoor, AActor>().Bind<BP_VaultProxy>().Bind<BP_DoorProxy>();

    public static void Interact(AActor? target)
    {
        if (Doors.TryResolve(target) is { } door) DoorRules.TryOpen(door);
    }
}
```

- `Bind<TView>()` 返回新映射，原映射不变。优先选择第一个匹配的 UE 类型。子类和父类都有效时，请先声明子类。重复注册同一路径会抛出异常。
- `TryResolve` 对空对象或不兼容的类型返回 `null`。必需依赖可使用 `Resolve`，类型不匹配时报告契约名、实际 Actor 或 UObject 的类路径和候选路径。两种方式均保留游戏线程、世界和生命期检查。
- Actor 使用 `AActor`，控件和其他对象使用 `UObject`，组件使用 `UActorComponent`。解析使用 UE 的 `IsA` 判断，不会加载蓝图资产。请让映射由游戏模块持有，切换 DLL 后在新模块内重新创建。
- 若要限制某个蓝图分支专用的可调用节点，把该节点放在该分支持有的脚本组件或专用父类中。契约映射只决定该对象能使用哪套实现，不能隐藏继承的 `UFunction`。

运行 [Test-BlueprintContract.ps1](../Tools/Tests/Test-BlueprintContract.ps1) 可单独检查生成代理、选择顺序和错误诊断。该测试也随 Windows SDK 兼容性套件执行。

## 在干净目录中恢复蓝图代理

已使用生成代理的工程可在编辑器准备完成后运行一次 `./unreal-net.ps1 blueprints <工程目录> -Snapshot`，将 `Managed/UnrealNetBlueprints.snapshot.zip` 纳入版本控制。压缩包包含按资产路径排序的扫描 JSON 和 SHA-256 校验值。校验用于发现文件损坏，仍应从可信版本库取得快照。旧工程没有这个文件时保持原流程。

- 删除缓存和 `Managed/UnrealNetBlueprints.g.cs` 后，`prepare`、离线 `compile` 或 `build` 会用快照及当前 UHT 导出的类型重新生成缺失的代理。已有源码不会被快照覆盖。已有快照且编辑器构建清单缺失时，`blueprints` 也会先自动准备。
- 扫描会同时识别旧版 `/Script/Engine.UserDefinedStruct` 和当前的用户结构体登记路径。无需为了刷新快照而重新保存旧结构体资产。
- 启用快照后，普通 `blueprints`、编辑器手动刷新和保存资产后的自动刷新都用同一次扫描更新代理和快照。未启用快照的项目仍然只更新代理。提交前应检查这两份文件的差异，布局发生变化后重新构建。
- 发布前，生成器检查源码签名与已有快照的校验值。遇到手工修改、快照损坏或其他发布进程占用时停止。两个文件都要更新时先替换快照，若源码替换失败则恢复原快照。若进程被强制终止，重新运行 `blueprints` 并检查两份文件后再构建。
- 对启用快照的项目，CLI 的 `build`、`server` 在打包前构建编辑器模块并完整扫描资产，在隔离目录生成两份代理，分别使用实时扫描结果和快照。任一份与项目源码不一致都会停止发布，不会用检查结果覆盖文件。

[Test-BlueprintSnapshot.ps1](../Tools/Tests/Test-BlueprintSnapshot.ps1) 可在没有 UE 进程的情况下检查编辑器和命令行生成、失败回滚、恢复、确定性、过期布局和校验失败。
