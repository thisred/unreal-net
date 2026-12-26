# 从 C# 父类使用已有组件

蓝图子类可以自己配置相机、碰撞体和移动组件。C# 父类用 `[BindComponent]` 声明需要的名称和类型，所有符合要求的子类都能使用同一段逻辑。绑定不创建组件，不改变 SCS 层级，也不在 C++ 父类中额外声明同名属性。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass, ActorDefaults(BlueprintRoot = true)]
public sealed partial class ACameraPawn : APawn
{
    [BindComponent] public partial UCameraComponent Camera { get; }

    [BindComponent(Name = "Cursor", Optional = true)]
    public partial UStaticMeshComponent? Marker { get; }

    [UFunction]
    public void ShowCursor()
    {
        Camera.SetFieldOfView(45f);
        Marker?.SetVisibility(true);
    }
}
```

1. 在公开的 `[UClass]` Actor 或 Pawn 上声明公开、只读的 `partial` 属性。使用当前项目的 `Orbit.Bindings` 原生组件类型，包括非场景组件。不要在同一个属性上组合 `[UProperty]`、`[DefaultComponent]` 或 `[BindWidget]`。
2. 运行 `prepare` 生成原生父类。给蓝图子类添加名为 `Camera` 的相机。可选的网格名为 `Cursor`。名称默认取属性名，也可用 `Name` 指定，支持字母、数字、下划线和连字符。名称拼写应与编辑器一致。每个名称在继承链上只能绑定一次。
3. 在 UE 编辑器编译子蓝图，或运行 `blueprints` 扫描。插件会检查本级及继承的 SCS 节点和原生默认组件。缺少必需组件，或已有组件的类型与声明不兼容时，会报告对应的蓝图、名称和类型。抽象蓝图可以将缺失的组件留给具体子类补充。修改绑定名称、类型或可选性后需要重新运行 `prepare` 并重建发布包。
4. 在游戏线程中、组件完成创建后读取属性。每次读取都会按当前 Actor 查找，组件重建后可获取新实例。缺少必需组件时抛出 `InvalidOperationException`。只有 `Optional = true` 可以在缺失时返回 `null`，类型错误始终抛出 `InvalidCastException`。

对运行时动态创建的组件，可以直接调用 `actor.FindComponentByName<UCameraComponent>("Camera")`。此查询允许缺失，不要求在编辑器模板中存在。若需要访问托管组件脚本，先用基类 `UActorComponent` 查询并调用 `GetScript<T>()`。如需由 C# 父类创建组件，使用 `[DefaultComponent]`。将根组件交由蓝图提供时可以单独设置 `[ActorDefaults(BlueprintRoot = true)]`。

## 限制托管组件的宿主

在 `UActorComponent` 或 `USceneComponent` 上声明 `[RequiresOwner(typeof(ACameraPawn))]`，可将它限制到同一托管程序集中的 `[UClass]` Actor 及其派生类。组件子类继承这个限制，可以进一步收窄。宿主可以用 `[DefaultComponent]` 创建组件，蓝图也可以自行添加组件。

```csharp
[UClass, RequiresOwner(typeof(ACameraPawn))]
public sealed partial class UCameraMode : UActorComponent
{
    [UFunction(ExposeCallStatus = true)]
    public int ReadMode()
    {
        var pawn = Owner.GetScript<ACameraPawn>()
            ?? throw new InvalidOperationException("Camera pawn has not started.");
        return pawn.Marker == null ? 0 : 1;
    }
}
```

导出器检查默认子对象。蓝图编译、`blueprints` 扫描和 Cook 检查本地与继承的组件模板以及目标为自身、组件类型固定的添加节点。目标或类型由连线动态提供时，插件在绑定前检查实际宿主。宿主类型匹配并不保证宿主脚本已开始运行。

普通同步 `[UFunction]` 的 `ExposeCallStatus = true` 保留原节点及其返回值，另生成 `ReadModeWithStatus`。蓝图先判断 `bCallSucceeded`，再读取结果。成功返回的 0、负数和 false 都有效。绑定、分发或参数转换失败以及未捕获的托管异常会使该输出为 false。此选项不能用于蓝图事件、接口、委托、RPC 或复制通知。首次声明或更改这两项配置后，重新运行 `prepare` 并编译原生模块。

## 验证

在 UnrealBindings 根目录执行 `./Tools/Tests/Test-SdkCompatibility.ps1`。该套件覆盖生成的访问器、声明冲突、可空性、继承、编辑器元数据和运行时组件查询。工程级验证还应在 UE 中编译实际子蓝图，检查缺少必需组件时的报错，并在发布包里确认原有组件层级和交互。
