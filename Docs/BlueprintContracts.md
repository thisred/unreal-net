# 让蓝图向游戏逻辑提供契约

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
