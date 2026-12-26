# unreal-net · 在 Unreal Engine 中用 C# 写游戏逻辑

**[启动更新与失败回退](Docs/StartupUpdates.md)**　Win64 Shipping 可在游戏入口运行前检查签名清单、下载 DLL，断网时使用已验证的本地版本。

**[多玩法接入与后台下载](Docs/GameplayFeatures.md)**　UE 5.9 Win64 可以把玩法入口、私有 C# 库和专属 IoStore 分块放到基础包外，在运行中的大厅下载、续传并安装后进入。

**[Power Shift · UE 5.9 双工程对照](Docs/PowerShift/README.md)**　用同一套资源分别运行 [原生 C++](Samples/PowerShiftNative) 和 [C#](Samples/PowerShiftManaged) 三间机关解谜。可以对照门的运动、压力板逻辑和同一局游戏中的 DLL 热更新。

新项目从 [FirstGame](Samples/FirstGame) 开始。它只有一个 UE C++ 游戏模块、一个 C# 入口和一个 C# Actor。想先看 UMG、蓝图和怪物战斗，可以直接[运行 Orbit 示例](#快速开始)。

## 空白工程接入

在 Windows x64 安装 PowerShell 7.2+、.NET 11 x64 SDK、UE 5.9 和能构建 UE C++ 项目的 MSVC 工具链。在仓库根目录打开 PowerShell。将 `D:\Games\MyGame` 换成一个空目录，末级目录名用字母开头的英文标识符。

```powershell
./unreal-net.ps1 init D:\Games\MyGame
./unreal-net.ps1 compile D:\Games\MyGame -Open
```

关闭编辑器后运行 `compile`。首次构建或原生输入变更时，它会生成绑定、编译 UE 模块和 C# 代码并安装本地 .NET 运行时。只改方法时直接更新 DLL，可动态注册的反射变化在后台启动 UE 校验并发布。`-Open` 在成功后打开项目。需要强制重建时仍可运行 `prepare`。使用现成模板时跳过 `init`，把路径换成 `./Samples/FirstGame`。UE 安装在其他位置时，给 `compile`、`prepare`、`generate` 或 `build` 加上 `-Engine 'D:\Epic\UE_5.9'`。也可以执行 `./Pack-Sdk.ps1`，解压 `out/UnrealNet-SDK.zip`，在解压目录运行上面的命令。源码包不含 Orbit 游戏、蓝图资产或预生成的绑定。

默认使用 UE 5.9。工具先查找已注册的引擎，再检查用户目录和 Program Files 下的 `Epic Games/UE_5.9`。新项目会[自动生成引擎组件绑定](#直接用-c-调用引擎组件)，无需编写 JSON。5.9 空项目在 `Config/DefaultGame.ini` 排除了 Landmass 笔刷材质的 `Internal` 和 `Sprite` 目录，以避免打包时引用编辑器资源。如果项目需要这些材质，请检查这两条 `DirectoriesToNeverCook`。工具不会给已有工程追加排除项。编辑器模块构建日志保存在项目的 `Intermediate/UnrealNet/EditorBuild.txt`。

### 在 UE 编辑器里写 C#

打开关卡编辑器的 **工具 → C# · Unreal .NET**。模板使用 UE 自带的空地图，Beacon 没有可见网格。用单人「播放」在编辑器内运行游戏（PIE），可在大纲中选中 Beacon 查看位置和 `DistanceMoved`。

| 菜单 | 何时使用 |
|---|---|
| **编译 C#** | 日常保存后点这里。播放时优先更新方法，停止播放后编译 V1 并更新反射类型 |
| C# 类型与编译诊断… | 按类名、类型或文件名搜索，查看直接依赖和引用，点击源码位置跳转 |
| 保存后自动编译 C# | 在当前项目为自己开启文件监视。默认关闭，播放中只记录变动 |
| 创建 C# Actor… | 停止播放后输入 `AMyPickup`，工具会创建 `Managed/AMyPickup.cs`，编译并注册类型 |
| 预览动态 C# Actor… | 输入 `AMyPickup`，在当前非分区关卡的原点生成并选中一个临时实例 |
| 创建 C# 派生蓝图… | 输入已经编译的 `AMyPickup`，生成可保存的父蓝图和一份可编辑的 `BP_MyPickup` |
| 打开 C# 项目 | 用系统关联的 IDE 打开游戏的 `.csproj` |
| 手动热更 → 更新 C# 方法 | 只尝试增量编译，不进入整包替换流程 |
| 手动热更 → 替换 C# DLL | 直接编译并加载兼容的 V2，重建脚本实例并调用 `OnReload` |
| 恢复 C# 原版 | 播放中重新加载最近编译的 V1，保留原生对象和已发生的移动 |

### 从类型和错误跳转到源码

在 **C# 类型与编译诊断** 中选择一个类型，右侧列出它直接依赖的反射类型，以及哪些类型会直接或间接引用它。点击关联名称可继续查看。索引对应最近一次 `prepare` 或停止播放后成功编译的版本，PIE 临时补丁不改变索引。索引包括 `[UClass]`、`[UStruct]` 和 `[UEnum]`。分析范围包括继承、字段、属性、参数、返回值和容器元素。方法体内部的调用、字符串路径和蓝图资产引用不属于该索引。

升级到带类型索引的 SDK 后，先关闭编辑器并运行一次 `prepare`，同时更新编辑器模块和导出器缓存。

编译失败时，窗口保留可用的类型列表，同时列出最多 100 条带源码位置的诊断。点击文件名会请求 UE 源码编辑器打开对应行列，若 IDE 不支持则尝试系统默认程序。只为当前项目内仍然存在的 C# 文件提供链接。无法确认源码的类型仍可查看依赖。索引 `EditorIndex.json` 由工具生成，无需维护，也不参与游戏协议或打包。

**保存后自动编译 C#** 监视 `Managed/` 内的源码，忽略 `bin/`、`obj/` 和生成文件。最后一次修改后等待约 0.75 秒。播放中、编译中或有模态窗口时会推迟，空闲后再处理。播放期间仍可以用下面的手动入口立即更新方法。自动编译不会自动确认换 DLL，也不会运行 `prepare`。开关按本机用户和项目保存。

### 用一个入口编译 C#

升级 SDK 后关闭对应项目的编辑器，运行一次 `prepare -Open`。日常在 IDE 里保存文件，点 **工具 → C# · Unreal .NET → 编译 C#**。单人 PIE 里也能使用这个入口。

- **更新已有同步方法**　Roslyn 在后台生成差异，原世界的下一次调用就能看到变化。例如修改 [Power Shift 的 HUD 标题](Samples/PowerShiftManaged/README.md#对照一次热更新)。脚本实例、私有字段、委托和订阅保持不变，不会重跑 `BeginPlay`、`OnReload` 或已经进入的方法。没有变化时跳过更新。
- **新增普通方法和辅助类**　可以加入非泛型的同步实例方法或静态方法。新辅助类只含普通方法，使用 `internal` 或嵌套的 `private`，不加基类、接口和反射标记。可以放在同一文件，也可在使用标准 SDK 默认源码规则的项目中另建 `.cs` 文件。项目有自定义 `Compile`、导入或排除规则时会要求完整编译。
- **调整私有辅助方法的参数**　同一程序集内只经普通调用访问的私有方法，可以保留名称和返回类型，改变基本类型参数列表并一并修改调用方。Roslyn 会插入新签名并重新编译调用点，旧签名留在运行时。当前 PIE 期间不能再使用已停用的签名。委托捕获、反射调用、重载冲突等无法安全判断的情况会要求完整编译。
- **需要完整编译**　单入口项目修改异步方法、迭代器、含 lambda 的方法或其他不支持增量更新的声明时，插件先在临时目录编译并检查兼容性。只有反射声明兼容才询问是否替换。确认会加载 V2（启用 `GAME_PATCH`）、重建脚本实例并调用 `OnReload`，普通 C# 字段可能重置。取消会保留当前实例和原有补丁。编译报错时修复后再试。
- **反射声明变化**　插件提示停止 PIE 后再点「编译 C#」，或提示关闭编辑器运行 `prepare`。日志会尽量列出触发变化的类或成员。插件不会主动结束 PIE 或关闭编辑器。

**要让下次播放也生效，停止 PIE 后再点一次「编译 C#」**。播放期间的方法更新和 DLL 替换只对当前会话生效。多玩法工程可更新当前玩法入口或私有库中单个程序集的方法，不能在对局中替换玩法包。详见[多玩法加载](Docs/GameplayFeatures.md)。

**试一次整包替换**　打开 `Managed/AMyGameBeacon.cs`，播放后把第二个步长从 25 改为 37，保存并点「编译 C#」，确认替换，再点「恢复 C# 原版」。同一个 Actor 的 X 坐标应从 110 变到 147，再变到 157。每次变更都等到下一帧才写入 UE。记录在项目的 `Binaries/UnrealNet/Win64/Beacon.csv`，编译日志可在输出日志中搜 `LogUnrealNetEditor`。

### 不重启编辑器试一次属性变更

1. 在 **工具 → C# · Unreal .NET** 创建 `AMyPickup`，等编译完成后用「预览动态 C# Actor…」输入同一个名字。在细节面板里把 `ActivationCount` 改成 37。
2. 在 `Managed/AMyPickup.cs` 的类体里加入下面的属性，保存，点「编译 C#」。保持编辑器打开，修改反射结构前先停止 PIE。

```csharp
[UProperty(12, BlueprintReadWrite = true)]
public partial int StackCount { get; set; }
```

3. 重新选中原实例，检查 `ActivationCount` 仍是 37，`StackCount` 为 12。播放、热更、回退时，计数依次为 38、39、40。也可以在 `StartWorld` 中调用 `world.SpawnActor<AMyPickup>(new FVector(100, 0, 0))` 创建另一个实例。

编辑器通过 [动态类型模块](Tools/Editor/UnrealNetEditor/Private/UnrealNetDynamicClass.cpp) 在内存中编译 UE 蓝图类，生成真实反射属性。重建属性时 UE 可以替换实例，旧对象指针和字段偏移不能复用。按名字和类型保留原值，新增或改类型的字段使用 C# 声明的默认值。删除会丢弃原值。改名时可用 `[FormerlySerializedAs]` 保留原值。已有对象上的普通 C# 字段仍需自行迁移。

| 改动 | 所需操作 |
|---|---|
| 同步方法体、新增普通方法或辅助类、安全的私有方法改参 | PIE 里点「编译 C#」，方法更新保留原实例和当前 `GAME_PATCH` 分支 |
| 异步方法、迭代器、lambda | PIE 里点「编译 C#」，反射声明兼容时可确认替换 DLL。即使没有改动也想执行 `OnReload` 时用「手动热更 → 替换 C# DLL」 |
| 新增简单 `[UClass]` Actor，增删或改变反射属性 | 停止 PIE，点「编译 C#」。数值、布尔支持只读配置和实时读写。字符串、向量、对象引用、字节枚举、结构体及[数组、字典和集合](#按-id名称或品质查道具)支持实时读写 |
| 已由原生头生成的简单 Actor、组件或 UObject | 原生类型没有关卡实例、已加载的组件模板或仍存活的 UObject 实例时，可以用「编译 C#」更新。`SpawnActor<T>`、`AddComponent<T>` 和 `World.NewObject<T>` 在 PIE 中优先使用动态类 |
| 新增 `[UFunction]`、`BlueprintNativeEvent` 或 `BlueprintImplementableEvent` | 简单 Actor、组件和 UObject 上可使用 0 到 16 个参数，包括对象引用、字节枚举、结构体及[数组、字典和集合](#按-id名称或品质查道具)，支持 `ref/out`。停止 PIE 后点「编译 C#」 |
| 新增 `[UDelegate]` 动态多播委托 | 停止 PIE 后点「编译 C#」。在子蓝图绑定事件，最多 8 个按值输入 |
| [结构体增删成员、结构体或属性改名](#修改已有结构体) | 动态注册的结构体停止 PIE 后点「编译 C#」。同名同类型的成员保留原值。仅调整源码中的声明顺序不改变布局 |
| 新增直接继承 [UObject](#不重启编辑器添加-uobject) 的简单类或修改其反射属性 | 停止 PIE，点「编译 C#」。用 `World.NewObject<T>()` 创建，使用 `T?` 或 `UObject?` 反射属性持有 |
| 新建 [C# 继承链](#在编辑器里添加子类)、扩展已有基类，或给父类增加属性、函数、事件和委托 | 支持以 `AActor`、`AActor<TState>`、`UObject`、`UActorComponent` 和 `USceneComponent` 为根的简单类。停止 PIE，点「编译 C#」 |
| 新增直接继承 [UActorComponent 或 USceneComponent](#用-c-定义-actorcomponent-和-scenecomponent) 的简单组件，修改其反射属性 | 停止 PIE，点「编译 C#」。需要在「添加组件」里使用时，再点「创建 C# 派生蓝图…」 |
| 给 Actor [声明默认组件](#在-c-里声明默认组件和绑定-enhanced-input)、调整 `Parent` 挂点 | 停止 PIE，点「编译 C#」。创建 Actor 时可以用 `Root = true` 指定场景根 |
| 调整 `[UProperty]` 分类、提示、数值范围、编辑条件或实例可见性 | 停止 PIE，点「编译 C#」，保留同名同类型的值 |
| 新建 `[ActorDefaults]`，修改标签和 Tick 分组 | 停止 PIE，点「编译 C#」。命名根组件 `RootName` 在建类时指定，已有根的变更见[下文](#在-c-里声明默认组件和绑定-enhanced-input) |
| 新增 `[CharacterDefaults]` 或 `[CameraDefaults]`，调整已有设置 | 停止 PIE，点「编译 C#」，检查角色和相机的蓝图默认值。重新打包使用 `build` |
| 新增 `[ActorClassProperty]` 或调整父类约束 | 停止 PIE，点「编译 C#」。重新绑定时不符合约束的已有选择会读作 `null` |
| 新增组件选择器 | 关闭编辑器后运行 `prepare -Open`，发布时重新 `build`。只改方法体仍可热更 |
| 反射属性、函数、事件、委托、[结构体](#用结构体保存好友分组)或容器引用 [自定义 Actor](#直接引用自定义-actor)、[组件](#直接引用自定义组件) 或 [UObject](#让蓝图直接引用具体的-uobject-类型) | 简单类停止 PIE 后点「编译 C#」，支持嵌套结构体、自引用和双向引用。动态类可以直接引用已由 UHT 注册的类 |
| 添加 [Pawn、Character、PlayerController](#用-c-指定玩家角色和控制器) 或切换默认玩家 | 停止 PIE，点「编译 C#」，重新播放。原生伤害重写仍需 `prepare` |
| 重写原生伤害，删除或改名已有类，更换父类，切换抽象与具体类，改变绑定范围 | 关闭编辑器后运行 `prepare -Open` 或双击项目的 `out/OpenEditor.lnk`。已有动态父蓝图不会自动迁移到原生类 |

升级插件或移动 SDK 后先关闭编辑器，重新运行一次 `prepare`。之后可以直接双击 `.uproject`。运行 `prepare` 会刷新原生声明和编辑器基线。

### 在编辑器里添加子类

将以下代码放进项目的 `Managed` 目录。停止 PIE，点 **编译 C#**。也可以先编译基类，再添加子类。每一层都写 `[UClass]`，继承的属性和函数只在首次声明时标注。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public abstract partial class ARewardBase : AActor
{
    [UProperty(10, BlueprintReadWrite = true)]
    public partial int Points { get; set; }

    [UFunction]
    public virtual int Score(int bonus) => Points + bonus;
}

[UClass]
public sealed partial class AScorePickup : ARewardBase
{
    public override int Score(int bonus) => base.Score(bonus) * 2;
}
```

在另一个 Actor 的 `BeginPlay` 中通过基类访问实例，`score` 的值为 26。

```csharp
var pickup = World.SpawnActor<AScorePickup>(new FVector(0, 500, 0));
var score = pickup.GetScript<ARewardBase>()?.Score(3);
```

- 用 `SpawnActor<T>`、`World.NewObject<T>` 或 `AddComponent<T>` 创建实例时选具体类。查询脚本或组件时可以用抽象基类。
- 修改父类后再次编译，插件按父类到子类的顺序更新蓝图。已编辑的同名同类型属性保留原值，新增属性使用声明的默认值。已发布函数要改引脚时，先增加新函数并迁移调用方。
- 点 **创建 C# 派生蓝图…**，输入 `AScorePickup`。插件保存 `Generated/CS_RewardBase` 和 `Generated/CS_ScorePickup`，并创建可编辑的 `BP_ScorePickup`。将生成的两组 `.uasset` 和 `.json` 连同子蓝图一起提交。无需为抽象类或其他分支单独创建子蓝图。
- 必须原生注册的类（如重写原生伤害处理的 Actor）会让同一棵继承树及它直接或间接依赖的反射类型一起走原生注册。单向引用这些原生类的其他类仍可动态编译。循环引用涉及原生类时整个环都需要原生注册。改动原生声明后运行 `prepare`，发布前重新 `build`。

[Test-DynamicHierarchy.ps1](Tools/Tests/Test-DynamicHierarchy.ps1) 覆盖四类继承树、父类字段迁移、PIE 换版、蓝图保存和冷启动。加 `-WithNativeBase` 会先用 `prepare` 生成两层 Actor 父类，再在编辑器中添加第三层。加 `-WithShipping` 还会打包 Win64 Shipping，加载烘焙后的子蓝图并验证 `V1 → V2 → V1`。

### 保存 C# Actor 并用蓝图扩展

1. 停止 PIE，使用「创建 C# Actor…」创建 `AMyPickup`。已有这个类就直接编译。若关卡中仍有该类型的临时预览实例，先记下需要保留的值再移除预览。预览对象不会自动转成关卡对象。
2. 选择 **工具 → C# · Unreal .NET → 创建 C# 派生蓝图…**，输入 `AMyPickup`。在内容浏览器中打开 `Content/UnrealNet/BP_MyPickup`，添加网格、组件或蓝图变量，设置继承的 `ActivationCount` 默认值为 17。编译并保存蓝图。
3. 把 `BP_MyPickup` 拖进关卡，设置这个实例的 `ActivationCount` 为 37。修改 C# 父类的属性并点「编译 C#」。保存子蓝图和关卡。重新打开关卡时，子蓝图默认值仍为 17，实例仍为 37。播放后 C# 的 `BeginPlay` 会将实例值加到 38。

| 文件 | 谁来修改 |
|---|---|
| `Managed/AMyPickup.cs` | 在 C# 中维护属性声明和行为 |
| `Content/UnrealNet/Generated/CS_MyPickup.uasset` 和同名 `.json` | 插件生成并同步父类及属性描述。保留名称和路径，将两个文件一并纳入版本管理 |
| `Content/UnrealNet/Generated/Enums/` 和 `Structs/` | 将引用到的枚举和结构体资产与父蓝图一同保存，声明在 C# 中维护 |
| `Content/UnrealNet/BP_MyPickup.uasset` | 自己编辑的子蓝图。创建操作会拒绝覆盖现有同名资产 |
| 关卡 `.umap` | 在 UE 里保存摆放位置和实例覆盖值 |

已放入地图的父子蓝图都通过运行时的 `AOrbitBlueprintActor` 调用 C#。泛型 `SpawnActor<AMyPickup>` 创建注册的 C# 类。要使用美术人员编辑的网格和默认值，请指定子蓝图路径，并确保该资产参与烘焙。

```csharp
var type = world.LoadActorClass("/Game/UnrealNet/BP_MyPickup.BP_MyPickup_C");
var pickup = world.SpawnActor(type, new FVector(100, 0, 0));
```

当前已验证 Win64 单人 PIE 和非分区关卡。C# 属性改名或删除后，检查引用旧字段的蓝图节点并重新编译。不要在生成的父蓝图中手写逻辑。打包前会校验父蓝图、配套描述和当前 C# 声明。结构变更需要重新打包，已运行的游戏可以继续热更兼容的行为。

### Shipping 如何选择创建的类型

在独立项目中，`World.SpawnActor<T>()`、`World.NewObject<T>()` 和 `AddComponent<T>()` 共用相同的规则。游戏代码无需区分 PIE 和 Win64 Shipping。

| 创建方式 | Win64 Shipping 中使用的 UE 类 |
|---|---|
| 泛型创建，已保存对应的 `CS_` 蓝图 | 烘焙后的 `/Game/UnrealNet/Generated/CS_*` 类，与蓝图强类型引脚一致 |
| 泛型创建，没有保存对应的蓝图 | UHT 生成的原生类 |
| 显式加载 `BP_MyPickup.BP_MyPickup_C` 再生成 | 指定的用户子蓝图，保留其覆盖值 |

**保存范围**　为一个类创建派生蓝图时，插件在动态注册的类之间沿继承关系和反射强类型引用双向查找，把相连的类一并保存为 `CS_` 资产。比如 `UInventory` 持有 `AItem?`，为 `AItem` 创建子蓝图时也会保存 `CS_Inventory`。只有选中的类会生成 `BP_`。普通方法中的局部变量不影响保存范围。 对已经原生注册的目标，生成的蓝图直接引用它的 UClass。

**升级旧项目**　更新 SDK 后先运行一次 `prepare -Open`，停止 PIE，点「编译 C#」。检查并提交新增的 `Generated/CS_*.uasset` 和配套的 `.json`。如果有同名原生实例已摆在关卡里，需自行迁移这些实例。工厂只影响新建对象。

**打包和热更**　`build` 校验保存的类型、继承和引用关系，自动把生成类纳入基础包。首次创建时会按需加载对应的蓝图并核对 C# 类型全名和反射布局。如果已登记的资产缺失或不兼容，创建会报错，避免写入错误类型的对象。改变保存范围或布局后需要重新打包。仅修改方法体仍可换 DLL。通过字符串路径加载的用户子蓝图仍由项目安排烘焙。

### 在编辑器里新增自定义 USTRUCT 属性

在 `AMyPickup.cs` 中，把结构体写到 Actor 类外。公开类型名以 `F` 开头，成员用带 `[UProperty]` 的公开自动属性。

```csharp
[UStruct]
public struct FItemStack
{
    public FItemStack() { }

    [UProperty] public int Count { get; set; }
    [UProperty] public float Weight { get; set; }
    [UProperty] public bool IsRare { get; set; }
    [UProperty] public int[] Ids { get; set; } = [];
}
```

把下面的属性和方法放在 `AMyPickup` 类内。停止 PIE，点「编译 C#」，选中实例，在细节面板展开 `Reward`。给 `Count` 设置不同的值，播放时在蓝图中调用 `AddItem`，每个实例各自加一。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial FItemStack Reward { get; set; }

[UFunction]
public int AddItem()
{
    var reward = Reward;
    reward.Count++;
    Reward = reward;
    return Reward.Count;
}
```

结构体和数组读出的是副本，修改后要整体赋回。基本成员类型包括 `int`、`float`、`bool`、`string`、`FVector`、`int[]`。字符串和数组用非空引用类型声明，结构体写入 `default` 时这两类成员会读回空串和空数组。成员也可以直接使用 C# 自定义 Actor、UObject、ActorComponent 和 SceneComponent 的可空类型，见[用结构体保存好友分组](#用结构体保存好友分组)。

### 让蓝图交换两组道具

把以下代码加入同一个 Actor。蓝图可以通过 `Backpack` 编辑道具列表，用 `SwapItems` 交换一组物品并取得交换前的内容。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial FItemStack[] Backpack { get; set; }

[UFunction]
public FItemStack[] SwapItems(FItemStack[] incoming, ref FItemStack equipped, out FItemStack previous)
{
    previous = equipped;
    if (incoming.Length > 0)
    {
        equipped = incoming[0];
    }
    var old = Backpack;
    Backpack = incoming;
    return old;
}
```

`FItemStack` 和 `FItemStack[]` 都可以作为普通函数、蓝图原生事件和蓝图实现事件的输入、返回值、`ref` 和 `out`。蓝图里的 `ref` 需要连接可写变量，`out` 是独立输出引脚。数组对应 `TArray<FItemStack>`，清空请赋 `[]`，不要传 `null`。单个结构体或整个结构体数组编码后最多 65,536 字节，包含数组长度和每项的长度。

创建派生蓝图时，将生成的 `Content/UnrealNet/Generated/Structs/UE_FItemStack.uasset` 一起提交。

### 修改已有结构体

例如给上面的 `FItemStack` 增加 `[UProperty] public int Bonus { get; set; }`。停止 PIE，点 **编译 C#**。即使 `Bonus` 排在 `Count` 前面，子蓝图默认值和关卡里各个实例原有的 `Count` 也会保留。新成员使用 UE 默认值，此处为 `0`。旧实例不会执行 C# 构造函数来填充新字段。

| 修改 | 迁移结果 |
| --- | --- |
| 新增或删除成员 | 同名同类型成员保留原值，包括嵌套结构体、数组和字典中的值。删除的成员不再可用 |
| 仅调整源码声明顺序 | 导出器按成员名排序，反射布局不变 |
| 结构体、结构体成员或类属性改名 | 用 `[FormerlySerializedAs("旧名")]` 标注新声明，保留原标识和旧值。不加标记时按删除旧成员、增加新成员处理 |
| 同名改类型、仅改变名称大小写 | 编译拒绝并指出冲突成员。改用新的字段名，显式转换旧值 |

插件会更新受影响的生成结构体、父蓝图和类描述。请一起提交这些文件。用户子蓝图和关卡不会自动写回，旧资产在加载时按原字段标识读取。删除成员前检查蓝图里拆分的引脚和读写节点。修改 UE 原生声明仍需 `prepare`，Shipping 变更布局需重新 `build`。已运行的游戏不能靠更换 DLL 迁移反射布局。

例如把原来的 `FInventoryState` 改为 `FStoredBag`，其中的整数字段 `Count` 改为 `Amount`。在类属性上也可用相同标记。标记里写原 C# 名称，包括布尔属性在内都不需要手写 UE 前缀。

```csharp
[UStruct, FormerlySerializedAs("FInventoryState")]
public struct FStoredBag
{
    [UProperty, FormerlySerializedAs("Count")]
    public int Amount { get; set; }
}

[UClass]
public partial class ACarrier : AActor
{
    [UProperty(BlueprintReadWrite = true), FormerlySerializedAs("Inventory")]
    public partial FStoredBag Bag { get; set; }
}
```

保留这个标记。每个声明只能指定一个旧名，不能同时改类型、复用另一个现有字段名或串联多个旧名。生成的结构体资产仍保存在原来的 `UE_FInventoryState` 路径，详情面板使用新名字。此功能用于动态蓝图和结构体，原生 UHT 资产改名仍需单独安排迁移。

### 背包中的嵌套结构体和集合

在前面的 `FItemStack` 同级声明以下两个类型。把装备实例、品质、来源和数量放在同一份状态里。

```csharp
[UEnum]
public enum EItemGrade : byte { Common = 0, Rare = 7, Epic = 42 }

[UStruct]
public struct FInventoryState
{
    public FInventoryState() { }

    [UProperty] public FItemStack Current { get; set; }
    [UProperty] public EItemGrade Grade { get; set; }
    [UProperty] public AActor? Source { get; set; }
    [UProperty] public UObject? Asset { get; set; }
    [UProperty] public Dictionary<int, int> Counts { get; set; } = [];
    [UProperty] public HashSet<int> Flags { get; set; } = [];
}
```

在 Actor 中声明实时属性，记录一次拾取。停止 PIE 后点「编译 C#」，展开 `Inventory`，给两个实例设置不同的数量。播放时从蓝图调用 `CollectItem`，检查各自的数量和标记。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial FInventoryState Inventory { get; set; }

[UFunction]
public int CollectItem(int itemId)
{
    var state = Inventory;
    state.Counts.TryGetValue(itemId, out int old);
    state.Counts[itemId] = old + 1;
    state.Flags.Add(itemId);
    state.Grade = EItemGrade.Rare;
    state.Source = this;
    state.Asset = GetLevel();
    Inventory = state;
    return state.Counts[itemId];
}
```

### 按 ID、名称或品质查道具

在 Actor 类外定义一页背包。数组保留显示顺序，字典按 ID 查找。两份数据独立存储。

```csharp
[UStruct]
public struct FLootPage
{
    public FLootPage() { }

    [UProperty] public FItemStack[] Entries { get; set; } = [];
    [UProperty] public Dictionary<int, FItemStack> Indexed { get; set; } = [];
}
```

把以下成员放进 Actor。在蓝图调用 `IndexLoot`，再展开 `CatalogPage`，可以分别查看数组与字典。读出的集合是副本，修改后将整个属性赋回。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial FLootPage CatalogPage { get; set; }

[UProperty(BlueprintReadWrite = true)]
public partial Dictionary<string, UObject?> CatalogLinks { get; set; }

[UProperty(BlueprintReadWrite = true)]
public partial HashSet<AActor?> CatalogSources { get; set; }

[UFunction]
public Dictionary<EItemGrade, FItemStack> IndexLoot(int itemId, FItemStack item, EItemGrade grade)
{
    var page = CatalogPage;
    page.Entries = [.. page.Entries, item];
    page.Indexed[itemId] = item;
    CatalogPage = page;
    CatalogLinks = new() { ["关卡"] = GetLevel(), ["空值"] = null };
    CatalogSources = [this, null];
    return new() { [grade] = item };
}
```

| C# 声明 | 可用组合 |
|---|---|
| `Dictionary<TKey, TValue>` | 键选 `int`、`string` 或标有 `[UEnum]` 的字节枚举。值选 `int`、自定义 `[UStruct]` 或可空对象引用 |
| `HashSet<T>` | `int`、`string`、上述枚举或可空对象引用 |
| `T[]` | `int`、自定义 `[UStruct]` 或可空对象引用 |

可空对象引用包括 `AActor?`、`UObject?` 和用 `[UClass]` 声明的 [自定义 Actor](#直接引用自定义-actor)、[自定义组件](#直接引用自定义组件) 及 [自定义 UObject](#用-c-创建有原生属性的-uobject)，例如 `AWeaponBase?`、`UChargeCell?` 和 `UFriendState?`。

这些组合可以用作结构体成员、实时属性、函数和蓝图事件的输入、返回值及 `ref/out`。蓝图使用对应的 Map、Set 和 Array 引脚。集合本身用非空类型声明，清空时赋 `[]`。直接嵌套容器、结构体键和对象键尚未支持。多播委托需要传递字典、集合或对象数组时，用带 `[UStruct]` 的类型包装。

- 字符串键和集合成员按 UE 的 `FString` 规则比较。ASCII 字母忽略大小写，`"Potion"` 与 `"potion"` 不能同时写入。`"é"` 和 `"É"` 可以共存。不要依赖 Map 和 Set 的迭代顺序。
- 对象元素可以为空，代理按当前世界检查有效性。数组保留重复引用，集合按对象身份去重。跨版本保留相同的反射声明，热更业务方法即可。
- 结构体根算第一层，最多 16 层。每个独立 Map、Set、对象数组、结构体或结构体数组编码后最多 65,536 字节，嵌套内容计入总量。原生侧另限制单个结构体数组的元素裸大小总和、单个通用 Map 的键值裸大小总和各不超过 512 KiB。独立的 `Dictionary<int, int>` 和 `HashSet<int>` 分别最多 8,191 对和 16,383 项。请将依赖的结构体和枚举资产一起纳入版本管理。

编辑器用 [UUserDefinedStruct](Tools/Editor/UnrealNetEditor/Private/UnrealNetStructs.cpp) 提供可展开的蓝图属性。`prepare` 为原生类生成 `USTRUCT(BlueprintType)`。两种路径共用[按成员传输的读写协议](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitStructBuffer.cpp)，UE 完整校验后才替换实例值。C# 构造函数里的初始化值不会成为蓝图默认值。

### 只查询或修改一个元素

对于 Actor 的顶层实时容器属性，生成器会添加同名的 `Live` 访问器。比如 `CatalogById` 提供整份快照，`CatalogByIdLive` 直接指向当前实例的 UE 字典。把下面代码放进已有 `FItemStack` 和 `Backpack` 的 Actor。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial Dictionary<int, FItemStack> CatalogById { get; set; }

[UProperty(BlueprintReadWrite = true)]
public partial HashSet<int> ItemFlags { get; set; }

[UFunction]
public bool UseOne(int itemId)
{
    var items = CatalogByIdLive;
    if (!items.TryGetValue(itemId, out var stack) || stack.Count <= 0)
    {
        return false;
    }
    if (stack.Count == 1)
    {
        return items.Remove(itemId);
    }
    stack.Count--;
    return items.TryUpdate(itemId, stack);
}
```

在业务方法里可以直接写 `CatalogByIdLive.TryAdd(42, new FItemStack { Count = 3 })`。调用 `UseOne(42)` 后，蓝图能直接读到剩余数量 2。一次查询和一次更新各经过一次同步原生调用。读取结构体成员得到独立副本，改动后只需写回该元素。

| 操作 | 字典 | 数组 | 集合 |
|---|---|---|---|
| 数量 | `Count` | `Count` | `Count` |
| 查询 | `TryGetValue(key, out value)`、`ContainsKey(key)` | `TryGet(index, out value)` | `Contains(value)` |
| 添加 | `TryAdd(key, value)` | `Add(value)` 追加到末尾 | `Add(value)` |
| 修改 | `TryUpdate(key, value)` 仅更新已有键，`Set(key, value)` 可新增 | `TrySet(index, value)` 或 `Set(index, value)` | `TryReplace(old, next)` 要求旧值存在且新值未占用 |
| 删除 | `Remove(key)` | `RemoveAt(index)` 保持顺序 | `Remove(value)` |

- 写入可直接调用 `CatalogByIdLive.Set(42, stack)`。如需索引器赋值，先存局部变量 `var items = CatalogByIdLive;`，再写 `items[42] = stack;`。直接给值类型属性返回值的索引器赋值会触发 C# 的 CS1612。
- 重复添加或删除不存在的键、集合成员时返回 `false`。数组越界时 `TryGet`、`TrySet`、`RemoveAt` 返回 `false`，索引器则抛出异常。对于引用值，`TryGetValue` 返回 `true` 且值为 `null` 表示键存在。
- `Live` 从 Actor 的实时属性开始，支持沿结构体成员继续访问内部容器。函数和事件参数仍按值传递。Actor 销毁或脚本退役后请重新取得访问器。名字冲突时生成器保留业务成员，使用 `LiveView` 等后缀并给出 ORBIT002 提示。
- 请求和响应各自的上限是 65,536 字节，请求包含 8 字节头、可选的成员路径及带标签的键和值。单元素写入可以让通用容器超过整份快照的字节上限，此时仍可按键或下标读写，读取完整快照会失败。数组和通用字典、集合最多可通过此接口增长到 65,536 项，整数字典和整数集合沿用 8,191 对和 16,383 项的上限。
- 升级到带嵌套单元素操作的 SDK 时，编辑器工程先运行一次 `prepare`，已发布的游戏需要重打原生包。之后兼容的方法体可以继续热更。

### 直接修改嵌套结构体里的容器

沿用上面的 `FItemStack.Ids`、`Inventory` 和 `CatalogPage`。在 Actor 中加入以下方法，先用 `IndexLoot` 放入一个道具，再调用 `AppendId`。蓝图能在 `Indexed` 里看到新增编号，独立存储的 `Entries` 保持原值。

```csharp
[UFunction]
public bool AppendId(int itemId, int id)
{
    var items = CatalogPageLive.Indexed;
    if (!items.ContainsKey(itemId))
    {
        return false;
    }
    items.At(itemId).Ids.Add(id);
    return true;
}
```

| 想做的事 | C# 调用 |
|---|---|
| 查询当前道具的第一个编号 | `InventoryLive.Current.Ids.TryGet(0, out int id)` |
| 修改数量或添加新键 | `InventoryLive.Counts.Set(42, 3)` |
| 删除一个标记 | `InventoryLive.Flags.Remove(7)` |
| 修改数组中第一个道具的编号 | `CatalogPageLive.Entries.At(0).Ids.TrySet(0, 9)` |
| 从字典中指定的道具移除一个编号 | `CatalogByIdLive.At(42).Ids.RemoveAt(0)` |

- `At` 适用于包含容器的结构体元素。跨命名空间时，导入结构体所在的命名空间即可使用扩展方法。访问器只保存路径，执行末端操作时才调用一次原生接口。上面的 `ContainsKey` 是额外一次查询，已知键存在时可以省略。
- 保存 `var ids = items.At(42).Ids;` 后，每次访问都查找当前键 42。删除再插入该键会读到新值。数组按当前下标定位，移除前面的元素会改变该位置对应的道具。
- 中途的键或下标不存在时，末端操作会抛出 `KeyNotFoundException`，包括 `TrySet`。只有末端的下标越界时，`TrySet` 才返回 `false`。路径最多经过 16 层结构体，成员和元素选择合计最多 32 步。
- 每次写操作立即生效。避免随后把先前读到的整份快照写回同一属性，否则会覆盖这次修改。

### 测量实时容器属性的读写开销

在 Win64 上运行 `./Test-Editor.ps1 -MeasureContainers`。脚本会完成编辑器验证、Shipping 打包和 V1 → V2 → V1 热更。在 V2 中，[测试代码](Tools/Benchmarks/ContainerBenchmark.cs)只对生成的父蓝图实例计时，退出时恢复原值。

- `MapRead` 和 `MapWrite` 测量一次完整的 `Dictionary<int, FItemStack>` 属性读或写。`PageRead` 和 `PageWrite` 测量 `FLootPage`，其中数组和字典各有相同数量的道具。
- 每种属性分别测试 1、64 和 256 件道具。预热一轮后再测九轮，每轮轮换用例顺序。数据准备、写后核对和文件输出都在计时区间外。
- `out/Editor-*/Containers.csv` 保存每轮原始数据，`Containers.json` 汇总中位数。`MedianUs` 是每次操作的微秒数，`ManagedBytes` 只统计调用线程的托管分配，不含 UE 原生内存。

结构体和容器属性在一次原生调用中读回，临时字节缓冲区在调用结束时归还。C# 仍然获得独立快照。若一帧内要改动大部分道具，可先取一次快照，在本地改完后整体写回。

用 `./Test-Editor.ps1 -MeasureElements` 对比整份快照和单元素操作。脚本会执行编辑器回归、打包并热更到 V2，在同一进程的同一 Actor 上交替测量两种方式。[基准代码](Tools/Benchmarks/ElementBenchmark.cs)覆盖道具字典、道具数组和整数集合的查询、修改、添加、删除。数组在尾部添加和删除，中间删除还需移动后续元素。每种规模预热后记录九轮，结果在 `out/Editor-*/Elements.csv` 和 `Elements.json`。每次写操作都立即让 UE 看到结果，整份快照的写操作包含读取、修改和整体写回。

用 `./Test-Editor.ps1 -MeasureNested` 复测[嵌套容器](Tools/Benchmarks/NestedBenchmark.cs)，也可同时指定 `-MeasureElements`。在 `out/Editor-*/Nested.csv` 查看原始记录，`Nested.json` 给出九轮中位数。下表中的 N 分别取 1、64、256。

| 场景 | 单次操作目标 | 对照组读取的范围 |
|---|---|---|
| Map / Array | 页内字典或数组中的一个道具 | 整页，字典和数组各 N 项 |
| Deep | 页内字典中一个道具的编号，单个道具固定有两个编号 | 同上 |
| Set / Current | 库存标记集合或当前道具的编号数组 | 整份库存，集合和编号各 N 项 |
| Item | `CatalogByIdLive.At(key).Ids` 中一个编号 | 上一版的 `CatalogByIdLive[key]`，只读一个含 N 个编号的道具 |

修改、添加、删除的对照组都包含读出和写回。每次测量都会重新构造访问路径，数组的添加和删除位于末尾。选择方案时也要看绝对耗时，较小的道具可能一次读完整个元素更快。

### UE 反射字段缓存

以 `CatalogPageLive.Indexed.At(42).Ids.TrySet(0, 99)` 为例，UE 首次访问时会解析 Actor 上的 `CatalogPage` 属性，并根据 C# 编码顺序排列 `FLootPage` 和 `FItemStack` 的成员。之后同类型的实例可在游戏线程上复用这些结果。整份结构体快照也复用相同的成员顺序。C# 调用方式不变。

- 蓝图从当前声明类读取属性名。原生生成绑定在需要反射的属性上使用相同的查找入口。缓存按 UE 类型身份区分，使用弱引用，编辑器还会检查 `FieldPathSerialNumber`。同一类型重新编译后，第一次访问会重建过期条目。
- [缓存实现](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitStructBuffer.cpp)只保留字段描述。每次调用仍会定位当前实例、字典键和数组下标，因此容器扩容、移位或整体替换后仍按当前内容访问。纯 C# 集合不经过此路径。
- 游戏线程最多缓存 2,048 个属性和 512 份结构体布局。发生哈希冲突时会校验所属类型和字段名，未命中时重新查找。首次访问、类型重建或频繁淘汰的成本与预热后不同。
- 这次优化涉及原生插件和生成代码。升级 SDK 后需在关闭对应工程的编辑器时执行 `prepare`，发布包需重新构建。兼容的业务逻辑仍可热更。

### 单元素操作的托管分配

生成器与绑定库配套使用时，常规 `Live` 操作会复用写入器。业务代码无需改动。更新 SDK 后先运行 `prepare`，给打包游戏升级时用同版 SDK 重新构建绑定库和业务程序集。旧编码器仍能执行，但会走保守的生命周期管理路径。

- 每个调用线程按需保留一个写入器和一块 64 KiB 缓冲区。操作结束时清掉已使用的字节和脚本引用。重入调用独立借用缓冲区，异常退出也会归还。
- 预热后，实测用例中的整数查询及单元素添加、修改和删除均可达 0 B 托管分配。读出包含字符串、数组的道具仍需创建独立副本。字符串键、枚举键和连续多次 `At` 等路径的构造可能分配对象，可在所属实例及脚本有效时复用路径。
- 自定义 `IScriptElement<T>` 和 `IScriptStructCodec<T>` 默认不复用写入器。只有在所有分支（包括异常分支）都保证不保留、不共享写入器时，才可将静态属性 `SupportsWriterReuse` 声明为 `true`。嵌套调用的任一编码器没有作出该保证时，当前写入器用后即失效。
- `./Test-Editor.ps1 -MeasureElements -MeasureNested` 会检查每个 `Live` 用例九轮分配的中位数。除了读出完整道具的 `MapRead` 和 `ArrayRead`，其余用例只要中位数大于 0 B 就报错。该检查只统计调用线程的托管分配。

### 不重启编辑器新增蓝图函数和事件

在上面的 `AMyPickup` 类里加入以下成员。保留 `partial`，生成器会补上两种事件的调用代码。

```csharp
[UFunction]
public int Grant()
{
    int reward = AdjustReward(7);
    OnReward(reward);
    return reward;
}

[UFunction(BlueprintNativeEvent = true)]
public partial int AdjustReward(int points);

private int AdjustReward_Implementation(int points)
{
    return points * GameEntry.Revision;
}

[UFunction(BlueprintImplementableEvent = true)]
public partial void OnReward(int amount);

[UFunction]
public void RecordReward(int amount)
{
    ActivationCount = amount;
}
```

1. 停止 PIE，点「编译 C#」。在 `BP_MyPickup` 中打开函数的「重写」列表，选择 `AdjustReward`。把父调用的结果加 5 再返回。没有重写时，父蓝图执行 C# 的 `AdjustReward_Implementation`。
2. 在子蓝图的事件图里添加 `Event On Reward`，将执行引脚和 `Amount` 连接到 `Record Reward`。没有实现时，`BlueprintImplementableEvent` 默认不执行逻辑，返回整数的事件默认返回 0。
3. 在子蓝图的 `Event BeginPlay` 后调用 `Grant`，编译并保存蓝图。也可以从 C# 调用 `Grant()`。模板中 `GameEntry.Revision` 在原版为 1，补丁版为 2。每次调用子蓝图上的 `Grant`，预期分别得到 12 和 19。

[函数图生成器](Tools/Editor/UnrealNetEditor/Private/UnrealNetFunctionGraphs.cpp) 在父蓝图里生成真正的 K2 函数图。普通方法是可调用的最终函数，两种事件允许子蓝图重写。新增方法会保留已有图的标识，调用时按方法名查找当前 C# 槽位。停止 PIE 后，可以给普通可调用函数增加按值传入的非容器参数，或重新排列原参数。插件保留函数图标识，按引脚名称和类型匹配旧连线及手填值。新增引脚使用 UE 默认值。

例如将 `int Score(int delta)` 改为 `int Score(int delta, int offset)`，旧节点的 `delta` 连线继续有效，`offset` 初始为 `0`。改为 `Score(int offset, int delta)` 后，两项仍各自保留原值。已有 C# 调用方需要跟着修改。

删除或重命名已发布的函数、删除或改名旧引脚、改类型、改返回值、增加 `ref/out` 或容器引脚、改变事件或委托签名都需要新建入口并迁移调用方。方法体仍可在 PIE 中热更。已发布的游戏要新增函数或修改连线需要重新打包。

#### 测量 Actor 属性和蓝图函数

运行 `./Test-Editor.ps1 -MeasureActors`。脚本在独立项目构建 Win64 Shipping 包，热更到 V2 后测量[父蓝图和子蓝图](Tools/Benchmarks/ActorBenchmark.cs)，恢复属性再切回 V1。更新本节涉及的原生插件和绑定库时，先关闭对应工程的编辑器，执行 `prepare`，发布包需重新构建。

- 属性测试覆盖整数读写、自增、连续读四个不同字段、`FVector` 和字符串读写。打包后，生成的父蓝图按槽位复用字段，每次访问仍检查世界、Actor 和组件。编辑器保留重编后失效的字段缓存。
- 函数测试从 C# 调用生成的事件方法，经 UE 的 `ProcessEvent` 执行。子蓝图覆写 `AdjustReward` 和 `ScaleScore` 并调用父实现，还把 `OnReward` 转发给 `RecordReward`。父蓝图的 `OnReward` 为空。直接在 C# 中调用普通方法不会经过这些蓝图节点。
- `GetOffset` 测向量返回，`Exchange` 测字符串、多个参数和 `ref/out`。蓝图输出只保存返回值和需要写回的参数。同一个脚本同步重入时复用当前调度和生命周期上下文，跨脚本或热更换代时仍切换上下文。
- 预热一轮后轮换顺序测九轮。每轮每项属性测 4,096 次，函数测 512 次。`out/Editor-*/Actors.csv` 保存每轮均值，`Actors.json` 汇总中位数。单位为纳秒和调用线程托管字节。`IntIncrement` 一次包含一读一写，`FourReads` 一次包含四次读取。计时包括循环和委托开销，`Exchange` 组还逐次校验返回值与所有写回参数。报告写入和 UE 原生分配量不计入结果。

#### 复杂事件的托管分配

新版生成器为需要传递多个参数、向量、字符串或 `ref/out` 的调用生成同步 `ScriptCall`。每个脚本实例独立复用托管调用帧。通常两个帧就能完成 C# → 蓝图 → C# 的往返。更深的重入首次发生时会扩容，之后按实际达到的深度复用。调用返回或抛出异常时归还帧，旧的参数视图随之失效。

- 用同版宿主、绑定库和生成器重新构建业务 DLL。业务方法签名及 UE 反射布局不变。新版宿主可以接收旧生成器的回调，旧代码继续按调用创建独立的 `ScriptFrame`。只有替换业务补丁无法升级旧宿主。
- `./Test-Editor.ps1 -MeasureActors` 校验父子蓝图的 `ScaleScore`、`GetOffset` 在预热后的托管分配中位数均为 0 B。数组和其他返回数据仍可能分配内存，UE 原生帧也有单独的生命周期。

#### 字符串往返

同一个脚本同步调用蓝图时，绑定层按参数位置暂存已经写给 UE 的 C# 字符串。回调读取输入或调用方读回 `ref/out` 和返回值时，仍从 UE 读取文本。只有 UTF-16 内容完全一致才复用已有字符串。蓝图改写了内容或没有候选字符串时，按实际内容构造结果。嵌套调用使用各自的槽位，调用结束后清空引用。首次使用会建立槽位，超过 128 个 UTF-16 码元且长度匹配时会租用字符缓冲区。

实测时可对照以下几项，区分字符串传递与创建新文本的成本。

| 用例 | 业务行为 | 预热后检查 |
|---|---|---|
| `ExchangeDirect` | 直接调用 C# 实现，拼接 `label`、分隔符和 `count` | 测量创建结果字符串的成本 |
| `Exchange`、`ExchangeChanging` | 经蓝图往返，分别使用固定标签和每轮 512 个不同的等长标签 | 分配量与直接调用相同 |
| `ExchangeCached` | 示例业务按标签和数量复用上次拼接的结果 | 命中时为 0 B |
| `ExchangeCachedChanging` | 同一业务缓存，每次更换标签 | 未命中时与直接拼接相同 |

最后两项只在[测试业务代码](Tools/Benchmarks/ActorBenchmark.cs)中启用单条缓存。绑定层没有跨调用保留文本。每次生成全新的 `string` 仍需为结果分配内存。

#### 传递多个参数和写回变量

在 `AMyPickup` 中加入这个方法。模板已经导入 `Orbit.Bindings`，其中定义了双精度的 `FVector`。

```csharp
[UFunction]
public string Collect(string label, float scale, bool enabled, FVector origin, ref int count, out FVector target)
{
    if (enabled)
    {
        count += GameEntry.Revision;
    }
    target = new FVector(origin.X + scale, origin.Y, origin.Z);
    return label + "#" + count;
}
```

停止 PIE 并点「编译 C#」。在子蓝图里添加 `Collect` 节点，把一个整数变量接到菱形的 `Count` 引脚，再把 `Return Value` 接到 `Print String`。令 `Label` 为「宝箱」、`Scale` 为 1.5、`Enabled` 为真、`Origin` 为零向量、初始计数为 2。原版第一次执行会把变量改成 3，输出 `宝箱#3` 和 `(1.5, 0, 0)`。

| C# 声明 | 蓝图用法 |
|---|---|
| 普通参数 | 按类型生成输入引脚。`string` 对应 UE 的 String，`float` 对应单精度，`FVector` 对应 Vector |
| `ref T` | 引用输入，需要连接可写变量。调用结束后直接读这个变量 |
| `out T` | 独立输出，可以与输入、引用参数交错声明 |
| 返回值 | 可以返回任一受支持的参数类型，`void` 没有返回引脚。返回值不占用 16 个参数的名额 |

两种蓝图事件使用同样的签名。带 `ref`、`out` 或返回值时，在子蓝图的「重写」列表中实现函数。纯输入且无返回值时也可以添加事件节点。C# 调用 `BlueprintNativeEvent` 时会先进入子蓝图，子蓝图可以用「调用父函数」执行 C# 的 `_Implementation`。显式 `in` 修饰符和同名重载不受支持。

[多参数函数图](Tools/Editor/UnrealNetEditor/Private/UnrealNetFrameGraphs.cpp) 会自动打包输入并读取结果。[运行时](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBlueprintCalls.cpp) 通过名字匹配 K2 属性，再按 C# 声明的原始位置传参。这样即使 UE 将输出引脚排到最后，也能正确写回。已有简单整数函数沿用旧图和描述格式。

#### 对象、枚举、数组和动态多播委托

蓝图的事件分发器可以接收 C# 广播。下面的写法可以加在前面的拾取示例中。先在类外声明枚举，给每个成员唯一的 `byte` 值，包含 0，保留 255。

```csharp
[UEnum]
public enum ELootTier : byte
{
    Common = 0,
    Rare = 7,
    Epic = 42
}
```

动态蓝图中需要更高等级时，可在上表末尾追加 `Mythic = 231`，停止 PIE 后点击 **编译 C#**。插件按数值从小到大排列成员，所以新值必须大于旧表的最大值。允许跳号，最多 254 个动态成员，最大值为 254。原来的名称、数值和 UE 索引保持不变。删除、改名、改值或向中间插入会被拒绝。

在 Actor 里声明分发器和一个可以由蓝图触发的函数。

```csharp
[UDelegate]
public partial void LootSignal(AActor? source, UObject? asset, ELootTier tier, int[] items);

[UFunction]
public void AnnounceLoot()
{
    LootSignal(this, GetLevel(), ELootTier.Epic, [GameEntry.Revision, 7, 42]);
}
```

1. 停止 PIE，点「编译 C#」。在子蓝图的 `Event BeginPlay` 后添加 `Bind Event to Loot Signal`，从红色事件引脚创建自定义事件。
2. 绑定成功后调用 `Announce Loot`。自定义事件能拿到当前 Actor、关卡对象、`Epic` 和整数数组。使用 `Switch on UE_ELootTier` 处理品质。C# 组件的 `BeginPlay` 先于蓝图事件，若要从 C# 启动时主动广播，可等待 `World.NextFrameAsync()`。热更时保留现有绑定。
3. 保存子蓝图和地图。把 `Content/UnrealNet/Generated/Enums/UE_ELootTier.uasset` 与父蓝图、JSON 一起纳入版本管理。

| C# 类型 | 蓝图引脚和约束 |
|---|---|
| `AActor?` | Actor 引用，可传空。同世界有效 Actor 首次传入时自动借用句柄，数组元素采用相同规则 |
| `AWeaponBase?` 等自定义 Actor | 蓝图引脚保留声明的类。C# 接收当前版本的脚本实例，可以传入派生类 |
| `UChargeCell?`、`UScannerMount?` 等自定义组件 | 蓝图引脚保留组件类型。C# 可以直接访问同一世界中其他 Actor 的组件 |
| `UObject?` | Object 引用，可传空。沿用 UE 弱引用和世界校验，已知类型保留具体代理，其他对象可使用 `GetName()`、`IsValid()`。跨帧使用前检查有效性 |
| `UFriendState?` 等自定义 UObject | 蓝图显示具体的对象类型。参数、返回值、`ref/out` 和委托都保留这个类型，传空值时使用 `null` |
| `[UEnum]` 字节枚举 | [编辑器](Tools/Editor/UnrealNetEditor/Private/UnrealNetEnums.cpp) 生成独立的蓝图枚举。UE 重载时使用连续序号，绑定把蓝图的 0、1、2 映射回 C# 的 0、7、42。蓝图应按枚举成员分支，避免直接把序号当成业务数值 |
| `int[]` | UE 的 `TArray<int32>`，允许空数组，最多 65,536 项，不能传 null。普通参数按值复制，`ref/out` 显式写回 |
| `FItemStack`、`FItemStack[]` | 蓝图结构体引脚及对应的数组引脚。使用[生成的结构体类型](#在编辑器里新增自定义-ustruct-属性)校验各个参数和返回值，结构体数组以整组为单位写回 |
| `Dictionary<int, int>`、`HashSet<int>` | 蓝图原生 Map、Set 引脚，支持负数键。调用时按键升序编码，读取时拒绝重复键或次序错误的数据 |
| [其他字典、集合和对象数组](#按-id名称或品质查道具) | 蓝图引脚保留键类型、值类型和对象类型。支持空容器，输入和输出分别校验 |

普通函数、原生事件和蓝图实现事件都能使用这些类型。动态多播委托用 `public partial void`，不支持 `ref/out`。已发布的委托签名受保护，需要调整时请新增类型或入口并迁移连线。

#### 自动验证

运行 [Test-Editor.ps1](Test-Editor.ps1) 会创建隔离工程并检查原生 DLL 和反射头哈希。测试在子蓝图重写后再插入 `Acknowledge`，验证函数顺序变化。查看 `out/Editor-*/SaveMap/index.json` 和 `ReopenMap/index.json` 可核对保存地图和重开后的调用。运行 `./Test-Editor.ps1 -VerifyShipping` 还会打包该地图，将同进程 V1 → V2 → V1 的结果写入 `Shipping.json`。

| [拾取示例](Tools/Editor/UnrealNetEditor/Private/UnrealNetPersistenceTest.cpp) | 验证内容 |
|---|---|
| `Mix` | PIE 中通过 UE 反射调用十参数 C# 方法，检查中英文和表情、双精度坐标、字符串返回、两个 `ref` 和三个 `out` |
| `ScaleScore` 和 `OnLabel` | 子蓝图把父函数的结果加 0.5，并把字符串、向量和布尔值传回 C#。子类 `ScoreTimesTwo` 应为 11 → 21 → 11 |
| `GetOffset`、`Exchange` 和 `Decorate` | C# 调蓝图，校验无参向量返回、交错的引用和输出、仅有引用参数的子蓝图父调用。全部值正确时记录 7 → 14 → 7 |
| `EchoObject`、`ExchangeLoot` 和 `GetItems` | PIE 里额外检查通用对象代理和空引用。在 PIE 与 Shipping 核对关卡和 Actor 引用、稀疏枚举、空数组、整数边界和引用参数。父子 `ShelfResult` 都应为 43 → 44 → 43 |
| `LootSignal` → `CaptureSignal` | [子蓝图](Tools/Editor/UnrealNetEditor/Private/UnrealNetSignalTest.cpp) 在 BeginPlay 绑定一次，累计收到 1 → 2 → 3 次回调，`SignalValue` 为 1042 → 2042 → 1042，未绑定的父实例始终为 0 |
| [`FItemStack` 和 `Reward`](Tools/Editor/UnrealNetEditor/Private/UnrealNetPropertyTest.cpp) | 父子默认值 0 和 5，地图覆盖值 11 和 37。重开地图后在 PIE 和 Shipping 依次读取 `Reward.Count`，父实例为 12 → 14 → 15，子实例为 38 → 40 → 41 |
| `PickupSource`、`PickupAsset` 和 `PickupTier` | 两个对象属性从自身和关卡切换为空引用，再恢复。枚举原始值依次为 7 → 42 → 7。同步校验中文字符串、向量和整数数组 |
| `InspectStack`、`ExchangeStack`、`ExchangeStacks` | 由 UE 反射调用 C# 方法，再由 C# 调蓝图原生事件。检查结构体和数组的输入、返回和 `ref/out` 写回，包含清空数组。父子实例的 `Backpack` 长度均为 3 → 2 → 3 |
| `OnStacks` → `CaptureStacks` | 子蓝图把两种引脚的数据转交给 C#。接收端核对每个成员后记录 138 → 240 → 141，父实例始终为 0 |
| [`ExchangeState`、`ExchangeCounts` 和 `ExchangeFlags`](Tools/Editor/UnrealNetEditor/Private/UnrealNetInventoryTest.h) | 分别验证嵌套结构、字典和集合的输入、输出、引用写回与返回值。父实例 `StoredInventory.Current.Count` 为 112 → 114 → 115，子实例为 138 → 140 → 141 |
| `OnInventory` → `CaptureInventory` | 子蓝图转交嵌套结构与两种集合，C# 检查对象引用、枚举和全部成员后记录 1138 → 2140 → 1141 |

### 在 C# 中复制属性并发送 RPC

编辑器可以给符合动态注册条件的 C# Actor 新增 `Replicated`、`ReplicatedUsing` 和 RPC。退出 PIE 后点「编译 C#」，生成的蓝图和派生蓝图也能参与网络复制。触发原生回退时按编译诊断关闭编辑器并运行 `prepare`。Shipping 在 `build` 时生成原生类型。多人联机需要客户端和服务器使用相同的反射协议，不能靠单端替换 DLL 改协议。

下面的控制器把准备状态交给服务器维护。客户端在获得控制器后调用 `SetReady(true)`，服务器校验请求后写入复制字段，拥有这个控制器的客户端在 `OnRep_Ready` 中更新界面。

```csharp
[UClass(DefaultPlayerController = true)]
public sealed partial class ALobbyController : APlayerController
{
    [UProperty(0, BlueprintReadWrite = true, Replicated = true)]
    public partial int Round { get; set; }

    [UProperty(ReplicatedUsing = nameof(OnRep_Ready))]
    public partial bool Ready { get; set; }

    [UFunction(Server = true, Reliable = true)]
    public partial void SetReady(bool ready);

    private void SetReady_Implementation(bool ready)
    {
        if (!HasAuthority() || Round != 0) return;
        Ready = ready;
    }

    [UFunction]
    public void OnRep_Ready() { /* 用 Ready 的当前值刷新本地 UI */ }
}
```

在项目中使用 `/Script/OrbitBridge.OrbitPlayerGameMode` 或配置能创建此控制器的游戏模式。自定义网络 Actor 应由服务器生成，并正确设置所有权与网络相关性。控制器通常只对所属玩家可见，需要全员共享的状态应放在对所有目标玩家都相关的复制 Actor 上。

- `Replicated` 与 `ReplicatedUsing` 二选一。通知为同类中返回 `void` 的普通 `[UFunction]`，可无参，也可以接收一个与属性同型的旧值。初始复制早于绑定时，同一通知合并，保留首个旧值，绑定完成后可读取最新属性。`Condition = LifetimeCondition.OwnerOnly` 等条件由 UE 的生命周期复制机制执行。
- `Server`、`Client`、`NetMulticast` 三选一，默认不可靠。RPC 声明为 `public partial void`，接收逻辑写在对应的 `_Implementation` 方法中。客户端通过自己拥有的 Actor 向服务器请求，服务器可以回复所属客户端或向相关客户端多播。服务端应校验传入的对象、范围、权限和频率。
- Actor、ActorComponent 和 SceneComponent 可以声明复制字段与 RPC。网络值支持 `int`、`float`、`bool`、`string`、`FVector`、字节枚举、Actor 引用和 `int[]`。RPC 不接受 `ref/out`、默认参数或返回值。不支持自定义结构体及 Map、Set 的网络编码。不要依赖一次 RPC 与一次属性更新之间的先后顺序。
- 条件复制、带旧值的通知、组件网络声明和复制子对象需要先 `prepare`。由权威 Actor 调用 `CreateReplicatedSubobject<UWallet>()`，把结果写入同型的复制属性。自定义 UObject 子对象至少要有一个复制字段，支持通知，不提供子对象 RPC 或嵌套子对象。停止更新时调用 `RemoveReplicatedSubobject(wallet)` 并清空复制引用。Actor 通过注册列表和强引用保留子对象，退出时释放。

运行 [Test-Network.ps1](Tools/Tests/Test-Network.ps1) 可在本机回环地址启动独立的服务器与客户端，检查首次通知、二次更新、三个方向的 RPC 及客户端确认。

### Win64 独立服务器

UE 5.9 默认的 Shipping 客户端会忽略命令行中指定的启动地图或服务器地址。在本地玩家控制器已经就绪后，可以直接从 C# 连接。例如，在玩家点击加入时执行以下代码。

```csharp
var endpoint = new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 7777);
World.GetPlayerController()?.ConnectToServer(endpoint);
```

`ConnectToServer` 调用 UE 的 `ClientTravel`，使用绝对地址。它只接受 IP 和非零端口，不接受地图路径、URL 参数或带作用域的 IPv6 地址。仅限单机或客户端世界中的本地玩家调用。返回时 UE 已接收切换请求，成功入服还需等待新世界中的玩家就绪及服务端确认。升级到含此接口的 SDK 后需重新构建原生插件和托管程序集。

用 `./unreal-net.ps1 server <游戏目录> -Engine <UE_5.9>` 构建 Shipping 专服。使用包含 Win64 Shipping Server 目标的源码版或自建 Installed Build。命令检查安装能力，首次创建 `Source/<项目名>Server.Target.cs`，已有目标会保留。输出在 `out/Package/WindowsServer`，与 Windows 客户端分开。服务器自带完整玩法文件，无需客户端下载目录。部署时客户端和服务器需要使用兼容的网络声明与地图。

缺少预编译 Server 目标时，命令会说明原因。可先使用 UE 编辑器的 `-server` 和独立客户端进程检查网络行为。该方式无法验证 Shipping 专服目标的编译、烹饪和部署。

### 单独验证 Win64 Shipping

**UE 编辑器打包**　常规单入口项目执行过 `prepare` 后，可以使用编辑器的 Windows 打包命令。保留原生构建步骤，让 [预构建脚本](Tools/CLI/Stage.ps1) 用 .NET 11 重新编译业务 DLL、检查原生声明，并生成独立的游戏宿主。UBT 将运行时与托管程序集作为松散文件部署到可执行文件旁的 `DotNet` 和 `Managed` 目录。反射声明变更时先关闭编辑器并重新 `prepare`。使用玩法分块、已保存的 `CS_*` 生成蓝图或需要下面的 `verify`、`hotfix` 时，用 SDK 的 `build` 完成烘焙和归档。

在未改动的模板上执行以下命令。先关闭项目编辑器，再构建原生模块。

```powershell
./unreal-net.ps1 build  D:\Games\MyGame
./unreal-net.ps1 verify D:\Games\MyGame
```

**成功时看 `MyGame/out/Verify.json`。** 入口在 UE 自带的空地图中创建一个没有可见网格的 Beacon。验证脚本启动游戏，运行中编译并替换业务 DLL，再恢复包内版本。每次移动都等待下一帧，读回原生 Actor 的位置和属性。

| 阶段 | C# 回调 | X 坐标 | 原生属性 DistanceMoved |
|---|---|---|---|
| 启动 V1 | BeginPlay | 100 → 110 | 10 |
| 热更 V2 | OnReload | 110 → 135 | 35 |
| 回退 V1 | OnReload | 135 → 145 | 45 |

脚本还检查进程号、原生类路径、Actor 标识、包内 CoreCLR 路径、原始文件哈希和两次旧程序集回收。`verify` 的预期值专用于未修改的模板。要亲手改一次步长，见 [FirstGame 操作说明](Samples/FirstGame/README.md)。

### 业务代码写在哪里

| 想做什么 | 打开哪个文件 |
|---|---|
| 进入世界、生成第一个 Actor | [Managed/GameEntry.cs](Samples/FirstGame/Managed/GameEntry.cs) |
| 修改行为、声明 UE 可见属性、处理重载 | [Managed/AFirstGameBeacon.cs](Samples/FirstGame/Managed/AFirstGameBeacon.cs) |
| 在 IDE 里写游戏代码 | 先执行 `./unreal-net.ps1 generate D:\Games\MyGame`，再打开 `MyGame/Managed/MyGame.csproj` |
| 修改 UE 模块、地图和资源 | 新游戏自己的 `Source/`、`Config/`、`Content/` |
| 修改框架实现 | SDK 的 [原生插件](Plugins/OrbitBridge/Source/OrbitBridge)、[运行时](Managed/Host)、[绑定](Managed/Bindings)、[共享契约](Managed/Contracts)、[工具](Tools) |

项目里的 `Plugins/OrbitBridge` 是工具生成的运行时插件副本。`Intermediate/Bindings` 存放本项目的 UHT 数据和生成的 C# 代理，`Intermediate/UnrealNet` 存放编译引用与导出工具。业务代码无需修改这些文件。根目录的 `Orbit.uproject`、`Source`、`Content`、`Managed/Game` 和 `Managed/Versions` 属于下方的完整示例。

### 在 Shipping 包中手动换版

```powershell
$game = 'D:\Games\MyGame'
./unreal-net.ps1 run $game
# 修改 Managed/AMyGameBeacon.cs 的移动步长，保存后执行
./unreal-net.ps1 hotfix $game
./unreal-net.ps1 hotfix $game -Restore
./unreal-net.ps1 stop $game
```

`hotfix` 只编译业务 DLL，先在隔离目录重新导出 UE 反射声明，再请求当前进程加载。可多次替换 V2。原生属性跟随 UE 对象保留，普通 C# 字段需要显式迁移。`-Restore` 切回包内 V1，已发生的场景变更继续保留。

完整 DLL 替换分两个阶段。

1. **验证。** 候选实例先运行 `OnReload`，随后入口运行 `OnWorldReload`。可以读取已恢复的属性、检查组件和世界时间、登记 `NextFrameAsync` 等待。宿主拒绝通过世界函数表修改 UE 对象或调用任意蓝图函数。验证抛出异常时，宿主取消候选脚本的令牌和等待，保留原实例、原订阅和原调度。文件、网络、共享静态字段和自行启动的后台工作无法由宿主撤销，请延后执行。
2. **激活。** 验证成功后，宿主退役旧实例，切换调度，启动新子系统，依次调用已恢复脚本的 `OnReloadCommitted` 和入口的 `OnWorldReloadCommitted`。可在此时写属性、生成 Actor 和绑定输入。激活发生异常时记录错误并保留已切换的版本。不要依赖旧版本的退役回调修改世界。

改动 UE 反射声明、原生代码、绑定范围或蓝图代理的类路径、成员名、属性读写权限、函数引脚与值类型布局时，需要停止并重新 `build`，编辑器项目重新 `prepare`。原包缺少蓝图兼容性信息时也需要重建。兼容性检查依据程序集中的声明，无法验证未重新扫描的资源或业务语义。

### 已有 UE 项目如何接入

1. 保留自己的 C++ 主模块、地图和资源。在 `.uproject` 的 `Plugins` 数组启用 `{ "Name": "OrbitBridge", "Enabled": true }`。工具会拒绝覆盖没有 `.unreal-net` 标记的同名插件。不要对已有工程执行 `init`。
2. 参照 [FirstGame.csproj](Samples/FirstGame/Managed/FirstGame.csproj) 创建 `Managed/<项目名>.csproj`，保留程序集名 `Orbit.Game`、绑定引用和版本约定。用自己的命名空间实现一个公开、可实例化、有公开无参构造函数的 [IGameEntry](Managed/Contracts/IGameEntry.cs)。`StartWorld` 处理新世界，`OnWorldReload` 可选。
3. 用 `generate` 传入目标 `.uproject` 路径。工具先从这个游戏的头文件生成世界 API，再从游戏 DLL 导出 C# 类型，声明发生变化时再运行一次 UHT。默认自动发现可用的运行时组件，已有项目清单仍按原范围生成。
4. 运行 `prepare -Open` 进入编辑器，或运行 `build`，再用 `run` 和 `hotfix` 测试自己的业务流程。UE [世界子系统](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBridge.cpp) 启动 CoreCLR，通过 [Entry](Managed/Host/Entry.cs) 和 [WorldSession](Managed/Host/WorldSession.cs) 调用游戏入口。

**适用范围**　独立接入覆盖 Win64 单世界 PIE、同进程监听服加客户端 PIE 和 Shipping 的世界与 Actor 路径。新工程的 UMG 自动生成和 iOS 打包尚未纳入该流程。编辑器在游戏线程调用原生重载入口，使用独立的 `Binaries/UnrealNet/Win64` 目录。Shipping 的文件热更通道仅供可写目录中的本地开发，`run` 和 `verify` 只给子进程设置 `UNREALNET_HOTFIX=1`。直接启动游戏默认关闭通道。只加载可信 DLL。

同进程的每个游戏世界各自持有 C# 游戏程序集、对象句柄、输入映射、面板和异步任务。跨世界传递句柄会失败。没有世界归属的原生资产仍由 UE 共享。多个世界同时运行时，重载必须明确指定目标世界，暂停方法增量更新和进程级截图。

角色可站立的程序化地面需要能在客户端定位。若两端都在同一 Actor 下构建同一原生组件，可用 `AddComponent<UInstancedStaticMeshComponent>("Floor_A")`。名称在该 Actor 下必须唯一，限 1 到 128 个英文字母、数字和下划线。这个重载只提供稳定网络名称，组件内容仍由两端分别构建。

## Orbit 示例

**Orbit** 是这个仓库里的 UE 5.9 示例工程。[OrbitBridge](Plugins/OrbitBridge) 在 UE 游戏进程内启动 .NET 11 CoreCLR。UE 负责世界、蓝图、UMG 和渲染，C# 通过强类型绑定调用 UE 原生函数，也能用 `await` 等待 UE 加载资源。游戏运行时可以替换整个 `Orbit.Game.dll`，保留场景中的 Actor、组件和显式保存的业务状态。

在 Win64 Shipping 包里，先把扫描进度打到 **24%**，再加载 V2。进度仍是 **24%**，下一次点击从加 12 改为加 25，读数变成 **49%**。雷达中心的青色网格球换成紫色斜纹立方体，同一个 `SignalMesh` 组件继续使用。另一个示例在关闭 UI 后给怪物换伤害算法，血量和对象身份继续保留。

[快速开始](#快速开始) · [制作补丁](#制作补丁) · [热更边界](#热更边界) · [绑定覆盖范围](#查看哪些引擎方法可以直接调用) · [构建和复验](#构建和复验) · [iOS 进度](iOS/README.md)

| 想做什么 | 从哪里看起 |
|---|---|
| 给按钮绑定回调、更新进度条 | [ScanScreen.cs](Managed/Game/ScanScreen.cs) 里的 `Open`、`Scan` 和 `Refresh` |
| 用 C# 定义蓝图父类、属性和事件 | [AMonster.cs](Managed/Game/AMonster.cs) · [蓝图与 C# 共用属性](#让蓝图和-c-共用属性覆盖事件) |
| 给现有蓝图挂载 C# 行为 | [ScanTargetScript.cs](Managed/Game/ScanTargetScript.cs) · [编辑器操作](#在蓝图里挂载-c-脚本) |
| 从 C# 创建、挂接、销毁组件 | [运行时组件](#在运行时创建和销毁组件) · [实际脚本](Managed/Game/ScanTargetScript.cs) |
| 按类型或标签查找组件 | [泛型查询示例](#按类型或标签查找组件) · [实包检查](Managed/Host/ComponentQueryProbe.cs) |
| 加载模型、设置贴图和材质 | [动态材质示例](#从-c-读写网格材质) · [实包检查](Managed/Host/TypedBindingProbe.cs) |
| 等待下一帧、按游戏时间延时、从工作线程回来 | [游戏线程与异步等待](#游戏线程与异步等待) · [时序实测](Managed/Host/WorldTimeProbe.cs) |
| 异步加载资源、处理取消 | [用 await 加载资源](#用-await-加载资源) · [换版与取消实测](Managed/Host/AsyncAssetProbe.cs) |
| 跟踪 DLL 加载、状态恢复和卸载 | [GameModule.cs](Managed/Host/GameModule.cs) · [WorldSession.cs](Managed/Host/WorldSession.cs) |

**平台进度**　独立项目已在 UE 5.9 Win64 Shipping 包中验证。iOS 模拟器使用 UIKit 验证同一份业务 DLL 的换版。UE iOS 原生部分已做 ARM64 独立编译和部分链接，尚未完成 UE iOS 整包运行或 iPhone 真机验证。

## 快速开始

### 在 Windows 上构建并运行

准备 **PowerShell 7.2+**、**UE 5.9**、适配 UE 的 MSVC C++ 工具链和 Windows SDK，以及 **.NET 11 x64 SDK**。构建脚本从本机复制稳定版 `11.0.x` 运行时和 `hostfxr`。仓库已包含示例蓝图、地图和生成代码，首次使用无需重建资产。

在包含 [Orbit.uproject](Orbit.uproject) 的仓库根目录执行下面的命令。引擎安装在其他位置时，只改第一行，路径指向包含 `Engine` 子目录的安装根目录。

```powershell
$ue = & ./Tools/CLI/DefaultEngine.ps1
./Build.ps1 -Engine $ue
& .\out\Package\Windows\Orbit.exe
```

[Build.ps1](Build.ps1) 生成绑定、构建并烘焙 Win64 Shipping 包，然后在独立副本中自动验证扫描面板和怪物场景。看到 `Ready` 后即可手动体验。想先试玩可加 `-SkipTest`，脚本仍会编译并放好 V2 补丁。

构建产物在本地 `out/` 目录。要复制游戏，请保留整个 `out/Package/Windows/` 目录，包括 `Engine` 和 `Orbit` 两个子目录。只想浏览或编译 C# 时，打开 [UnrealBindings.slnx](UnrealBindings.slnx) 或运行 `dotnet build UnrealBindings.slnx -c Release`。

### 在同一进程里切换版本

| 操作 | 应看到的结果 |
|---|---|
| V1 点击两次 **Scan** | 信号 24%，次数 02，雷达中心出现青色网格球 |
| **Load V2 patch** | 标题变为 Pulsar sweep，模型换成紫色斜纹立方体，信号和次数不变 |
| 再点一次 **Scan** | 信号 49%，次数 03 |
| **Restore V1** 后再点 **Scan** | 信号 61%，次数 04 |
| 再次载入 V2，点 **Reset** 再点 **Scan** | 状态栏显示 `BP_ScanRelay`，缩放 1.5 倍，高度 163.75 cm |
| **Restore V1** | 同一组件换回网格球，恢复到 1 倍和 123.75 cm，蓝图仍为 `BP_ScanRelay` |

**换版**保留当前实例，**Reset** 才会按当前版本创建新目标。扫描达到 100% 后按钮禁用，重置后恢复。重新启动游戏从 V1 开始。

### 查看实测记录

完成默认构建后，用下面的命令打开本地报告。扫描报告包含 30 个步骤、6 次换版的材质读数和旧引用失效检查。雷达中心是 UE 对实际组件的场景捕获，报告中的材质色块根据 UE 读回的参数绘制。怪物报告可对照面板关闭前后的血量、脚本事件和蓝图调用。

```powershell
Invoke-Item (Join-Path (Get-Content ./out/LastRun.path -Raw).Trim() 'report.html')
Invoke-Item (Join-Path (Get-Content ./out/MonsterRun.path -Raw).Trim() 'report.html')
Invoke-Item ./out/Bindings/index.html
```

使用 `-SkipTest` 时只会生成第三份报告。Orbit 示例从 9 个 UE 类的 447 个候选方法中生成 378 个，报告可以按类、C# 签名和跳过原因检索。这里统计的是生成并完成编译链接的方法数量，实包对其中的代表性方法做了运行验证。

## 制作补丁

先读 [ScanScreen.cs](Managed/Game/ScanScreen.cs)。`Open` 绑定按钮事件，`Refresh` 把业务状态写入 UMG，`Dispose` 解除订阅。按钮和进度条的强类型代理由生成器提供。

```csharp
view.Scan.OnClicked += Scan;
view.Signal.SetPercent(percent / 100f);
view.PercentLabel.SetText($"{percent}%");
view.Scan.SetIsEnabled(!complete);
```

[Orbit.Game.csproj](Managed/Game/Orbit.Game.csproj) 默认编入 [ScanRules.cs](Managed/Game/ScanRules.cs)，传入 `PatchVersion=2` 时改用 [V2.cs](Managed/Versions/V2.cs)。两个版本都生成 `Orbit.Game.dll`，其余业务文件共用。

试一次真正的运行中编译。保持游戏运行在 V1，把 `V2.cs` 中的 `Gain` 从 `25` 改为 `30`，保留 `Version = 2`，在仓库根目录执行下面的命令。

```powershell
./Build-Patch.ps1
```

[Build-Patch.ps1](Build-Patch.ps1) 只替换 `Managed/Patch/Orbit.Game.dll`。从 24% 点击 **Load V2 patch**，下一次 **Scan** 应得到 **54%**。如果当前已经在 V2，先点 **Restore V1**，再加载新补丁。要更新其他游戏副本，可传入 `-Destination 'D:\Demo\Orbit\Binaries\Win64\Managed'`。

自动测试按原始的标题、增量和进度断言。体验结束后将 `Gain` 改回 `25` 并重新执行 `./Build-Patch.ps1`，或随业务变更同步调整测试。

## 热更边界

下表适用于已打包的 Orbit 游戏。用 SDK 开发时，停止 PIE 后可以在编辑器内[新增简单 Actor 和修改反射属性](#不重启编辑器试一次属性变更)。发布时仍需把新结构编译进游戏包。

| 要修改的内容 | 如何让它生效 |
|---|---|
| 按钮回调、技能数值、伤害逻辑、已有蓝图事件的 C# 实现 | 保持接口兼容，运行 `./Build-Patch.ps1` 并在游戏内加载 V2 |
| 换用包内已有的模型、贴图、材质或蓝图 | 修改 C# 资产路径并更新业务 DLL。`MeshPath` 和材质在换版时生效，`TargetClass` 在下一次 **Reset** 时使用 |
| 新增反射类型、改导出签名、枚举值、属性布局或 UE 函数表 | 关闭编辑器后重新生成并构建原生包，可直接运行 `./Build.ps1` |
| 更改常驻宿主、共享契约或原生 UMG 布局 | 重新构建相应模块并重启游戏 |
| 新蓝图、网格、贴图或材质资源 | 将资产纳入烘焙并重新分发。示例尚未实现运行时挂载资源包 |

[GameModule](Managed/Host/GameModule.cs) 从 DLL 字节流加载程序集，为每个版本创建可回收的 `AssemblyLoadContext`，并校验程序集名、版本和绑定指纹。两个版本共享 [Bindings](Managed/Bindings) 和 [Contracts](Managed/Contracts)。[WorldSession](Managed/Host/WorldSession.cs) 复制扫描状态、恢复活动脚本并重新绑定面板，成功后才释放旧回调并请求卸载旧版本。面板关闭时仍可在游戏线程用 `FOrbitBridge::ReloadWorld` 换版。

切换时保留 UE 实例、[ScanState](Managed/Contracts/IScanScreen.cs) 中显式复制的字段和脚本的 `State`。普通业务对象的字段会重新初始化。示例面板在 `Prepare` 中加载并检查资源，切换成功后才在 `Open` 中修改场景和界面。

当前每个进程支持一个活动游戏世界和至多一个面板，UE 对象只能在游戏线程访问。暂未支持自定义 Widget 父类、任意虚函数覆盖和运行中新增 UE 反射成员。示例将 FText 转为普通字符串，未保留本地化键。当前没有通用批量提交、方法级差分或性能基准。

仅加载可信本地 DLL。接口指纹用于兼容性检查，无法验证发布者。

## 用 C# 创建有原生属性的 UObject

好友资料、背包状态等数据可以单独存在 UE 对象里。同一世界内换 DLL 时，UE 保留对象和它的反射属性，新 DLL 用自己的 C# 类型重新绑定。

### 不重启编辑器添加 UObject

升级 SDK 后先关闭项目编辑器并运行一次 `prepare -Open`。在 `Managed/UFriendState.cs` 中写入下面的类，命名空间换成自己的项目名。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public sealed partial class UFriendState : UObject
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int Reputation { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial string Nickname { get; set; }
}
```

在一个简单的 C# Actor 里添加下面的成员。UE 用 `UObject?` 属性持有实例，C# 业务代码通过 `Friend` 获取具体类型。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial UObject? FriendObject { get; set; }

public UFriendState? Friend => FriendObject as UFriendState;

public override void BeginPlay()
{
    var state = World.NewObject<UFriendState>();
    FriendObject = state;
    state.Nickname = "小明";
    state.Reputation = 17;
}

public override void OnReload()
{
    if (Friend is { } state)
        Console.WriteLine($"{state.Nickname} {state.Reputation}");
}
```

停止 PIE，选择 **工具 → C# · Unreal .NET → 编译 C#**。进入 PIE 后可以换 DLL，再从 `Friend` 读取同一对象。新增属性、函数、蓝图事件或委托时，停止 PIE 后重新编译。重新编译会保留同名同类型属性的实例值，新属性使用声明的默认值。

要给蓝图作者一个可编辑的子类，点 **创建 C# 派生蓝图…** 并输入 `UFriendState`。在内容浏览器打开 `/Game/UnrealNet/BP_FriendState`。把子蓝图和 `Generated/CS_FriendState.uasset`、自动生成的 `Generated/CS_FriendState.json` 一起提交。`World.NewObject<UFriendState>()` 创建注册的 C# 类，只有显式选择子蓝图时才使用它的覆盖。保存蓝图会保存类和默认值，游戏中的对象实例仍由 UE 管理生命周期。

动态注册也支持 [UObject 继承链](#让多种对象共享基类) 和[强类型引用](#让蓝图直接引用具体的-uobject-类型)。可以直接修改属性分类、范围、提示、编辑条件和 `VisibleInstanceOnly`。组件选择器仍需运行 `prepare`。发布前运行 `build`。

[Test-DynamicObjects.ps1](Tools/Tests/Test-DynamicObjects.ps1) 验证两次编译、实例属性迁移、强制 GC、跨 DLL 读取、蓝图事件与委托、子蓝图保存和冷启动恢复，并核对原生 DLL 和生成头文件保持不变。

### 让蓝图直接引用具体的 UObject 类型

如果希望蓝图的属性和引脚直接显示好友类型，将下面的 Actor 与上面的 `UFriendState` 放在同一个文件中。停止 PIE，点 **编译 C#**。两个类可以同时新增，无需手写 C++ 或登记 JSON。

```csharp
[UClass]
public sealed partial class AFriendOwner : AActor
{
    [UProperty(BlueprintReadWrite = true)]
    public partial UFriendState? Friend { get; set; }

    public override void BeginPlay()
    {
        var state = World.NewObject<UFriendState>();
        Friend = state;
        state.Nickname = "小明";
        state.Reputation = 17;
    }

    public override void OnReload()
    {
        if (Friend is { } state)
            Console.WriteLine($"{state.Nickname} {state.Reputation}");
    }
}
```

在游戏线程上通过 `World.NewObject<T>()` 创建对象。构造函数执行时还没有绑定 UE，初始化属性请放在创建之后。对象以当前世界为 Outer，标记为临时对象。要让它跨过 UE 垃圾回收，需像例子中的 `Friend` 一样用存活实例的 `UPROPERTY` 持有。单独保留 C# 引用无法保活 UE 对象，也不会跨地图存档。

声明使用带 `[UClass]` 的公开、非泛型类，类名以 U 开头。可以直接继承 `UObject`，也能继承另一个 [C# 对象类](#让多种对象共享基类)。具体类提供公开无参构造。实时属性使用 `public partial` 和 `BlueprintReadWrite` 或 `VisibleInstanceOnly`，支持 `int`、`float`、`bool`、`string`、`FVector`、可空对象引用、`[UEnum]` 字节枚举、`[UStruct]` 结构体，以及[数组、字典和集合](#按-id名称或品质查道具)。数值和布尔属性要显式给出默认值。Actor 的生命周期和默认组件设置不适用于 UObject。

Actor、脚本组件和 UObject 可以通过反射属性引用自身或互相引用。用 `null` 断开引用。函数参数（包括 `ref/out`）、返回值、事件和委托会生成具体的蓝图引脚，允许传入派生类实例。传递材质等引擎资产时仍使用 `UObject?`。

- **编辑和保存**　点「创建 C# 派生蓝图…」，输入 `AFriendOwner`。插件保存 `Generated/CS_FriendOwner` 和它依赖的 `Generated/CS_FriendState`，只为选中的类创建可编辑的 `BP_FriendOwner`。提交生成的每一对 `.uasset` 和 `.json` 以及子蓝图。缺少引用目标或保存的类型不一致会阻止打包。
- **已有原生实例**　如果关卡、组件模板或仍存活的对象使用了需要切换为动态类的原生类型，先移除相应实例，或关闭编辑器运行 `prepare -Open`。已保存的动态蓝图不会自动转换成原生类。
- **发布**　执行 `build`。如果已经保存 `CS_FriendOwner`，`World.NewObject<UFriendState>()` 会创建匹配的 `CS_FriendState`，可以直接赋给 `Friend`。详见 [Shipping 如何选择创建的类型](#shipping-如何选择创建的类型)。

[Test-DynamicReferences.ps1](Tools/Tests/Test-DynamicReferences.ps1) 覆盖四类对象之间的引用、容器、事件、委托、实例迁移、PIE 换版、保存重试、冷启动和打包前检查。加 `-WithNativeTarget` 可以验证已有原生实例会阻止类型切换，移除实例后能重新编译。加 `-WithShipping` 还会在 Win64 下验证泛型创建的对象与显式加载的 `CS_`、`BP_` 实例能互相赋值、调用蓝图事件，并完成 `V1 → V2 → V1` 换版。

同一 DLL 中重复读取同一个对象会得到同一份代理。热更后普通 C# 字段会重置，旧代理的 `IsValid()` 返回 `false`，需要从新代理重新获取容器的实时视图。在 Actor 的 `OnReload` 恢复阶段可以读回对象属性。写属性、创建对象、调用蓝图事件和广播委托请等到恢复完成。

### 用好友 ID 查找对象

把下面的成员加入 `AFriendOwner`。在 `BeginPlay` 创建好友后调用 `ContactsLive.Set(42, state)`。蓝图调用 `FindContact` 时可以从返回引脚直接读取 `Nickname`，查询不到时返回空引用。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial Dictionary<int, UFriendState?> Contacts { get; set; }

[UFunction]
public UFriendState? FindContact(int id) =>
    ContactsLive.TryGetValue(id, out var contact) ? contact : null;
```

`Contacts` 读取整个字典的快照，`ContactsLive` 直接读写单个 UE 条目。也可以声明 `UFriendState?[]` 或 `HashSet<UFriendState?>`。对象元素可以为空，集合本身不能为 `null`。同一实例在集合中按对象身份去重。

### 用结构体保存好友分组

将下面的分组和好友列表放到上面 `UFriendState` 所在的命名空间。停止 PIE，点 **编译 C#**。展开分组后，蓝图的 `Members` 元素类型直接指向好友类。只要关联的类都支持动态注册，就可以同时新增结构体、持有它的类和引用目标。

```csharp
[UEnum]
public enum EFriendRank : byte { Unknown = 0, Regular = 7, Favorite = 42 }

[UStruct]
public struct FFriendGroup
{
    [UProperty] public EFriendRank Rank { get; set; }
    [UProperty] public UFriendState?[] Members { get; set; }
}

[UClass]
public sealed partial class UFriendList : UObject
{
    [UProperty(BlueprintReadWrite = true)]
    public partial FFriendGroup[] Groups { get; set; }

    [UFunction]
    public void AddToFirstGroup(UFriendState? contact)
    {
        if (contact == null) return;
        if (GroupsLive.Count == 0)
            GroupsLive.Add(new FFriendGroup { Rank = EFriendRank.Favorite, Members = [] });
        GroupsLive.At(0).Members.Add(contact);
    }
}
```

`GroupsLive.At(0).Members.Add(contact)` 只修改第一组的成员数组。读取 `Groups` 后修改快照时，需要把整个数组赋回属性才会更新 UE。换版后从新代理获取实时视图，恢复阶段只读。

- **保存**　为 `UFriendList` 创建派生蓝图，插件会一并保存 `CS_FriendState`、`CS_FriendList`、`Generated/Structs/UE_FFriendGroup` 和枚举资产。把这些文件及自动生成的类描述一起提交。Win64 Shipping 中可以直接把 `World.NewObject<UFriendState>()` 的结果加入分组。
- **引用范围**　结构体成员、数组元素、字典的值、集合元素都可以指向自定义类。嵌套结构体也会收集这些依赖。类可以通过结构体引用自身，结构体之间按值递归仍会被拒绝。
- **修改已有分组**　[增删成员](#修改已有结构体)时，类型不变的 `Members` 数组保留原有引用。若修改了原生类的声明，关闭编辑器运行 `prepare -Open`。只改方法体仍可热更。

### 让蓝图调用 C# 对象并接收通知

把这些成员加入上面的 `UFriendState`。从蓝图的 `Friend` 引脚调用 `AddReputation`，或在 C# 中直接调用它。

```csharp
[UFunction]
public int AddReputation(int delta)
{
    Reputation += AdjustGain(delta);
    ShowChange(Nickname, Reputation);
    ReputationChanged(Reputation, this);
    return Reputation;
}

[UFunction(BlueprintNativeEvent = true)]
public partial int AdjustGain(int points);

private int AdjustGain_Implementation(int points) => points;

[UFunction(BlueprintImplementableEvent = true)]
public partial void ShowChange(string label, int newValue);

[UDelegate]
public partial void ReputationChanged(int newValue, UFriendState? source);
```

`World.NewObject<UFriendState>()` 创建当前注册的 C# 类，使用 C# 提供的 `AdjustGain_Implementation`。要覆盖计算逻辑或实现 `ShowChange`，在派生蓝图中实现事件，在游戏世界中用 **Construct Object from Class** 创建该子类实例，Outer 选当前 Actor，把结果赋给可写的对象引用。其他蓝图可以在实例上绑定 `ReputationChanged`。UE 调用会派发到当前 DLL，切换版本后无需重新注册原生对象的监听器。

函数和委托沿用 [Actor 的参数规则](#用一个函数传入多个值返回数组和更新数量)。支持多参数、返回值和函数的 `ref/out`，委托最多接受 8 个按值参数。更改方法体可以热更。简单类新增函数、事件或委托后，停止 PIE，点「编译 C#」。已发布的函数要更换引脚时，先添加新函数并迁移调用方。用 [Test-ManagedObjects.ps1](Tools/Tests/Test-ManagedObjects.ps1) 验证 Shipping 换版和失败回滚，加 `-Editor` 检查 UE 反射调用、委托、强制 GC 和 PIE 重启。

### 让多种对象共享基类

例如普通好友和特别关注的好友共用一套资料，积分规则不同。把下面的代码放入游戏的 `Managed` 目录，停止 PIE 后点「编译 C#」。插件会按继承顺序生成三个 UE 类。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public abstract partial class UContact : UObject
{
    [UProperty(10, BlueprintReadWrite = true)]
    public partial int Points { get; set; }

    [UFunction]
    public abstract int Score(int bonus);

    [UFunction(BlueprintNativeEvent = true)]
    public partial int Reward(int bonus);

    protected virtual int Reward_Implementation(int bonus) => Score(bonus);
}

[UClass]
public partial class URegularContact : UContact
{
    public override int Score(int bonus) => Points + bonus;
}

[UClass]
public sealed partial class UFavoriteContact : URegularContact
{
    public override int Score(int bonus) => base.Score(bonus) * 2;

    protected override int Reward_Implementation(int bonus)
        => base.Reward_Implementation(bonus) + 5;
}
```

在一个 Actor 的 `BeginPlay` 中创建实例。通过基类变量调用 `Reward(3)`，普通好友得到 13 分，特别关注的好友得到 31 分。要长期保留实例，可以使用 `UContact?`、`UContact?[]` 或 `Dictionary<int, UContact?>` 实时属性。停止 PIE 后点「编译 C#」。

```csharp
UContact regular = World.NewObject<URegularContact>();
UContact favorite = World.NewObject<UFavoriteContact>();
Console.WriteLine($"{regular.Reward(3)}, {favorite.Reward(3)}");
```

- 继承链上每个自定义类都要声明 `[UClass]`。抽象类允许使用受保护的无参构造，可以作为属性、容器和蓝图引脚的类型。创建实例、派生蓝图时选择具体的 C# 类。`sealed` 只限制 C# 派生。
- 普通方法在基类用 `[UFunction]` 配合 `virtual` 或 `abstract`，子类只写 `override`。反射属性、事件和委托只声明一次。需要覆盖原生事件的 C# 默认逻辑时，重写 `方法名_Implementation`。调用父类实现用 `base.方法名_Implementation(...)`，避免重新进入蓝图事件。
- 父类的属性和方法排在派生类新增成员之前。修改方法体可以热更。给父类添加属性或方法后停止 PIE，点「编译 C#」。更换父类需重新运行 `prepare`，发布时重新 `build`。多个项目程序集仍遵守原有的模块依赖限制。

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

1. 关闭编辑器，在 `Managed/Game` 中写脚本。使用 A 开头的公开类，继承 `AActor`、`AActor<TState>`、`APawn`、`ACharacter`、`APlayerController` 或[自己的 Actor 基类](#让多个-actor-共用业务基类)。泛型版本的 `TState` 是共享程序集中的无托管引用值类型。构造函数执行时尚未关联 UE 实例，访问场景请从 `BeginPlay` 开始。
2. 运行 `./Generate.ps1` 并编译 `OrbitEditor Win64 Development`。生成器写出 [OrbitScriptTypes.h](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h)，UHT 注册可作为蓝图父类的原生 Actor。创建蓝图时搜索 `Monster` 或新生成的 `Guard`。C# 的 sealed 只约束托管子类，生成的原生 Actor 允许蓝图继承。
3. 在蓝图默认值中配置 `Max Health`，添加模型和碰撞体，从蓝图直接调用 `Hit`。内置 [BP_Monster](Content/Orbit/Blueprints/BP_Monster.uasset) 的父类路径为 `/Script/OrbitBridge.Monster`，默认血量从 100 调为 180。引擎内部使用默认子组件传递生命周期，无需手动挂脚本。
4. 关卡中可以直接摆放蓝图。C# 代码也可调用 `world.SpawnActor<AMonster>(position)` 创建原生实例。泛型创建返回常驻的 `AActor` 代理，热更时按同一对象句柄重建 C# 行为实例。要使用蓝图中的网格和默认值，请先[加载蓝图类](#从-c-创建-actor-蓝图并访问场景组件)再创建实例。

### 让多个 Actor 共用业务基类

例如所有武器共享威力、挂点和伤害计算入口，步枪增加枪口并调整伤害。下面三层 C# 类会生成对应的 UE 继承关系。把代码放进项目的 `Managed` 目录，运行 `prepare`。可以选择 `Weapon` 或 `Rifle` 作为蓝图父类。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public abstract partial class AWeaponBase : AActor
{
    [UProperty(10, BlueprintReadWrite = true)]
    public partial int Power { get; set; }

    [DefaultComponent]
    public USceneComponent MountPoint { get; private set; } = null!;

    [UFunction]
    public abstract int ComputeDamage(int bonus);
}

[UClass]
public class AWeapon : AWeaponBase
{
    public override int ComputeDamage(int bonus) => Power + bonus;
}

[UClass]
public sealed class ARifle : AWeapon
{
    [DefaultComponent(Parent = nameof(MountPoint))]
    public USceneComponent Muzzle { get; private set; } = null!;

    public override int ComputeDamage(int bonus) => base.ComputeDamage(bonus) * 2;
}
```

在另一个 Actor 的 `BeginPlay` 中创建步枪。绑定后，通过基类取到的脚本会调用步枪的实现，默认结果为 26。跨 DLL 更新保留 `actor` 代理，使用时重新调用 `GetScript` 获取当前版本的脚本。

```csharp
var actor = World.SpawnActor<ARifle>(new FVector(100, 0, 0));
if (actor.GetScript<AWeaponBase>() is { } weapon)
    Console.WriteLine(weapon.ComputeDamage(3));
```

- 每层都标记 `[UClass]`，使用公开、非泛型的类。抽象类可以声明受保护的无参构造，具体类需要公开无参构造。只用具体类创建实例或指定默认玩家。
- `[UFunction]` 只标在首次声明的方法上。子类使用 `override`，需要父类逻辑时调用 `base`。蓝图原生事件沿用 [UObject 的覆盖方式](#让多种对象共享基类)，重写 `方法名_Implementation`。生命周期方法同样遵循 C# 的覆盖规则。
- 父类的属性、组件、类选择器和委托直接复用。子组件可用 `Parent = nameof(父类组件)` 指定挂点。如果需要自定义 `RootName`，在直接继承 `AActor` 或 `AActor<TState>` 的类上设置。
- 在编辑器里添加武器子类、默认组件或修改挂点，停止 PIE 后点「编译 C#」。父类上的 `MountPoint` 可以直接作为子类的挂点。更换基类仍需运行 `prepare`。

### 直接引用自定义 Actor

接上面的武器示例。把装备槽声明为 `AWeaponBase?` 后，蓝图可以把 `ARifle` 实例连到 `Equip` 的武器引脚。C# 直接调用 `Equipped?.ComputeDamage(3)`，使用步枪的默认配置会得到 26。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public sealed partial class AEquipmentRack : AActor
{
    [UProperty(BlueprintReadWrite = true)]
    public partial AWeaponBase? Equipped { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial AWeaponBase?[] SpareWeapons { get; set; }

    [UFunction]
    public AWeaponBase? Equip(AWeaponBase? weapon)
    {
        var previous = Equipped;
        Equipped = weapon;
        if (previous != null) SpareWeaponsLive.Add(previous);
        WeaponChanged(previous, weapon);
        return previous;
    }

    [UFunction]
    public int DamageForNextShot() => Equipped?.ComputeDamage(3) ?? 0;

    [UDelegate]
    public partial void WeaponChanged(AWeaponBase? previous, AWeaponBase? current);
}
```

- 实例引用使用可空类型。属性、函数返回值和参数（含 `ref/out`）、蓝图事件、委托、`[UStruct]` 成员、数组、字典的值及集合元素都可以声明为业务基类或具体子类。容器本身保持非空。
- UE 属性保存 Actor 引用。每次读取 `Equipped` 都会按当前世界和 DLL 取回脚本实例。对象已销毁或脚本尚未绑定时读到 `null`。写入时只能使用当前世界中已绑定、类型匹配的脚本或 `null`。
- 热更后从属性重新读取。恢复中的 `OnReload` 可以读取候选版本的脚本，写入和触发蓝图事件要等恢复结束。若换版失败，原来的引用会再次指向旧版本的实例。
- 需要保存通用 Actor 代理、访问纯蓝图 Actor 或接收 `SpawnActor<T>()` 的返回值时，继续使用 `AActor?`。脚本绑定完成后可用 `actor?.GetScript<AWeaponBase>()` 取回业务脚本。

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

UE 调用 `public override float TakeDamage(float damage)` 时，C# 可以用 `base.TakeDamage(damage)` 进入 UE 父实现一次，原始伤害事件、控制器和来源对象由原生调用栈保留。编辑器支持动态注册这项覆盖，包括从 C# 父类继承的实现。此示例用它单独验证虚函数分发，实际扣血走 `Hit`。[其他可重写函数和编辑器动态注册范围](Docs/PowerShift/Interop.md)。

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
| `FName` | `FName` | `FName.None` 表示空名。比较时忽略 ASCII 字母大小写，可作字典键和集合元素 |
| `FText` | `FText` | `new FText("文本")` 创建固定文字。返回从 UE 读取的原值可保留可序列化的本地化信息。仅比较当前显示内容用 `HasSameDisplayString`，字符串表须已加载 |
| `FGameplayTag` | `FGameplayTag` | `FGameplayTag.Empty` 表示空标签。非空标签必须已在 UE 注册，可作字典键和集合元素 |
| `TSubclassOf<T>` | `TSubclassOf<T>` | 类选择器。支持属性和函数，`default` 表示未选择，读 `IsNull` 判断 |
| `TSoftObjectPtr<T>`、`TSoftClassPtr<T>` | 同名 UE 软引用 | 属性和函数按路径传递，支持尚未挂载的资源包。读写引用不会加载资源 |
| `TWeakObjectPtr<T>` | `TWeakObjectPtr<T>` | 弱引用属性。可作蓝图成员，函数改用普通对象参数 |
| `TScriptInterface<T>` | `TScriptInterface<T>` | 持有实现了自定义 `[UInterface]` 的 C# 脚本。需原生生成 |
| `FVector` | `FVector` | 三个有限的双精度数 |
| `FRotator` | `FRotator` | 角度顺序为 Pitch、Yaw、Roll，单位为度 |
| `FTransform` | `FTransform` | 平移、单位四元数和缩放。默认使用 `FTransform.Identity`，不能用全零四元数 |
| `FLinearColor` | `FLinearColor` | 四个有限的单精度分量，顺序为 RGBA，支持高于 1 的亮度 |
| `FRotator[]`、`FTransform[]`、`FLinearColor[]` | 对应的 `TArray` | 这些数学类型也可作结构体成员和字典值，暂不支持用作集合元素、字典键或复制字段 |
| `int[]` | `TArray<int32>` | getter 返回副本，修改后要赋回属性 |
| `AActor?` | `TObjectPtr<AActor>` | 同世界有效对象按需借用句柄，空引用或已销毁的对象读为 `null`。借用不改变所有权 |
| [自定义 Actor](#直接引用自定义-actor)，例如 `AWeaponBase?` | `TObjectPtr<AWeaponBase>` | 实时读写，接收该类和派生类的当前脚本实例 |
| [自定义组件](#直接引用自定义组件)，例如 `UScannerMount?` | `TObjectPtr<UScannerMount>` | 实时读写，支持派生组件。组件销毁后读到 `null` |
| `UObject?` | `TObjectPtr<UObject>` | 可读写通过当前世界校验的对象代理和空引用。C# 代理不持有 UE 强引用 |
| [自定义 UObject](#用-c-创建有原生属性的-uobject)，例如 `UFriendState?` | `TObjectPtr<UFriendState>` | 用于实时属性，UE 会验证写入的对象类型 |
| 标记 `[UEnum]` 的枚举 | `UENUM(BlueprintType)` | 公开、E 开头、底层为 `byte`，必须含零值，拒绝别名和 255 |
| 标记 `[UStruct]` 的结构体 | `USTRUCT(BlueprintType)` 或蓝图结构体 | 按值读写，修改副本后赋回属性 |
| 自定义结构体数组，如 `FItemStack[]` | `TArray<FItemStack>` | 支持空数组。每个元素独立复制，整个数组通过校验后写回 |
| `Dictionary<int, int>` | `TMap<int32, int32>` | 独立属性最多 8,191 对，按值读写 |
| `HashSet<int>` | `TSet<int32>` | 独立属性最多 16,383 项，按值读写 |
| `Dictionary<int, FItemStack>`、`Dictionary<string, UObject?>`、`Dictionary<EItemGrade, int>` 等 | `TMap` | [键和值的组合](#按-id名称或品质查道具)可在结构体成员中使用 |
| `HashSet<string>`、`HashSet<EItemGrade>`、`HashSet<AActor?>` 等 | `TSet` | 字符串、枚举或可空对象引用 |
| `UObject?[]`、`AActor?[]`、`AWeaponBase?[]`、`UChargeCell?[]`、`UFriendState?[]` | `TArray` | 保留元素顺序，支持 `null` 元素 |

以上属性使用无参的 `[UProperty(BlueprintReadWrite = true)]`。独立的字符串属性最多 65,536 个 UTF-16 代码单元，整数数组最多 65,536 项。枚举成员名和数值、结构体成员名和类型都参与接口校验。修改反射结构或委托签名后要重新打包。具体材质等子类可通过 `UObject?` 属性传递，暂不支持在属性上声明具体代理子类。

`[UDelegate]` 会导出 `BlueprintAssignable` 动态多播委托，C# 用方法调用触发广播，UE 或蓝图负责订阅。委托最多支持 8 个输入参数，返回 `void`，不接受 `ref` 或 `out`。此处的实包测试用 UE 的 `AddDynamic` 绑定监听器，验证字段类型、委托标记、参数和广播次数。

### 用属性和函数选择蓝图类

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial TSubclassOf<APowerGate> GateClass { get; set; }

[UFunction]
public TSubclassOf<APowerGate> ChooseGate(TSubclassOf<APowerGate> value)
{
    GateClass = value.IsNull ? TSubclassOf<APowerGate>.Of<APowerGate>() : value;
    return GateClass;
}
```

可用 `AActor`、`APawn`、`ACharacter`、`APlayerController`、`UObject`、`UActorComponent`、`USceneComponent` 或自定义 `[UClass]` 作为约束。用 `Of<TDerived>()` 引用 C# 类型，用 `FromPath("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C")` 指向已加载的蓝图类。写入时 UE 检查真实父类，路径不存在或父类不匹配会拒绝写入，保留原值。读回的 `Path` 是解析后的 UE 路径。动态类路径只在当前会话有效。已有蓝图仍以原生类为父类时，使用同一原生父类或更宽的 `AActor` 约束。

软引用接受合法的完整对象路径。可以先保存可选玩法的资源路径，等内容包可用后再加载。读取 `IsNull` 只能判断有没有设置路径。已加载的对象会检查类型，未加载的对象需要在加载后确认。类路径应指向生成类，如 `BP_Lift.BP_Lift_C`。软对象可带子对象路径。已有加载器的资源类型和烘焙规则仍然适用。

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial TSoftObjectPtr<UStaticMesh> GateMesh { get; set; }

[UProperty(BlueprintReadWrite = true)]
public partial TSoftClassPtr<APowerGate> OptionalGate { get; set; }

public void SelectGate()
{
    OptionalGate = TSoftClassPtr<APowerGate>.FromPath("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C");
}

public ValueTask<UStaticMesh> LoadGateMesh() => World.LoadAsync(GateMesh);
```

### 跟踪可能先销毁的对象

```csharp
[UProperty(BlueprintReadWrite = true)]
public partial TWeakObjectPtr<APowerGate> LastGate { get; set; }

public void Remember(APowerGate gate) => LastGate = new(gate);
public APowerGate? CurrentGate() => LastGate.Get();
```

弱引用只记录所属世界和对象标识。可以指向同一世界的 `AActor`、`UObject`、`UActorComponent`、`USceneComponent` 以及它们的 C# 自定义类。在游戏线程调用 `Get()` 获取当前有效的代理或脚本，对象销毁或世界断开后返回 `null`。`IsNull` 用来判断句柄是否为空，判断对象是否仍有效用 `IsValid()`。写入 `default` 可显式清除属性。弱引用不会阻止 UE 垃圾回收。

### 用 UE 接口连接不同的 C# 类型

```csharp
[UInterface]
public interface IShiftPower
{
    [UFunction] int Charge(int units);
}

[UClass]
public sealed partial class AShiftRelay : AActor, IShiftPower
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StoredCharge { get; set; }
    [UFunction] public int Charge(int units) => StoredCharge += units;
}

[UClass]
public sealed partial class AShiftSwitch : AActor
{
    [UProperty(BlueprintReadWrite = true)]
    public partial TScriptInterface<IShiftPower> Target { get; set; }

    public void Connect(IShiftPower power) => Target = new(power);
    [UFunction] public int Apply(int units) => Target.Get()?.Charge(units) ?? 0;

    [UFunction]
    public TScriptInterface<IShiftPower> Swap(TScriptInterface<IShiftPower> next)
    {
        var previous = Target;
        Target = next;
        return previous;
    }
}
```

接口和实现方法都标记 `[UFunction]`。`TScriptInterface<T>` 可用作属性、函数输入、返回值以及 `ref/out` 参数。修改接口声明、实现类或涉及接口的反射签名后运行 `prepare`。生成器输出 UE 的 U/I 接口、蓝图原生事件和实现函数。蓝图可以发接口消息，C# 通过 `Get()` 直接调用当前绑定的托管实现。用 `default` 清除选择。目标需要已绑定的 C# 实现，纯蓝图实现暂不能转换成 C# 接口。

### 继承 UE 原生基类

独立工程可使用 SDK 的专用基类，也可从 `Orbit.Bindings.Native.<模块>.Bases` 下的[自动生成父类](Docs/PowerShift/Interop.md#p0-6-自动发现原生父类)派生，例如 `Orbit.Bindings.Native.Engine.Bases.ATargetPoint`。首次声明以及改变原生继承结构时运行 `prepare`。引擎头文件、所需模块依赖和 C++ 调度代码由 SDK 生成。

```csharp
[UClass]
public partial class UShiftSave : USaveGame
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int CompletedGates { get; set; }
}
```

用 `World.NewObject<UShiftSave>()` 创建内存中的存档对象，通过强引用属性保持它存活。它可以继续派生 C# 子类，UE 也能识别它的 `USaveGame` 身份。写入存档文件需要另行调用保存逻辑。

`AStaticMeshActor` 和 `ACameraActor` 也能直接作为 C# 基类。它们保留 UE 构造的根组件和原生网格或相机组件。可继续派生、增加属性、实现蓝图方法，也可以挂接新的场景组件。不要给这些类指定替换根的 `ActorDefaults.RootName` 或根默认组件。

### 在不同作用域共享子系统

```csharp
[UClass]
public sealed partial class UShiftWorldState : UWorldSubsystem
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int Visits { get; set; }
    public override void OnWorldStart() => Visits++;
    public override void OnWorldStop() { /* 释放本次绑定的托管资源 */ }
}
```

调用 `World.GetSubsystem<UShiftWorldState>()` 取得 UE 创建的实例。首次添加类型需要 `prepare`。可继承 `UWorldSubsystem`、`UGameInstanceSubsystem` 和 `ULocalPlayerSubsystem`。本地玩家版本取第一个本地玩家，没有对应实例时返回 `null`。禁止用 `NewObject` 创建子系统。

托管回调按世界和脚本版本执行。启动时获取可用的子系统，晚加入的本地玩家在首次查询时激活。反复查询不会重复调用 `OnWorldStart`。退出世界或更换脚本版本时，按激活的逆序调用 `OnWorldStop`，此时 UE 世界或旧代理可能已失效。切换地图时，游戏实例中的原生属性可随 UE 实例保留。需要跨世界保存的状态应放在 UE 属性中。

### 指定游戏规则、状态和游戏实例

```csharp
[UClass(GameState = typeof(AShiftGameState), PlayerState = typeof(AShiftPlayerState))]
public sealed partial class AShiftGameMode : AGameModeBase { }

[UClass] public sealed partial class AShiftGameState : AGameStateBase { }
[UClass] public sealed partial class AShiftPlayerState : APlayerState { }
[UClass] public sealed partial class UShiftGameInstance : UGameInstance { }
```

运行 `prepare` 后，在项目的 Maps & Modes 里选择生成的 GameMode 和 GameInstance。地图可以单独覆盖 GameMode。使用带比赛状态的 `AGameMode` 时配套使用 `AGameState`。自定义 GameMode 沿用已有的 `DefaultPawn` 和 `DefaultPlayerController` 声明。

用 `World.GetGameMode<AShiftGameMode>()`、`World.GetGameState<AShiftGameState>()`、`World.GetPlayerState<AShiftPlayerState>(0)` 和 `World.GetGameInstance<UShiftGameInstance>()` 获取当前实例。玩家索引对应 GameState 的 PlayerArray。查询时若实例不存在或尚未绑定，结果可为空。客户端没有权威 GameMode。

### 让 C# 控制 Widget Blueprint

```csharp
using Orbit.Bindings;
using Orbit.Contracts;
using UMG = Orbit.Bindings.UMG;

[UClass]
public sealed partial class UShiftDashboard : UUserWidget
{
    [BindWidget] public partial UMG.UTextBlock Title { get; }
    [BindWidget] public partial UMG.UProgressBar Meter { get; }
    [BindWidget(Optional = true)] public partial UMG.UImage? Icon { get; }

    public void SetProgress(float fraction)
    {
        Title.SetText("Power");
        Meter.SetPercent(fraction);
        Icon?.SetIsEnabled(fraction > 0);
    }
}
```

运行 `prepare`，用生成的类作为 Widget Blueprint 的父类，添加同名、同类型的控件。可绑定 `UWidget`、`UTextBlock`、`UButton`、`UImage`、`UProgressBar`。可选控件缺失时返回 `null`。旧面板的控件和这里的控件同名，可以像上例那样使用命名空间别名。

在有本地玩家的世界调用 `World.CreateWidget<UShiftDashboard>("/Game/UI/WBP_ShiftDashboard.WBP_ShiftDashboard_C")`，取得实例后调用 `AddToViewport()`。用 `RemoveFromParent()` 移除。需要在移除后继续使用时，用强引用属性保存实例。更改绑定声明后重新运行 `prepare` 并编译对应蓝图。

纯 C# 界面可以从 `World.CreateWidget<T>()` 开始，用 `CreateRoot` 和 `CreateControl` 构建 UMG 树。已有蓝图可按名称查找生成的控件代理、播放设计器动画。[PowerShift 通关界面](Samples/PowerShiftManaged/Managed/UPowerSummary.cs) 演示了面板布局和点击回调。[验收范围](Docs/PowerShift/Interop.md)。

### 从 C# 调用已有蓝图

如果 C# 是蓝图的父类，请将游戏规则需要的数据和回调声明为接口，在独立适配文件里让具体代理实现接口。用 [BlueprintContract](Docs/BlueprintContracts.md) 注册各蓝图的实现，使用 [BindComponent](Docs/BindComponent.md) 按名称和类型读取已有组件。只有某个分支需要的可调用函数可放在该分支的脚本组件中。已有控件若被蓝图图表使用，可通过 `FindControl<T>()` 取得原控件，避免父类声明同名属性改变原有引脚类型。

在已准备的项目上执行 `./unreal-net.ps1 blueprints $Project -Engine $Engine`，即可从已保存的项目蓝图生成 `Managed/UnrealNetBlueprints.g.cs`。例如 `new Orbit.Blueprints.PowerShift.Blueprints.BP_LiftProxy(gate).Drive(.125f, true, false, false)`。[使用方式与扫描范围](Docs/PowerShift/Interop.md)。需要自定义名称或访问临时蓝图时，也可以手写代理。

扫描还会生成项目枚举、字段均可绑定的用户结构体和对应的容器签名。修改这些资产后请重新扫描并编译。蓝图调用 C# 发生异常时，UE 日志会记录接收对象、操作、槽位和异常堆栈，标量返回类型会回退到默认值。正常的负数返回值仍按原值传递。诊断时请查看日志，单靠默认值无法判断调用是否成功。

```csharp
[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C")]
public sealed partial class LiftProxy : BlueprintProxy
{
    [BlueprintMember] public partial float Progress { get; set; }
    [BlueprintMember("Drive")]
    public partial float Move(float deltaSeconds, bool requested, bool occupied, bool restart);
}
```

对已有实例调用 `new LiftProxy(lift)`，即可读写 `Progress` 并通过 `Move` 调用蓝图的 `Drive`。构造器接受 Actor、组件或 UObject。代理使用已加载的类，支持蓝图生成类和 `/Script/模块.类名` 路径。它不创建新 UE 类，添加代理无需重新生成 C++。字段按反射名访问，函数按声明顺序校验参数，支持 `ref/out`。字段只读时在 C# 只声明 getter。类不匹配抛出 `InvalidCastException`，成员名称、签名或访问权限不匹配抛出 `InvalidOperationException`。

只访问公开的蓝图可见属性和可调用的同步实例函数。禁止直接写入复制字段，不通过此接口调用 RPC。已生成的原生组件类型及具体 Actor、UObject 的原生代理可作为可空参数或返回值。比如蓝图声明的参数是某个具体组件，C# 代理必须使用相同组件类型，不能用基类代替。

### 从数据资产查找表行

```csharp
[UClass]
public sealed partial class UShiftConfig : UPrimaryDataAsset
{
    [UProperty(BlueprintReadWrite = true)] public partial FName ItemCode { get; set; }
}

[UStruct(DataTableRow = true)]
public partial struct FShiftPrice
{
    [UProperty] public int Amount { get; set; }
    [UProperty] public string Label { get; set; }
}
```

用 `prepare` 生成原生数据资产类和继承自 `FTableRowBase` 的行类型。在编辑器里为它们创建资产及数据表，将资产加入烘焙范围。资产基类也可以使用 `UDataAsset`。

```csharp
var config = World.Load<UShiftConfig>("/Game/Config/DA_Shift");
var table = World.Load<UDataTable>("/Game/Config/DT_Prices");
if (table.TryGetRow<FShiftPrice>(config.ItemCode, out var price))
    ShowPrice(price.Label, price.Amount);
```

`GetRowNames()` 返回当前表的行名快照。查不到行时 `TryGetRow<T>` 返回 `false`，UE 行类型不一致时抛出 `InvalidCastException`。读取按标记的字段解码，返回结构体副本，修改副本不会改写表。单行沿用结构体的 64 KiB 上限，行名列表最多 1 MiB。

对已有的蓝图数据表，先用 `blueprints` 生成项目结构体。用生成的结构体作为 `TryGetRow<T>` 的类型参数即可，插件会核对完整的结构体资产路径。以 Cropout 中的职业表为例。

```csharp
using Orbit.Blueprints.Blueprint.Villagers;

var jobs = world.Load<UDataTable>("/Game/Blueprint/Villagers/DT_Jobs");
if (jobs.TryGetRow<ST_Job>(new FName("Wood"), out var job) && !job.Tool.IsNull)
    Console.WriteLine(job.Tool.Path);
```

蓝图结构体的 `FColor` 按通道读写。类选择器和软引用保留声明的目标类型。硬类引用写入时必须能解析为已加载且符合基类约束的类。软对象和软类读写保留资产路径，不触发同步加载。目标已加载时还会校验类型。`default` 表示空引用。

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

函数签名支持 `int`、`float`、`bool`、`string`、`FName`、`FText`、`FGameplayTag`、`FVector`、`FRotator`、`FTransform`、`FLinearColor`、`int[]`、`AActor?`、`UObject?`、自定义对象如 `UFriendState?`、标记了 `[UEnum]` 的字节枚举、标记了 `[UStruct]` 的结构体及其数组，以及[字典、集合和对象数组](#按-id名称或品质查道具)。函数可用其中一种作为返回值或返回 `void`。字符串、数组和集合须非空引用。使用公开的 `partial` 类，普通函数保留方法体，事件和委托写成 `public partial` 声明。暂不支持重载、可选参数、泛型函数和 `in`。

UHT 不允许参数名与继承的反射属性重名。C# 参数 `tags` 会导出成 `Tags`，与 `AActor.Tags` 冲突，可以改用 `seenCodes`。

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

在 [ScanScreen](Managed/Game/ScanScreen.cs) 中，C# 用 `view.World` 创建真实的蓝图实例。切换 DLL 时复用当前 Actor 和组件，重新应用位置偏移、缩放和可见性。重置时用当前版本指定的类创建新对象，确认存在 `SignalMesh` 后再销毁旧对象。V1 指定 `BP_ScanTarget`，V2 指定 `BP_ScanRelay`。显示的形状由业务 DLL 选择，与蓝图默认值分开。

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
- `GetClassPath()` 查询实际类路径。`GetRootComponent()` 返回根组件，`FindSceneComponent(name)` 按运行时 FName 查找。保留名称拼写的编辑器构建检查大小写，未保留拼写的 Shipping 构建忽略大小写，缺失返回 `null`。支持 `USceneComponent` 及派生类共有的位置、旋转、缩放、方向、子组件数量、插槽查询和可见性操作。`GetRelativeTransform()` 查询相对变换，`GetComponentToWorld()` 查询世界变换。父 Actor 销毁后，组件的 `IsValid()` 返回 `false`，读写抛出 `ObjectDisposedException`。
- 同一 Actor 的 C# 代理仍被引用时，`FindActor` 和 `GetOwner` 复用该实例。销毁后 `FindActor` 返回 `null`，旧引用的读写、重复销毁或作为另一个调用的参数都会抛出 `ObjectDisposedException`。同一世界的外部 Owner 可按需借用句柄，仍由原有代码管理其生命周期。
- `FVector` 以三个 double 传递，位置单位为厘米。`SetActorLocation` 返回移动结果，可选 `teleport`。加上 `out FHitResult hit` 参数可开启 Sweep 并读取碰撞结果。`FRotator` 以度表示俯仰、偏航和翻滚。接口还支持缩放、方向、速度、碰撞、隐藏、Owner、标签、距离、点积、Tick 间隔和寿命。

### 用 C# 读取按键、检测命中和抓取物体

在 C# Actor 中可以直接使用 `World`。下面的例子假设关卡有本地玩家，箱子开启物理模拟，阻挡 Visibility 通道，并在网格的 Component Tags 里设置了 `Carryable`。在已有的 `Tick` 中每帧调用 `UpdateCarry()`。按 E 抓取，再按一次释放。

```csharp
private UPhysicsHandleComponent? _handle;

private void UpdateCarry()
{
    var pawn = World.GetPlayerPawn();
    if (pawn == null || !World.TryGetPlayerViewPoint(out var eye, out var view)) return;
    if (_handle == null || !_handle.IsValid())
        _handle = GetComponent<UPhysicsHandleComponent>() ?? AddComponent<UPhysicsHandleComponent>();

    var forward = view.Vector();
    bool use = World.GetInputKey("E").WasJustPressed;
    if (_handle.GetGrabbedComponent() != null)
    {
        if (use) _handle.ReleaseComponent();
        else _handle.SetTargetLocationAndRotation(eye + forward * 150, default);
        return;
    }
    if (use && World.LineTraceSingleByChannel(eye, eye + forward * 280, out var hit, ignoredActor: pawn)
        && hit.Component is { } mesh && mesh.ComponentHasTag("Carryable"))
        _handle.GrabComponentAtLocationWithRotation(mesh, mesh.GetComponentLocation(), default);
}
```

- [本地玩家](Managed/Bindings/WorldInput.cs) 支持按键按下、刚按下、刚松开和模拟量，也可通过 `AddMovementInput` 和 `AddLookInput` 提交输入。`GetInputKey` 读取原始 UE 键名，不解析 Enhanced Input 的动作映射。控制器未就绪时读取返回默认值。`GetPlayerPawn(out bool grounded)` 同时查询移动组件的着地状态。
- [场景查询](Managed/Bindings/WorldQueries.cs) 默认使用 Visibility 通道。射线、盒体扫掠和盒体阻挡检测均可同时忽略一个 Actor 和一个图元组件。盒体传正的半尺寸，单位为厘米。`hit.Location` 是扫掠形状接触时的中心，`hit.ImpactPoint` 是表面接触点。查询未命中时返回 `false`。移动重载 `SetActorLocation(position, out var hit)` 的返回值仍表示移动结果，用 `hit.BlockingHit` 判断阻挡。
- `World.FindActorByTag("Lab")` 按 Actor 标签查找第一个匹配对象，建议用唯一标签并缓存结果。玩家、场景命中和标签查询可以取得 UE 已有对象的代理。借用的 Actor 由 UE 管理，调用 `Destroy()` 或 `SetLifeSpan()` 会抛出 `NotSupportedException`。跨帧缓存时检查 `IsValid()`，热更后用 `GetComponent<T>()` 找回已有手柄。
- 查看 [Power Shift 的交互实现](Samples/PowerShiftManaged/Managed/APowerRules.Interaction.cs) 学习如何避开墙体、判断落点。使用自定义 `Managed/Api.json` 时，请将 `UPhysicsHandleComponent` 加入 `$auto`。升级 SDK 后先重新运行 `prepare`，Shipping 需要重新 `build`。独立回归可运行 [Test-WorldQueries.ps1](Tools/Tests/Test-WorldQueries.ps1)。

### 用 C# 指定玩家角色和控制器

在新项目的 `Managed/Player.cs` 中加入下面两个类。角色沿用 UE 的胶囊体、骨骼网格组件和角色移动组件。单人控制器按 W 前进，按空格跳跃。请用带地面碰撞和 Player Start 的关卡测试，模板的 Entry 空地图没有地面。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass(DefaultPawn = true)]
public sealed partial class ARunner : ACharacter
{
    public override void BeginPlay()
    {
        MaxWalkSpeed = 520;
        JumpZVelocity = 600;
    }
}

[UClass(DefaultPlayerController = true)]
public sealed partial class ARunnerController : APlayerController
{
    public override void Tick(float deltaSeconds)
    {
        if (!IsLocalController() || GetPawn() is not ACharacter hero) return;
        if (World.GetInputKey("W").IsDown)
            hero.AddMovementInput(hero.GetActorForwardVector());
        var space = World.GetInputKey("SpaceBar");
        if (space.WasJustPressed) hero.Jump();
        if (space.WasJustReleased) hero.StopJumping();
    }
}
```

首次接入可以在项目设置的「地图和模式」中选择 `OrbitPlayerGameMode`，也可以在关闭编辑器时修改 `Config/DefaultEngine.ini` 的以下配置。确认关卡的 GameMode Override 没有覆盖项目设置。UE 登录时会自动创建控制器、生成并控制角色。

```ini
[/Script/EngineSettings.GameMapsSettings]
GlobalDefaultGameMode=/Script/OrbitBridge.OrbitPlayerGameMode
```

选好游戏模式后，停止 PIE，点「编译 C#」。现在可以直接增加 `APawn`、`ACharacter` 和 `APlayerController` 子类、添加反射成员、设定默认类或继承其他 C# 玩家类。再次播放时，游戏模式在登录前读取新的选择。`ACharacter` 的根仍是胶囊体，默认组件可以挂在胶囊体下。控制器由 UE 创建，不能用「预览动态 C# Actor」或 `SpawnActor` 创建。

每种默认标记最多选一个具体类。移除标记后相应位置沿用 `AGameModeBase` 的默认值。已有 GameMode 蓝图的项目可直接用普通 `[UClass]`，在蓝图中指定已保存的派生蓝图。插件不会改写项目的 GameMode 设置。包含 原生伤害重写的继承树仍需 `prepare`。

[玩家测试](Tools/Tests/Test-DynamicPlayers.ps1)检查三类玩家、继承、角色移动组件、控制权切换和编辑器重开。加 `-WithShipping` 会再验证打包后的角色、控制器和 Pawn 都使用保存的蓝图类。

[玩家接口](Managed/Bindings/PlayerControl.cs) 也能操作现有蓝图角色。`World.GetPlayerController()` 和 `World.GetPlayerPawn()` 在对象就绪前返回 `null`。它们与 `FindActor` 返回同一份常驻代理，可用 `is ACharacter` 判断类型。热更时替换的是 C# 行为实例，跨版本识别同一对象请用 `Id`。控制权可在有权限的一端通过 `Possess` 和 `UnPossess` 切换。裸 `APawn` 需自行处理移动输入，走路和跳跃建议用 `ACharacter`。已有 Enhanced Input 映射时可用下节的动作回调驱动角色，避免同时轮询同一按键。

### 在 C# 里声明默认组件和绑定 Enhanced Input

下面的 Actor 自带碰撞盒和子网格。把类编译进项目后，在派生蓝图里给 `Lamp` 选择网格，玩家按下交互键就能切换灯的可见性。示例假定本地玩家的 Enhanced Input 已初始化，项目有 `IMC_Game` 映射和其中的 `IA_Use` 动作。替换成项目的真实资产路径，并确认打包包含这些资产。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass]
public sealed partial class ALampSwitch : AActor
{
    [DefaultComponent]
    public UBoxComponent Sensor { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(Sensor))]
    public UStaticMeshComponent Lamp { get; private set; } = null!;

    public override void BeginPlay() => BindControls();
    public override void OnReload() => BindControls();

    private void BindControls()
    {
        World.AddInputMappingContext("/Game/Input/IMC_Game.IMC_Game", priority: 0);
        World.BindInputAction("/Game/Input/IA_Use.IA_Use", ETriggerEvent.Started, _ =>
        {
            if (World.GetPlayerPawn() is { } player && Sensor.IsOverlappingActor(player))
                Lamp.SetVisibility(!Lamp.IsVisible());
        });
    }
}
```

**组件**　给碰撞盒配置与 Pawn 的重叠响应，双方启用 Generate Overlap Events。默认组件由 UE 构造，在蓝图中可见。默认支持 `USceneComponent`、`UBoxComponent`、`UStaticMeshComponent`、`UCameraComponent`、`UChildActorComponent` 和 `UPhysicsHandleComponent`。[独立项目](#直接用-c-调用引擎组件)默认还可创建胶囊体、球体、弹簧臂、点光源、[实例化网格和文字组件](#批量生成场景和文字标牌)。物理手柄没有场景层级。使用公开的非空自动属性和私有 setter。

- **挂接**　场景组件默认挂到根节点。用 `Parent = nameof(Sensor)` 指向本类或父类的场景组件。停止 PIE，点「编译 C#」即可新增默认组件或调整挂点。派生蓝图保留组件模板，Actor 在 `BeginPlay` 和 `OnReload` 前能读到组件。
- **根组件**　把上例 `Sensor` 的标记换成 `[DefaultComponent(Root = true)]`，碰撞盒就成为根组件，`Lamp` 挂在碰撞盒下。显式根只能在继承树顶端的 `AActor` 或 `AActor<TState>` 脚本声明一次，不能再指定 `Parent` 或自定义 `RootName`。省略时沿用 `OrbitRoot`。
- **沿用蓝图根组件**　迁移已有蓝图时，可在直接继承普通 Actor 或 Pawn 的首个脚本上声明 `[ActorDefaults(BlueprintRoot = true)]`。此时蓝图子类提供根组件。脚本及其派生类不能再声明默认组件，也不能指定 `RootName`。直接创建该脚本的原生类时不会自动补根组件。
- **保存与迁移**　创建派生蓝图时，C# 组件类和关联的宿主会一起保存。已发布组件的删除、改名、换类型或切换根需要迁移蓝图引用，编辑器会拒绝直接覆盖。修改方法体仍可在 PIE 中热更。

**动作**　[BindInputAction](Managed/Bindings/EnhancedInput.cs) 支持 `Started`、`Triggered`、`Ongoing`、`Canceled`、`Completed`，每次绑定一个阶段。帧末回调收到 UE 处理后的值，数字键和一维轴读 `X`，移动轴读 `X`、`Y`，三维轴读 `Vector`。玩家控制器或 Pawn 的 Enhanced Input 组件已绑定某个动作时，可用唯一短名，如 `"IA_Move"`。同名动作使用完整路径。路径首次使用可能同步加载资源。

**生命周期**　动作和映射返回 `IDisposable`，脚本结束或 DLL 退役时自动解绑，也可以在游戏线程提前 `Dispose()`。同一玩家可共享相同优先级的映射，优先级冲突会报错。已由蓝图添加的映射可以直接使用。若玩家尚未就绪，可在玩家初始化后再绑定。`TryBindInputAction(..., out var subscription)` 在玩家未就绪或找不到动作时返回 `false`。项目需启用 Enhanced Input，并为玩家使用 Enhanced Player Input 和 Enhanced Input Component。

### 直接用 C# 配置角色、相机和按键

可以在 `[UClass]` 角色上声明碰撞体和移动参数，在相机属性上声明视野、位置和后处理设置。停止 PIE，点「编译 C#」即可更新动态蓝图。省略的设置沿用父类或引擎默认值，显式的 `false` 和 `0` 也会生效。原生构造函数会使用相同的声明。

```csharp
[UClass(DefaultPawn = true)]
[CharacterDefaults(CapsuleRadius = 40, CapsuleHalfHeight = 90, MaxWalkSpeed = 400)]
public sealed partial class AWalker : ACharacter
{
    [DefaultComponent, CameraDefaults(Z = 70, UsePawnControlRotation = true,
        FieldOfView = 90, ManualExposure = true, MotionBlurAmount = 0)]
    public UCameraComponent Camera { get; private set; } = null!;
}
```

如果项目没有现成的输入资产，在本地玩家和 Enhanced Input 组件就绪后调用下面的代码。每次安装返回一个可释放的映射，在当前脚本结束或被替换时自动移除。每个版本安装一次。完整的初始化时机见 [AShiftController](Samples/PowerShiftManaged/Managed/AShiftPlayer.cs)。

```csharp
World.AddRuntimeInputMapping("IA_Move", EInputActionValueType.Axis2D,
    [new("D"), new("A", Negate: true), new("W", Swizzle: true), new("S", Negate: true, Swizzle: true)],
    InputForward.Move, cumulative: true);
World.AddRuntimeInputMapping("IA_Look", EInputActionValueType.Axis2D,
    [new("Mouse2D")], InputForward.Look, scale: 1.4f);
```

`InputForward.Move` 使用当前 Pawn 的前向和右向，`Look` 转发偏航和俯仰，两者都在输入帧内生效。`Quit` 只响应按下动作，在 PIE 中跳过。其他行为可省略 `forward`，再用 `BindInputAction` 按唯一动作名订阅。控制器支持 `SetInputModeGameOnly()`、`SetIgnoreMoveInput` 和 `SetIgnoreLookInput`。后两项遵循 UE 的计数规则，每次传入 `true` 都要配对一次 `false`。

### 用 C# 接管已有蓝图的父类

[PowerShiftManaged](Samples/PowerShiftManaged/README.md) 的项目 C++ 只剩模板自带的模块入口。原来的关卡父类由 [APowerLab.cs](Samples/PowerShiftManaged/Managed/APowerLab.cs) 声明，蓝图仍能选择规则和门的子类。下面是一个最小的父类示例。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass]
public sealed partial class ADoor : AActor { }

[UClass]
[ActorDefaults(RootName = "RoomRoot", Tags = new[] { "Puzzle.Room" },
    TickGroup = ScriptTickGroup.PrePhysics)]
public sealed partial class ARoom : AActor
{
    [ActorClassProperty(typeof(ADoor))]
    public ActorClass? DoorClass { get; private set; }

    [UProperty(1f, BlueprintReadWrite = true, ClampMin = 0, ClampMax = 3)]
    public partial float LightScale { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial AActor? Door { get; set; }

    public override void BeginPlay()
    {
        var position = GetActorLocation();
        Door = DoorClass == null ? World.SpawnActor<ADoor>(position) : World.SpawnActor(DoorClass, position);
    }
}
```

- `[ActorDefaults]` 同时设置 Actor 和脚本组件的 Tick 分组。生成的蓝图继承父类的标签，子类可追加标签、覆盖分组。停止 PIE 后修改标签或分组，点「编译 C#」，再保存受影响的蓝图和地图。实例自行添加的标签和改过的分组会保留。
- `RootName` 在普通 Actor 的第一个 `[UClass]` 上设置，不能与 `[DefaultComponent(Root = true)]` 同时使用。动态注册时请用不与成员重名的 ASCII 标识符，特殊名称走原生构造。已有蓝图的根不能直接删除、改名或替换。迁移前先备份并处理旧蓝图及引用，重新 `prepare` 不会自动重写这些资产。
- `[ActorClassProperty]` 生成 `TSubclassOf<AActor>`。类选择器按名称读取，不会占用反射字段槽位。保存子蓝图和地图后，同名选择器会保留原有选择。绑定和热更时会读取蓝图或实例上的选择。未选择、无法生成或不满足指定父类约束时得到 `null`。
- `ClampMin` 和 `ClampMax` 控制详情面板中数值的编辑范围。`VisibleInstanceOnly` 让 C# 写入运行状态，蓝图和实例详情面板只读。使用 `[EditorPreview("Room", LightScaleProperty = nameof(LightScale))]` 可按关卡实例调整预览灯光倍率。

### 调整详情面板里的 C# 属性

在 Actor、组件或 UObject 上声明属性，停止 PIE 后点「编译 C#」。下面的速度只有勾选 `UseBoost` 时才允许在详情面板编辑。

```csharp
[UProperty(false, BlueprintReadWrite = true, Category = "Movement")]
public partial bool UseBoost { get; set; }

[UProperty(600f, BlueprintReadWrite = true, Category = "Movement|Boost",
    ToolTip = "冲刺时的目标速度", EditCondition = nameof(UseBoost), ClampMin = 0, ClampMax = 1200)]
public partial float BoostSpeed { get; set; }
```

`EditCondition` 接受本类或父类的另一个反射布尔属性，也可用 `"!" + nameof(UseBoost)` 取反。数值范围只控制编辑器输入。实例只读属性用 `VisibleInstanceOnly = true`，不能与编辑条件或范围同时使用。以上配置用于类属性，结构体内部成员暂不支持。

对于没有存活原生实例的动态类，上例的声明可以在停止 PIE 后编译。已有蓝图迁移时要保留属性结构、根组件名和事件签名，并根据项目设置 Core Redirects。PowerShift 的全部原生反射类型都已移出游戏模块，因而采用[整个脚本包的重定向](Samples/PowerShiftManaged/Config/DefaultEngine.ini)。混合项目应只重定向迁移的类型，避免改变其他原生类的解析位置。

### 跨 Actor 调用、音效和自动回放

从关卡或蓝图生成的 Actor 上调用 `actor.GetScript<APowerGate>()`，可以拿到绑定到该对象的当前 C# 类。脚本尚未绑定、类型不符或已结束时返回 `null`。热更期间保留 Actor 引用，换版后再次查询脚本。参见 [PowerShift 的门控和音效](Samples/PowerShiftManaged/Managed/APowerRules.Devices.cs)。

用 `World.Load<USoundBase>("/Game/PowerShift/Audio/GateUp")` 加载已有声音资源，再调用 `World.PlaySound2D(clip, volume: .63f, pitch: 1f)`。长期使用的声音需要保存在 UE 的引用属性中，确保打包时也包含对应资产。

[C# 回放](Samples/PowerShiftManaged/Managed/APowerRules.Walkthrough.cs) 用 `World.HasLaunchFlag("ShiftTest")` 启用测试，用 `controller.SendInputKey("W", true)` 和 `false` 向本地 UE 控制器送入按下和释放。`World.RequestScreenshot("Tests/Arrival")` 在下一帧保存 `Saved/Tests/Arrival.png`，截图忙时返回 `false`。测试结果可写入 `World.GetSavedDirectory()`，最后用 `World.RequestGameExit(status)` 请求退出。编辑器和 PIE 中的退出请求返回 `false`。

### 在 C# 里接收触发区进入和离开事件

给蓝图上的碰撞盒添加组件标签 `DoorSensor`，将对 Pawn 的碰撞响应设为 Overlap，再给指示灯网格添加标签 `Indicator`。触发区和玩家的碰撞组件都要启用 Generate Overlap Events，并允许查询。在 C# Actor 里添加以下代码，玩家进入触发区时显示指示灯，完全离开时隐藏。

```csharp
private IDisposable? _sensor;

public override void BeginPlay() => WatchDoor();
public override void OnReload() => WatchDoor();

private void WatchDoor()
{
    var box = FindComponentByTag<UBoxComponent>("DoorSensor");
    var light = FindComponentByTag<UStaticMeshComponent>("Indicator");
    if (box == null || light == null) return;
    void Refresh()
    {
        if (light.IsValid())
            light.SetVisibility(World.GetPlayerPawn() is { } player && box.IsOverlappingActor(player));
    }
    _sensor = box.SubscribeOverlap(_ => Refresh());
    Refresh();
}

public override void EndPlay(int reason) => _sensor?.Dispose();
```

- [SubscribeOverlap](Managed/Bindings/WorldOverlaps.cs) 订阅 UE 的 BeginOverlap 和 EndOverlap。用 `e.IsBegin` 区分进入和离开，用 `OtherComponent`、`OtherBodyIndex` 和 `FromSweep` 区分来源。订阅前已经存在的重叠不会补发，示例调用 `Refresh()` 读取初始状态，并在收到通知时查询整个玩家，避免角色的一个组件离开就熄灯。
- 通知在世界帧末、`NextFrameAsync()` 恢复前按顺序派发。同一帧内进出会收到两次通知，回调中新产生的重叠留到下一次派发。对端被销毁时，`OtherActor` 或 `OtherComponent` 可能为 `null`。
- 在游戏线程调用 `Dispose()` 可提前取消，排队中尚未派发的通知也会跳过。源组件销毁、脚本结束和旧 DLL 退役后停止通知。热更时在 `OnReload()` 重新订阅，换版失败会保留原有监听器。

### 用 C# 定义 ActorComponent 和 SceneComponent

只处理逻辑的组件继承 `UActorComponent`。需要挂接和空间变换的组件继承 `USceneComponent`。在项目的 `Managed` 目录写带 `[UClass]` 的公开类，类名以 U 开头。插件会生成 UE 类，无需手写业务 C++ 或配置 `Api.json`。

#### 不重启编辑器添加组件

升级 SDK 后先关闭项目编辑器，运行一次 `prepare -Open`。在 `Managed/UChargeCell.cs` 中加入下面的电池组件，命名空间换成自己的项目名。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

namespace MyGame;

[UClass]
public sealed partial class UChargeCell : UActorComponent
{
    [UProperty(100, BlueprintReadWrite = true)]
    public partial int Energy { get; set; }

    [UFunction]
    public int SpendCharge(int cost)
    {
        if (cost > 0 && cost <= Energy) Energy -= cost;
        return Energy;
    }
}
```

1. 在 C# Actor 的 `BeginPlay` 中写 `var cell = GetComponent<UChargeCell>() ?? AddComponent<UChargeCell>();`，再调用 `cell.SpendCharge(5)`。停止 PIE，选择 **工具 → C# · Unreal .NET → 编译 C#**。进入 PIE 即可验证。动态创建的场景组件会挂到现有根节点上。
2. 要把电池保存到 Actor 蓝图或关卡里，选择 **创建 C# 派生蓝图…**，输入 `UChargeCell`。在「添加组件」里搜索 `BP_ChargeCell`，挂到 Actor 上，再保存 Actor 蓝图或关卡。临时类和生成的父蓝图不会出现在菜单中。把 `Content/UnrealNet/` 下的 `BP_ChargeCell.uasset`、`Generated/CS_ChargeCell.uasset` 和 `Generated/CS_ChargeCell.json` 一起提交。描述文件由插件自动维护。
3. 再加一个反射属性，停止 PIE 后重新编译。原有同名同类型的属性保留实例值，新属性使用声明的默认值。保存有改动的蓝图和关卡。普通函数可以增加非容器值参数或调整参数顺序。改动既有引脚的名称或类型时请先增加新函数并迁移调用方。

该流程也支持两种组件的 [C# 继承链](#在编辑器里添加子类)和[强类型引用](#直接引用自定义组件)。也可将具体组件声明为 `[DefaultComponent]`。[调整属性元数据](#调整详情面板里的-c-属性)后直接编译即可，组件选择器仍需 `prepare`。在方法里调用 `GetComponent<T>()` 或 `AddComponent<T>()` 不会引入这种反射依赖。发布前重新 `build`，确保引用的子蓝图纳入烘焙。

[Test-DynamicComponents.ps1](Tools/Tests/Test-DynamicComponents.ps1) 从没有自定义组件的项目开始，验证两类组件注册、属性迁移、场景挂接、蓝图调用、委托、PIE 换版和冷启动后的「添加组件」菜单，并检查原生模块和生成头的哈希。

#### 让机器人自带电池和支架

下面是另一种用法。机器人把电池和支架声明为默认组件，运行时创建探头并保存在 `CurrentProbe` 中。换版后可以直接读取这个属性。将下面的代码和上面的 `UChargeCell` 类放在一起即可。默认组件可以直接用 C# 定义的类型，无需先创建 `BP_ChargeCell`。

```csharp
[UClass]
public class UScannerMount : USceneComponent { }

[UClass]
public sealed class UScannerProbe : UScannerMount { }

[UClass]
public sealed partial class AScannerBot : AActor
{
    [DefaultComponent]
    public UChargeCell Battery { get; private set; } = null!;

    [DefaultComponent]
    public USceneComponent Pivot { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(Pivot))]
    public UScannerMount Mount { get; private set; } = null!;

    [UProperty(VisibleInstanceOnly = true)]
    public partial UScannerProbe? CurrentProbe { get; set; }

    public override void BeginPlay()
    {
        var probe = AddComponent<UScannerProbe>();
        if (!probe.AttachTo(Mount))
        {
            probe.DestroyComponent();
            return;
        }
        probe.SetRelativeLocation(new FVector(0, 0, 25));
        CurrentProbe = probe;
        Battery.SpendCharge(5);
    }
}
```

1. 停止 PIE，点「编译 C#」。如需手动添加组件，可以先创建组件派生蓝图，再到「添加组件」里搜索该蓝图。组件支持抽象基类、继承的 `[UProperty]`、`[UFunction]`、蓝图事件和 `[UDelegate]`。抽象类只用作基类或查询条件。
2. Actor 的 `BeginPlay` 开始时已绑定默认组件。组件可以通过 `Owner` 和 `World` 访问所属 Actor 和世界，重写 `BeginPlay()`、`Tick(float)`、`OnReload()`、`EndPlay(int)`。组件可能比 Actor 的 C# 脚本先启动，避免在组件的 `BeginPlay` 中依赖 `Owner.GetScript<AScannerBot>()`。
3. `GetComponents<UScannerMount>()` 可以找到支架和派生的探头。按标签查找可用 `FindComponentByTag<UScannerProbe>("Scanner")`，先给探头添加对应标签。拿到 UE 组件代理时，用 `proxy.GetScript<UScannerMount>()` 取当前脚本，类型不符、未激活或已销毁时返回 `null`。需要保存已有组件的引用时，使用下面的可空 `[UProperty]`。
4. 替换 DLL 时会先按原有 UE 实例重建组件脚本，再绑定 Actor 的默认组件。上例换版后电量仍为 95，`CurrentProbe` 返回新 DLL 中对应原探头的脚本。使用 `AActor<TState>` 时，也可以在共享值类型状态中保存 `ComponentId`，需要时用 `FindComponent<UScannerProbe>(id)` 取回探头。`TSubclassOf<UActorComponent>` 也能保存到该状态中，类标识仅在当前进程有效。
5. 脚本的 `OnReload` 和入口的 `OnWorldReload` 阶段只读取恢复的属性。在 `OnReloadCommitted` 或 `OnWorldReloadCommitted` 中创建或销毁组件。异步代码也可以先 `await World.NextFrameAsync()`，取消时应立即返回。

运行 [Test-ManagedComponents.ps1](Tools/Tests/Test-ManagedComponents.ps1) 验证 Win64 Shipping 换版和拒绝新版后的恢复。加 `-Editor` 验证蓝图派生、反射调用、PIE 换版和重新进入游戏。

### 直接引用自定义组件

接上面的扫描机器人示例。给控制器保存当前供电的电池和需要驱动的支架。电池可以装在另一台机器人上，支架数组也可以放入派生类 `UScannerProbe`。

```csharp
[UClass]
public sealed partial class UScannerController : UActorComponent
{
    [UProperty(BlueprintReadWrite = true)]
    public partial UChargeCell? ActiveCell { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UScannerMount?[] Targets { get; set; }

    [UFunction]
    public UChargeCell? SwitchCell(UChargeCell? incoming)
    {
        var previous = ActiveCell;
        ActiveCell = incoming;
        CellChanged(previous, incoming);
        return previous;
    }

    [UDelegate]
    public partial void CellChanged(UChargeCell? oldCell, UChargeCell? newCell);
}
```

在 `AScannerBot.BeginPlay()` 挂接探头成功后加入以下代码。蓝图也可以调用 `SwitchCell`，输入、返回和委托引脚都保留 `UChargeCell` 类型。

```csharp
var controller = AddComponent<UScannerController>();
controller.SwitchCell(Battery);
controller.TargetsLive.Add(probe);
controller.ActiveCell?.SpendCharge(1);
```

- `[DefaultComponent]` 让 UE 创建默认子对象。`[UProperty]` 保存已有实例的引用，赋值或清空引用不会创建、挂接、转移或销毁组件。旧的 `[UProperty] public USceneComponent? Anchor { get; private set; }` 仍按场景组件选择器处理。
- 实时属性用 `public partial` 和 `BlueprintReadWrite` 或 `VisibleInstanceOnly`。引用类型必须是带 `[UClass]` 的可空组件类，支持抽象基类、具体类和蓝图派生实例。可以在 Actor、组件、UObject、`[UStruct]`、函数参数及返回值、`ref/out`、事件和委托中使用。数组元素、字典值和集合元素也可保存组件引用，容器本身保持非空。
- 读取时按 UE 组件身份查找当前 DLL 的脚本。同类组件各自独立，组件已销毁或未绑定时读到 `null`。写入时拒绝其他世界、旧 DLL 或类型不匹配的实例。热更后重新读取属性，避免缓存上一版脚本。`OnReload` 中可以读取已恢复的引用，等恢复完成后再赋值。
- 多个组件销毁后，数组保留原有下标，字典保留原有键，失效的值读作 `null`。`HashSet<UChargeCell?>` 中的失效项和显式空值合并为一个 `null`。实时集合按这个规则计数，`Remove(null)` 会移除所有失效项。统计组件集合数量或查找空值时会扫描集合，查找有效组件仍使用 UE 哈希表。

### 按类型或标签查找组件

在 [ScanScreen.cs](Managed/Game/ScanScreen.cs) 中，`target` 是已登记的 `AActor`。蓝图上有多个同类型组件时，可以按名称或组件标签区分。示例只在创建目标或引用失效时重新查找网格。

```csharp
var script = target.GetComponent<UOrbitScriptComponent>();
var mesh = target.GetComponent<UStaticMeshComponent>();
var all = target.GetComponents<UActorComponent>();
var scenes = target.GetComponents<USceneComponent>();

var first = target.FindComponentByTag<UMeshComponent>("Signal");
var tagged = target.GetComponentsByTag<UActorComponent>("Signal");

var type = TSubclassOf<UActorComponent>.Of<UMeshComponent>();
var meshes = target.GetComponentsByClass(type);
```

- 两个扫描蓝图各预置根节点、网格和 `ManagedScript`。脚本在 `BeginPlay` 添加盒体和相机。运行时共有五个组件，除脚本外的四个都属于场景组件。查询脚本拿到的是 UE 组件代理，C# 行为实例由宿主在换版时重建。
- 单项查询返回 UE 找到的第一个匹配项，未命中返回 `null`。批量查询返回数组快照，未命中返回空数组。标签来自组件的 **Component Tags**，与对象名称、Actor 标签分开设置。上例的 `Signal` 需要自行设置。空白标签和默认的类参数会抛出 `ArgumentException`。
- 查找引擎组件时，泛型和显式传类的四组查询共用四个原生入口。派生类按最接近的已登记类型创建代理。查找 C# 自定义组件时，两种写法都按所属 Actor 和注册顺序匹配当前脚本，支持基类和标签。[`TSubclassOf<T>`](Managed/Bindings/ComponentQuery.cs) 可以指定已登记的引擎类型或 C# 组件类，不能直接按任意蓝图路径或接口类型过滤。
- [UHT 扩展](Tools/UhtExport/OrbitExport.cs) 从选定的引擎组件和生成的脚本组件向上读取父类。[生成器](Tools/Generator/ComponentCatalog.cs) 将类型表纳入接口指纹。新增组件类型需要重新生成绑定并构建原生包，已有类型的查询逻辑可以随业务 DLL 更新。

### 在运行时创建和销毁组件

给已有根节点的 Actor 直接添加组件。下面的例子用原生 `ATargetPoint`，无需预制蓝图。`SetBoxExtent` 的三个值是以厘米为单位的半尺寸。

```csharp
var actor = world.SpawnTargetPoint(new FVector(0, 0, 100));
try
{
    var box = actor.AddComponent<UBoxComponent>();
    var camera = actor.AddComponent<UCameraComponent>();
    if (!camera.AttachTo(box))
    {
        throw new InvalidOperationException("Camera attachment failed.");
    }
    box.SetBoxExtent(new FVector(6, 6, 5));
    camera.SetFieldOfView(75);

    camera.DestroyComponent();
    box.DestroyComponent();
}
finally
{
    actor.Destroy();
}
```

[ScanTargetScript.cs](Managed/Game/ScanTargetScript.cs) 演示组件如何跨换版存活。`BeginPlay` 创建这两个组件，把 `box.Id` 和 `camera.Id` 存入 [ScanScriptState](Managed/Contracts/ScanScriptState.cs)。`OnReload` 用 `Owner.FindComponent<UBoxComponent>(State.Volume)` 和 `Owner.FindComponent<UCameraComponent>(State.Camera)` 找回原实例并检查挂接关系，`OnReloadCommitted` 再应用当前版本的参数。同一 Actor 上有多个相同类型的组件时也能区分。

| UE 独立读回的值 | V1 | V2 | 恢复 V1 |
|---|---:|---:|---:|
| 盒体半尺寸 XYZ（厘米） | 6 × 6 × 5 | 12 × 12 × 10 | 6 × 6 × 5 |
| 相机视野角 | 75° | 95° | 75° |
| 每个目标的盒体和相机 | 各 1 个 | 各 1 个 | 各 1 个 |

- [AddComponent](Managed/Bindings/ComponentLifetime.cs) 和 `[DefaultComponent]` 支持具体的 C# 组件类和[可创建组件清单](Tools/Generator/ComponentCatalog.cs)中的引擎类型。也可传入 `TSubclassOf<UActorComponent>.Of<UBoxComponent>()`。创建时自动注册，场景组件会挂到根节点，物理手柄无需根节点。`AttachTo` 默认保持相对变换，需要保持世界变换时传入 `EAttachmentRule.KeepWorld`。
- 新的图元默认禁用碰撞和重叠事件，相机默认不自动激活。示例只演示组件参数和层级，未切换玩家视角。创建静态网格组件或子 Actor 组件本身不会指定网格资产或子 Actor 类。
- `ComponentId` 仅在当前世界会话中有效。组件已销毁、所属 Actor 不符或类型不匹配时，按 ID 查找返回 `null`。禁止直接销毁预置件。销毁父节点前先移走或销毁它的子节点。卸载时，UE 创建的 Actor 会保留原组件，由桥创建的动态组件会清理。
- 新版插件改变了原生函数表。首次使用要重新生成绑定并构建游戏，之后改已有组件的创建逻辑和参数只需替换业务 DLL。已有目标换版时执行 `OnReload`，不会重新执行 `BeginPlay`。

物理组件可以用 `crate.SetPhysicsAxisLocks(PhysicsAxes.None, PhysicsAxes.All)` 保留平移、锁住全部旋转。两个参数都传 `PhysicsAxes.None` 可解除锁定，焊接到其他刚体的组件不支持独立设置。纯装饰组件可以用 `component.SetCanEverAffectNavigation(false)` 关闭对导航网格的影响。

### 从 C# 绘制玩家 HUD

上面的 `OrbitPlayerGameMode` 已使用插件的 `AOrbitHUD`。如果沿用自己的 GameMode，在蓝图中把 HUD Class 设成 OrbitHUD 或其子类。以下示例可作为项目的默认控制器，也可以把绘制代码放进现有控制器。每个项目只声明一个默认控制器。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass(DefaultPlayerController = true)]
public sealed partial class AExampleController : APlayerController
{
    private readonly HudCanvas hud = new();

    public override void Tick(float deltaSeconds)
    {
        if (!TryGetHudSize(out int width, out int height)) return;
        hud.Clear();
        hud.DrawRect(0, 0, width, 48, new FLinearColor(0, 0, 0, 0.7f));
        hud.DrawText("Ready", width * 0.5f, 24, 20, new FLinearColor(1, 1, 1),
            centerX: true, centerY: true);
        SubmitHud(hud);
    }
}
```

`TryGetHudSize` 在首次绘制前返回 `false`，尺寸和坐标使用本地玩家画布的像素。`hud.Clear()` 复用 C# 缓冲区，`SubmitHud` 将这一帧完整复制给 UE。停止更新后，最后一帧仍会显示，调用控制器的 `ClearHud()` 即可移除。每帧最多 2048 条命令和 65536 个 UTF-16 代码单元。

### 用 C# 给关卡中的 Actor 添加编辑器预览

在 `[UClass]` Actor 上标记一个无参数的静态工厂方法。停止 PIE，点「编译 C#」，将这个 Actor 的派生蓝图拖入关卡即可看到文字。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass]
public sealed partial class ASignExample : AActor
{
    [EditorPreview("Example")]
    internal static ScenePreview BuildSign()
    {
        var scene = new ScenePreview("Example");
        scene.AddText(FTransform.Identity, "Hello", 24, new FLinearColor(1, 1, 1));
        return scene;
    }
}
```

`generate`、`prepare`、`build` 和编辑器的「编译 C#」会在独立的 .NET 进程中执行标记的方法。工厂只构造数据，不能读取正在运行的世界。同一条继承链仅允许一个工厂，子类继承父类预览，预览名在项目内唯一。新增、改名或移除预览标记时停止 PIE，点「编译 C#」。编辑器先暂存预览，随编译结果发布到 `Intermediate/UnrealNet/Example.preview`。仅修改工厂内容也会刷新关卡实例，旧的预览组件会清理。PIE 补丁不会运行工厂。

预览组件在进入游戏时清理。运行时可用同一份布局数据创建真实组件。网格和材质使用完整的对象路径，例如 `/Engine/BasicShapes/Cube.Cube`。已有蓝图或原生宿主的项目，也可以在独立的 C# 类型上标记工厂，在宿主的构造脚本中调用 `Build Scene Preview`，进入游戏时调用 `Clear Scene Preview`。示例见 [PowerShift 编辑器预览](Samples/PowerShiftManaged/Managed/FacilityPreview.cs) 和 [运行时场景](Samples/PowerShiftManaged/Managed/APowerRules.Facility.cs)。

### 接入自己的蓝图

在 UE 编辑器中把 Actor 蓝图放入 [Content/Orbit/Blueprints](Content/Orbit/Blueprints)，或将其目录加入 [DirectoriesToAlwaysCook](Config/DefaultGame.ini)。扫描界面使用两个示例蓝图。需要重建时，先编译 `OrbitEditor Win64 Development`，再运行 [New-ScanBlueprints.ps1](Tools/Assets/New-ScanBlueprints.ps1)。已有文件需要显式指定 `-Replace`。脚本把已编译的 OrbitBridge 编辑器模块复制到临时项目，重载资产并验证组件。运行游戏不需要 Python。

如要沿用扫描示例，请使用可移动根组件和名为 `SignalMesh` 的可移动 `UStaticMeshComponent` 子组件，保留材质槽 0。示例模型来自 `/Engine/BasicShapes`，材质和纹理来自 `/Game/Orbit/Signals`。这些要求来自 [ScanScreen](Managed/Game/ScanScreen.cs)，通用 `SpawnActor` 可以创建其他布局的蓝图。

更改 [V2.cs](Managed/Versions/V2.cs) 中的 `TargetClass`，运行 `./Build-Patch.ps1`，切到 V2 后重置。前提是目标资产已随包烘焙。当前尚未支持任意蓝图变量或自定义蓝图函数调用。

## 在蓝图里挂载 C# 脚本

1. 用 UE 5.9 打开 `Orbit.uproject`，在 `Content/Orbit/Blueprints` 中打开 `BP_ScanTarget`，选中 `ManagedScript`。新 Actor 蓝图可在 **Add Component** 搜索 `Orbit Scan Target Script`，脚本类型由生成的组件指定。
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
| `Tick(float deltaSeconds)` | 脚本重写或继承了 Tick 实现时，在游戏线程执行，单位为秒 |
| `OnEvent(string name, int value)` | UE 同步调用当前版本的脚本 |
| `OnReload()` | 新 C# 实例接收原 Owner 和状态副本后验证，抛出异常会拒绝候选版本 |
| `OnReloadCommitted()` | 替换成功后对已恢复的实例执行，可修改 UE 世界，不会重复 BeginPlay |
| `EndPlay(int reason)` | UE 结束组件生命周期。若宿主先解绑，传 -1，此时 Owner 可能已经失效 |

脚本绑定前，桥组件会保留 Tick 以便在宿主就绪后重试。绑定成功后，只有实际重写了 `Tick` 的脚本才会收到逐帧回调。普通 Actor 的桥组件及直接使用生成类的 C# ActorComponent 在没有回调时会停止 Tick。派生的原生或蓝图组件仍可执行自己的 Tick。

若 `Tick` 抛出异常，宿主会记录错误并暂停该实例的托管 Tick。修复后，成功应用方法更新或替换 DLL 会重新启用仍有 Tick 实现的脚本，无需重新生成 Actor。未发生变化、编译失败或换版被拒绝时，暂停状态保持不变。

[ActorScript<TState>](Managed/Contracts/ActorScript.cs) 将跨版本数据保存在 `State`。使用共享程序集中的无托管引用值类型，比如 [ScanScriptState](Managed/Contracts/ScanScriptState.cs)。普通脚本字段会随实例替换而重置。[ActorScripts](Managed/Host/ActorScripts.cs) 以 Actor 句柄和原生组件编号区分实例，先在候选 DLL 中恢复所有活动脚本，再切换界面。缺失类型或状态不兼容会拒绝补丁。请避免在换版回调中产生不可回滚的外部副作用。

[UOrbitWorldSubsystem](Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitWorldSubsystem.h) 在世界开始运行时启动 [GameEntry](Managed/Game/GameEntry.cs)。C# 创建的 Actor 在引擎初始化回调中预登记，UE 创建的 Actor 由内部组件发起登记。关闭 UI 只解除面板绑定，世界结束时才释放世界会话。桥接层只负责销毁自己创建的 Actor，UE 创建的 Actor 仍由 UE 管理。

## 如何自动生成

1. [OrbitPanel.h](Source/Orbit/OrbitPanel.h) 用 `UPROPERTY(meta=(OrbitBind))` 选择要导出的控件。[OrbitLayout.cpp](Source/Orbit/OrbitLayout.cpp) 以同名 FName 创建实际 UMG 实例。新增已支持类型的控件时，两处名字、类型要匹配。
2. [UHT 扩展](Tools/UhtExport/OrbitExport.cs) 运行于 UE 5.9 自带的 .NET 10 构建工具。它从 UHT 读取项目字段、UMG 公开方法、属性访问器和无参事件，写入 `Intermediate/Bindings/surface.json`。例如进度条 GetPercent 从属性访问器获得。
3. [Api.json](Tools/Generator/Api.json) 指定 13 个 UMG 方法和 42 个必选的 Actor、组件方法。`$auto` 按 UE 声明类启用自动选择。只有公开的原生实例方法进入候选集，自动绑定还需满足蓝图可调用、原生函数可见、可转换且没有名称冲突等条件。[WorldPlanner](Tools/Generator/WorldPlanner.cs) 先按清单顺序分配必选方法，再按继承深度、类名和方法名排序自动项，先处理基类。必选项缺失、歧义或无法适配会使生成失败。自动项遇到这些限制会写入跳过原因。
4. [生成器](Tools/Generator/Program.cs) 输出 [C# 代理](Managed/Bindings/OrbitBindings.g.cs) 和 [C++ 函数表](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl)。两端校验同一份接口指纹。生成物随项目保留，不要手改。
5. [OrbitBridge](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitBridge.cpp) 按名字查找控件并保存弱引用。C# 仅拿到带挂载代数的句柄，读写通过 [WidgetHandle](Managed/Bindings/WidgetHandle.cs) 的 Cdecl 函数指针进入原生访问器。按钮走常驻 UObject，再由当前面板分发 C# 事件。

### 直接用 C# 调用引擎组件

自动发现模式下，部分没有直接调用包装的组件方法会使用和蓝图代理相同的反射路径。例如外部插件的 `FString Relay(const FString& Message, UPARAM(ref) int32& Step, TArray<int32>& Values)` 可以写成 `string result = relay.Relay("测试", ref step, out var values);`。生成报告可搜索“共享反射调用”。详见[类型支持和 PowerShift 验收](Docs/PowerShift/Interop.md)。

独立项目从 UE 5.9 Win64 Shipping 目标的 UHT 清单自动发现运行时组件、Actor 和 UObject 的可绑定成员，包括项目模块和已启用的插件。首次运行 `prepare` 后，编辑器和 IDE 就能看到已生成的类型、方法和属性。后续在方法体里换用其他已生成的成员可以直接热更，无需维护 API 清单。

没有 `Managed/Api.json` 时，生成器还会按模块生成 `Orbit.Bindings.Native.<模块名>` 下的强类型代理。已有 Actor 引用 `actor` 可以用 `new Orbit.Bindings.Native.Engine.AActorProxy(actor).K2_GetActorLocation()` 读取位置。类路径必须对应已加载的原生类型。代理通过反射检查对象、签名和属性写入权限，适合接入已有项目和插件。高频调用优先用已有直接绑定。

`out/Bindings/coverage.json` 的 `modules` 按模块统计绑定入口。自动扫描项目还可以打开 `out/Bindings/inventory.html`，按 UHT 声明查看类、方法、字段、事件、结构体和枚举，查找仅可重写的函数和跳过原因。[公开运行时成员覆盖率](Docs/PowerShift/Runtime.md) · [统计口径和验收结果](Docs/PowerShift/Interop.md)。原生模块新增声明后重新运行 `prepare`。显式维护清单的项目保留原生成范围。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass]
public sealed partial class ARunnerCharacter : ACharacter
{
    [DefaultComponent]
    public USpringArmComponent CameraArm { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(CameraArm))]
    public UCameraComponent ViewCamera { get; private set; } = null!;

    public override void BeginPlay()
    {
        GetCapsuleComponent().SetCapsuleSize(40, 90);
        CameraArm.TargetArmLength = 300;
        CameraArm.bUsePawnControlRotation = true;

        var movement = GetCharacterMovement();
        movement.MaxAcceleration = 3000;
        movement.BrakingDecelerationWalking = 2400;
    }

    public void StopNow() => GetCharacterMovement().StopMovementImmediately();
}
```

- **类型和方法**　UHT 读取公开的运行时组件和继承关系。可调用的方法还要满足蓝图可见、原生导出、参数转换和生命周期等要求。角色自带的胶囊体、骨骼网格和移动组件可直接获取。
- **属性**　支持公开、蓝图可见的普通 `bool`、`int32`、`float` 和 `double` 字段。保留原始名称及布尔字段的 `b` 前缀。只读字段仅生成 getter。写入时检查浮点值及 UE 的 `ClampMin`、`ClampMax`。网络复制、编辑器专用或带专用访问器的字段不会自动绑定。
- **跨模块组件**　组件及其父类需位于 Public 或 Classes 头文件，并声明模块 API 或 MinimalAPI。`Engine` 以外的模块按 `/Script/模块.类型` 解析，支持按类型查询、继承和标量属性读写。由 UE 负责加载所属模块，OrbitBridge 无需依赖游戏模块。可运行 `./Tools/Tests/Test-ModuleBindings.ps1 -Destination ./out/ModuleLab` 在新工程中验证跨模块组件与 PIE 热更。
- **跨模块方法**　公开且蓝图可调用的原生实例方法通过 `ProcessEvent` 调用。支持标量、名称、向量和部分常用结构体等签名，例如 `GetComponent<UWidgetComponent>()?.SetManuallyRedraw(true)`。调用时检查参数类型、方向和返回值。RPC、潜在挂起的调用、需要世界上下文的函数及尚未适配的引用和容器参数都会跳过。原有 Engine 组件继续使用直接调用。
- **项目蓝图函数库**　自动扫描项目和项目插件的 `GameRuntime` 模块，在公开头文件中查找 `UBlueprintFunctionLibrary` 派生类。符合上述参数约束的公开静态蓝图函数生成同名 C# 静态方法。第一个参数传入当前 `ActorWorld`，用于检查游戏线程和世界生命周期。测试插件里的 `Offset(int32 Value, int32 Delta)` 可直接写成 `UProbeMathLibrary.Offset(World, 10, 5)`。声明了 `WorldContext` 的原生函数和引擎自带的函数库暂不导出。
- **创建**　`[DefaultComponent]` 和 Engine 的 `AddComponent<T>()` 使用[可创建组件清单](Tools/Generator/ComponentCatalog.cs)。外部模块中显式声明 `BlueprintSpawnableComponent`、非抽象且没有特殊外部对象要求的组件可用 `AddComponent<T>()` 动态创建，暂不支持 `[DefaultComponent]`。
- **检查覆盖范围**　打开项目的 `out/Bindings/index.html`，先选择 UE 模块，再选择其中的声明类，查看 C# 签名和跳过原因。搜索 `UPROPERTY` 查看属性读写权限，搜索 `函数库` 查看静态方法。列表只统计有候选成员的模块。[独立回归](Tools/Tests/Test-WorldQueries.ps1) 覆盖了组件查询、创建、属性读写和两轮热更。

已有 `Managed/Api.json` 的项目继续使用原清单。要切换为自动发现，将该文件移到项目外备份，关闭编辑器后运行 `./unreal-net.ps1 prepare <游戏目录>`。发布 Shipping 包时重新运行 `build`。升级引擎、增加原生类或改变引擎绑定范围时也需要重新构建。

### 批量生成场景和文字标牌

在独立项目的 `Managed` 目录添加一个 C# Actor。下例用同一个立方体网格摆放一排路标，并给它们添加一块文字标牌。首次添加类和默认组件后点「编译 C#」，创建派生蓝图并将其拖入关卡。Shipping 包需要包含示例网格，可以在项目的 `DefaultGame.ini` 的 `[/Script/UnrealEd.ProjectPackagingSettings]` 下添加 `+DirectoriesToAlwaysCook=(Path="/Engine/BasicShapes")`。

```csharp
using Orbit.Bindings;
using Orbit.Contracts;

[UClass]
public sealed partial class AGuidePosts : AActor
{
    [DefaultComponent]
    public UInstancedStaticMeshComponent Posts { get; private set; } = null!;

    [DefaultComponent]
    public UTextRenderComponent Sign { get; private set; } = null!;

    public override void BeginPlay()
    {
        Posts.SetStaticMesh(World.Load<UStaticMesh>("/Engine/BasicShapes/Cube"));
        Posts.AddComponentTag("Scene.Posts");
        var transforms = new FTransform[12];
        for (int i = 0; i < transforms.Length; ++i)
        {
            transforms[i] = new FTransform(new FVector(0, i * 120, 50),
                FQuat.Identity, new FVector(0.12, 0.12, 1));
        }
        Posts.AddInstances(transforms, shouldReturnIndices: false);
        Sign.SetRelativeLocation(new FVector(0, 0, 150));
        Sign.SetText("EXIT 03");
        Sign.SetWorldSize(32);
        Sign.SetTextRenderColor(new FColor(255, 180, 64));
    }
}
```

- `UInstancedStaticMeshComponent`、`UHierarchicalInstancedStaticMeshComponent` 和 `UTextRenderComponent` 可声明为默认组件，也可用 `AddComponent<T>()` 动态创建。组件标签用 `AddComponentTag`、`RemoveComponentTag` 修改，返回值表示是否发生变化。可通过 `FindComponentByTag<T>` 找回实例。
- `AddInstance`、`AddInstances`、`GetInstanceTransform` 和更新方法默认使用组件本地坐标。传入 `worldSpace: true` 切换到世界坐标。`GetInstancesOverlappingSphere` 和 `GetInstancesOverlappingBox` 默认使用世界坐标，返回相交实例的索引。
- 用 `BatchUpdateInstancesTransforms` 写入连续的一组变换，用 `BatchUpdateInstancesTransform` 给若干实例写入同一个变换。最后一次更新传 `markRenderStateDirty: true` 刷新显示。批量数组和查询结果上限为 65,536 项。删除后索引可能变化。`RemoveInstances` 遇到重复或越界索引时返回 `false`，整批保留。
- `SetText` 接受普通字符串，字形显示取决于组件字体。`FColor` 使用 RGBA 字节顺序，线性颜色可用 `ToFColor(sRGB: true)` 转换。已有项目升级此次 SDK 后请重新运行 `prepare` 或 `build`。

### 查看哪些引擎方法可以直接调用

运行 `./Generate.ps1` 后，执行 `Invoke-Item ./out/Bindings/index.html` 打开本地报告，或读取 `out/Bindings/coverage.json`。可以搜索 UE 名称、C# 声明、类型或跳过原因。例如搜索 `K2_SetRelativeTransform` 可看到去掉 `K2_` 前缀的业务方法。表中的槽位从世界函数表开头计数，前 58 个入口用于对象登记、创建、脚本交互、玩家控制、角色移动、场景查询和重叠订阅等固定操作。组件标签写入使用反射成员之后的一个独立入口。

| Orbit 示例 · UE 5.9 声明类 | 扫描 | 必选 | 自动 | 跳过 |
|---|---:|---:|---:|---:|
| `AActor` | 128 | 29 | 72 | 27 |
| `UActorComponent` | 26 | 0 | 21 | 5 |
| `USceneComponent` | 55 | 13 | 39 | 3 |
| `UPrimitiveComponent` | 159 | 0 | 146 | 13 |
| `UStaticMeshComponent` | 12 | 0 | 11 | 1 |
| `UMaterialInstanceDynamic` | 26 | 0 | 10 | 16 |
| `UBoxComponent` | 3 | 0 | 3 | 0 |
| `UCameraComponent` | 25 | 0 | 21 | 4 |
| `UPhysicsHandleComponent` | 13 | 0 | 13 | 0 |
| 合计 | 447 | 42 | 336 | 69 |

统计只覆盖上述九类被 UHT 导出的候选方法。跳过的 69 项中，35 项缺少类型转换，26 项未向蓝图公开调用，5 项已弃用，另有 3 项由注册表或手写代理处理。例如 `GetComponentsByInterface` 需要 `TSubclassOf<UInterface>`，`GetCameraView` 需要 `FMinimalViewInfo` 转换。UMG 的 13 个控件、13 个方法和 5 种事件单独计数。

`UActorComponent` 的 21 个生成方法由场景组件和非场景组件共享。查询到网格时可以直接用 C# 类型匹配，从父节点或按名字查到的同一组件会复用仍存活的代理。

```csharp
if (target.FindSceneComponent("SignalMesh") is UStaticMeshComponent mesh)
{
    var pose = mesh.GetRelativeTransform();
    mesh.SetRelativeTransform(pose with { Scale3D = new FVector(1.5, 1.5, 1.5) });
    string profile = mesh.GetCollisionProfileName();
    int materials = mesh.GetNumMaterials();
}
```

[FTransform](Managed/Bindings/FTransform.cs) 按位置、XYZW 四元数、缩放传递 10 个 double。无旋转用 `FQuat.Identity`，默认的全零四元数会被拒绝。移动时省略 `out FHitResult` 沿用原有行为，传入时请求 UE 执行 Sweep。UE 对纯旋转的扫掠有限制。调用 `GetActorBounds` 等方法时可直接使用 `out`。

[扫描业务](Managed/Game/ScanScreen.cs) 在两个版本中都调用自动生成的 `SetRelativeTransform`。[实包检查](Managed/Host/AutomaticBindingProbe.cs) 抽测 22 个自动方法，覆盖大坐标、视点、包围盒、网格层级、材质数量和碰撞配置。生成测试覆盖全部 378 个方法的双端槽位。生成器重排 UHT 输入后，双端代码、UIKit 表和报告须保持逐字节一致。

### 游戏线程与异步等待

可在 `AActor` 的 `BeginPlay` 或 `OnReload` 中启动异步方法。挂在蓝图上的脚本把示例里的 `World` 换成 `Owner.World`。UE 在每次世界 Tick 结束时处理回调，关闭 UMG 面板不会停止它。

```csharp
private async Task MoveLaterAsync()
{
    try
    {
        await World.NextFrameAsync();
        var start = GetActorLocation();
        await World.DelayAsync(0.25);
        if (IsValid())
        {
            SetActorLocation(new FVector(start.X + 100, start.Y, start.Z));
        }
    }
    catch (OperationCanceledException)
    {
        return;
    }
}
```

| [ActorWorld 接口](Managed/Bindings/WorldTime.cs) | 何时继续执行 |
|---|---|
| `NextFrameAsync(token)` | UE 的 `GFrameCounter` 大于提交时的值。可通过 `FrameNumber` 读回 |
| `DelayAsync(seconds, token)` | 等到 `GameTimeSeconds` 达到目标，跟随世界暂停与时间缩放。传 0 等下一帧 |
| `SwitchToGameThreadAsync(token)` | 已在游戏线程时立即完成，工作线程发起时由世界 Tick 接手 |

令牌可省略。每个返回值都是 `ValueTask`，直接 `await` 一次。成功切回前不要从后台访问 UE。比如先在游戏线程读取坐标，后台只处理复制的数值。

```csharp
var world = World;
var start = GetActorLocation();
var destination = await Task.Run(() => new FVector(start.X + 100, start.Y, start.Z), LifetimeToken);
await world.SwitchToGameThreadAsync();
if (IsValid()) SetActorLocation(destination);
```

从行为回调启动的等待会继承该脚本的生命周期。脚本退出、被替换或候选恢复失败时会取消 `LifetimeToken`，世界也会释放该版本的等待。传入自己的令牌可提前取消。面板关闭时由业务在 `Dispose` 中取消面板令牌。独立的后台运算仍需自己监听取消，长时间持有旧 DLL 对象会推迟卸载。

`SwitchToGameThreadAsync` 需要保留来自 UE 回调的 .NET 执行上下文。工作线程迟于换版才请求切回时，旧版本会收到取消，取消异常可能在工作线程抛出。取消分支不要写 UE 对象。实包记录见 `world-time.csv`、`world-cancellations.csv` 和扫描报告中的 `LateWorkers`。

### 用 await 加载资源

在 `AActor` 中用 `World`，挂在蓝图上的脚本用 `Owner.World`，面板用 `view.World`。下面的方法可以放进 `AActor` 子类。

```csharp
private async Task ChangeMeshAsync(CancellationToken token)
{
    var model = await World.LoadAsync<UStaticMesh>("/Engine/BasicShapes/Cube", token);
    if (IsValid() && FindSceneComponent("SignalMesh") is UStaticMeshComponent mesh)
    {
        mesh.SetStaticMesh(model);
    }
}
```

[LoadAsync<T>](Managed/Bindings/AssetLoading.cs) 返回 `ValueTask<T>`，支持的类型、路径和错误与 `Load<T>` 一致。请在游戏线程发起并直接 `await` 一次。UE 通过 `FStreamableManager.RequestAsyncLoad` 加载，世界在 Tick 结束时检查请求。即使缓存命中，成功结果也会等到检查时交付。业务代码可以在恢复执行后立即访问 UE。其他异步 API 的线程调度仍由各自的实现决定。

原生加载句柄保留到这次续体返回。请在下一次 `await` 之前将资源赋给组件或材质，单独保存 C# 代理无法阻止 UE 回收。等待期间目标可能被重建，写入前应重新获取或验证目标。[扫描示例](Managed/Game/ScanScreen.cs) 在 V2 中异步加载条纹贴图，网格和基础材质继续同步加载。

| 发生什么 | 等待中的请求如何结束 |
|---|---|
| 面板关闭或 Actor 销毁 | 面板在 `Dispose` 中取消自己的令牌。脚本的生命周期令牌随 `EndPlay` 自动取消。下次检查时抛出 `OperationCanceledException` |
| 补丁接管成功 | 保留新版本请求，在卸载旧 DLL 前取消旧版本请求 |
| 候选脚本恢复失败 | 取消候选请求，原版本的请求继续执行 |
| 世界退出 | 在拆除世界句柄前取消全部请求，释放 UE 加载句柄 |

换版和世界退出时，取消处理在游戏线程同步执行。取消分支只做清理，避免再次发起加载或写旧界面。取消会结束本次等待并释放句柄，共享同一资源的其他请求可以继续。当前接口适用于已烘焙的资源，蓝图类仍用 `LoadActorClass` 同步获取。

`./Verify.ps1` 的报告可回看每次换版的原版本与候选请求。原始记录见 `async-assets.csv`，其中 `Stopped` 行记录原生请求表剩余数量。`./Verify-Monster.ps1` 在关闭面板的两次换版中，从 5 个 Actor 分别连续等待模型与贴图，结果见 `monster-assets.csv`。

### 从 C# 读写网格材质

[ScanScreen.ApplyAppearance](Managed/Game/ScanScreen.cs) 在 V2 首次刷新时把模型改为立方体并创建动态材质。`LoadPatternAsync` 等 UE 加载好贴图后，将当前材质的 `Pattern` 换成 `T_SignalB`。后续扫描会修改同一实例的 `Color` 参数，绿色通道随进度变化。切回 V1 后，网格恢复在 [ScanState](Managed/Contracts/IScanScreen.cs) 中记录的基准材质 `M_Signal`，使用其默认纹理 `T_SignalA`。以下片段演示相同资源的同步用法。

```csharp
if (target.FindSceneComponent("SignalMesh") is UStaticMeshComponent mesh)
{
    string[] slots = mesh.GetMaterialSlotNames();
    ECollisionEnabled collision = mesh.GetCollisionEnabled();
    var model = world.Load<UStaticMesh>("/Engine/BasicShapes/Cube");
    var parent = world.Load<UMaterial>("/Game/Orbit/Signals/M_Signal");
    var texture = world.Load<UTexture2D>("/Game/Orbit/Signals/T_SignalB");
    mesh.SetStaticMesh(model);
    var active = mesh.CreateDynamicMaterialInstance(0, parent, "");
    if (active != null)
    {
        active.SetVectorParameterValue("Color", new FLinearColor(0.5f, 0.24f, 1f));
        active.SetTextureParameterValue("Pattern", texture);
        FLinearColor value = active.GetVectorParameterValue("Color");
        UTexture? pattern = active.GetTextureParameterValue("Pattern");
        UStaticMesh? current = mesh.GetStaticMesh();
    }
}
```

- [UObject 代理](Managed/Bindings/UObject.cs) 覆盖关卡、静态网格、纹理、材质、动态材质和物理材质。`GetMaterial` 可以返回 `UMaterialInstanceDynamic`，空对象读为 `null`。同一世界中同一原生对象复用仍存活的代理。托管引用不会阻止 UE 回收对象，跨世界或失效句柄不能继续传给 UE。
- [ActorWorld.Load<T>](Managed/Bindings/ActorWorld.cs) 在游戏线程同步加载已烘焙的 `UStaticMesh`、`UMaterial`、`UMaterialInterface`、`UTexture`、`UTexture2D`、`USoundBase`、`UPhysicalMaterial`、`UDataAsset`、`UPrimaryDataAsset` 和 `UDataTable`。可用包名或同名完整路径，例如 `/Game/Orbit/Signals/T_SignalB` 和 `/Game/Orbit/Signals/T_SignalB.T_SignalB`。`LoadMaterial` 仍可使用。错误路径格式抛出 `ArgumentException`，缺失或类型不匹配抛出 `TypeLoadException`，不支持的代理类型抛出 `NotSupportedException`。
- 没有专用代理的普通资产可用 `await World.LoadAsync<UObject>("/Game/UI/MenuFont")` 或 `World.Load<UObject>(path)`。通过 `GetClassPath()` 查询实际 UE 类型，`GetPathName()` 读取对象完整路径。同一对象通过基类和具体类型加载时复用存活的代理。通用加载拒绝地图、关卡、Actor、组件、类和包。项目声明的 [C# 数据资产和表行](#从数据资产查找表行)可直接读取。
- [资源探针](Managed/Host/AssetProbe.cs) 在原生目标点上添加网格组件，设置模型、材质和两张纹理，读回后清空模型。结果在 `asset-loads.txt`。`GetStaticMesh()` 通过 UE 属性的 C++ getter 适配，计入固定入口。
- [示例资产](Content/Orbit/Signals) 已随仓库提供。[打包设置](Config/DefaultGame.ini) 包含静态网格和演示材质目录。需要重建时在 Windows 运行 `./Tools/Assets/New-SignalAssets.ps1 -Replace`，再重新烘焙。切换 DLL 只能选用客户端已有的资产。
- [数组](Managed/Bindings/WorldArrays.cs) 支持 Actor、场景组件、图元组件的对象数组和名称数组返回。独立的 `out` 数组直接映射为返回值。每次返回快照，栈缓冲不足时至多重取一次，最多 65,536 个句柄或含长度前缀的 UTF-16 单元。自定义图元数据支持有限的 `float[]`，超出 UE 容量时整次拒绝。
- [枚举表](Tools/Generator/EnumCatalog.cs) 由 UHT 读取，当前为实际绑定方法生成 17 个枚举。公开成员的名称和值参与接口指纹。C# 和 C++ 按允许的实际数值校验输入，包括非连续值。隐藏值只保留返回的原数值。位标志和 UHT 无法确定数值的枚举暂不导出。

[实包探针](Managed/Host/TypedBindingProbe.cs) 用 65 个 Actor 验证数组扩容和引用顺序，用碰撞通道及 Tick 组验证枚举。执行 `./Verify.ps1` 后打开本轮的 `report.html`，可以点击 6 次换版的材质读数回看对应截图。[雷达预览](Source/Orbit/OrbitPreview.cpp) 用场景捕获显示网格本身。目标首次可见、模型或材质实例更换、变换改变、动态材质的 `Pattern` 或 `Color` 更新都会触发重绘。`frames.csv` 的 `MeshPath`、`BaseMaterial`、`Pattern` 和 `IsDynamic` 来自 C++ 独立读取。

在第 14 步和第 15 步之间，实包探针固定相机、模型及材质实例，单独替换 `Pattern`，再单独改变 `Color`，截图后恢复参数。验证脚本对比雷达中心 96 × 96 像素。`pattern-only.png`、`tint-only.png` 是额外的静止画面检查，不计入 30 步操作。

## 构建和复验

本机使用 UE 5.9、VS 2026 的 MSVC 14.44、Windows SDK 10.0.26100、.NET SDK 11.0.100 x64。可用 `./Tools/CLI/DefaultEngine.ps1` 查看默认路径，用 `-Engine` 指定其他安装位置。普通启动进入引擎自带的 Entry，怪物测试进入 MonsterLab。

| 命令 | 用途 |
|---|---|
| `./Build.ps1` | 重新导出、生成、构建、打包、自动验证，然后把验证通过的 V2 附到演示目录 |
| `./Generate.ps1` | 从 C# 导出 Actor 和脚本组件，扫描 UHT，生成双端绑定 |
| `./Verify-Monster.ps1` | 验证无 UI 换版、复杂函数调用、实时属性、掉落多播、蓝图覆盖、父调用、重建 UI 和单独销毁 |
| `./Verify-Monster.ps1 -TestCallFailure` | 验证嵌套回调失败时的参数保护，报告目录见 `out/CallFailureRun.path` |
| `./Tools/Tests/Test-TickReload.ps1 -Project ../CropoutManaged` | 在已编译的 CropoutManaged 同名副本中运行 Win64 编辑器游戏进程，故意触发一次 Tick 异常。检查拒绝补丁、应用 V2、恢复 V1 后的逐实例 Tick 状态和旧 DLL 回收。日志保留在 `out/TickReload-*/Tick.log`。 |
| `dotnet build UnrealBindings.slnx -c Release` | 编译 C# 解决方案，默认使用已生成的绑定 |
| `./Tools/Tests/Test-SdkCompatibility.ps1` | Windows 上无需安装 UE。重复打包并比较源码 SDK，核对文件、引擎配置、.NET 11、C# 和 C++ 调用表，执行宿主、方法更新、分包下载与导出测试。GitHub Actions 的 Managed SDK 工作流在推送和 PR 时运行同一脚本。 |
| `./Test-Generator.ps1` | 先运行 `./Generate.ps1` 或 `./Build.ps1`。检查 Roslyn 诊断、脚本导出、枚举值和指纹、双端槽位、报告完整性、重排一致性、UIKit 表隔离和错误签名 |
| `./Build.ps1 -SkipTest` | 生成、打包并附带 V2，跳过扫描和怪物的自动运行测试 |
| `./Build.ps1 -SkipUE` | 复用已有的 Shipping 包，仍执行 UHT 和代码生成。检查原生绑定、生成的脚本头文件和 EXE 哈希后，更新托管端并复验。改动原生实现或资产时请完整构建 |
| `./Verify.ps1` | 隔离一份现有包重新验证，默认不更新演示目录 |
| `./Verify.ps1 -TestSchemaMismatch` | 第 28 步仅移除 QueryHeight 的导出标记，验证拒绝不兼容 DLL、旧版状态延续和回收。报告目录见 `out/SchemaRun.path` |
| `./Report.ps1` | 重新生成最近一次通过的交互式报告 |

### 编辑器验证

在编辑器内运行游戏时，[Windows 宿主](Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitHost.cpp) 也从 `out/Package/Windows/Orbit/Binaries/Win64/` 读取 `DotNet` 和 `Managed`。第一次运行前先执行 `./Build.ps1` 或 `./Build.ps1 -SkipTest`，以准备运行时和业务 DLL。

下面的命令可单独复验编辑器模块。在 PowerShell 中从项目根目录执行。

```powershell
$ue = & ./Tools/CLI/DefaultEngine.ps1
./Generate.ps1 -Engine $ue
& "$ue\Engine\Build\BatchFiles\Build.bat" OrbitEditor Win64 Development "-Project=$PWD\Orbit.uproject" -WaitMutex -NoHotReloadFromIDE
& "$ue\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\Orbit.uproject" -unattended -nop4 -nosound -NullRHI -nosplash "-ExecCmds=Automation RunTests Orbit.Editor." "-TestExit=Automation Test Queue Empty" -stdout
```

| `Orbit.Editor` 测试 | 检查内容 |
|---|---|
| `ActorReference` | Actor 默认值面板可选择本地场景组件，并排除非场景组件 |
| `ComponentReference` | Details 拖放接受同一蓝图的场景组件，拒绝跨蓝图同名组件和非场景组件 |
| `BlueprintNodes` | 在内存中连接、编译和执行含 `Charge` 的蓝图函数图，未连接宿主时返回 -1 |
| `CallFrame` | 函数参数、返回值、类型校验和错误状态 |
| `ScriptBuffer` | 五种类型的原生传输、短缓冲和无效输入 |

### Shipping 包验证

`out/LastRun.path` 指向最近一次常规扫描测试的 `out/Test-*/Evidence`。打开 `report.html` 可逐步查看 30 张截图、蓝图类、组件和脚本读数。验证脚本在隔离副本中从 V1 启动，通过真实的 Slate 命中测试、按下与抬起触发按钮。它先试损坏的 DLL，再在游戏运行中编译并投放 V2，同时核对进程号、7 个 UI 对象 ID、程序和资源哈希。UE 通过 `ProcessEvent` 调用生成的 UFUNCTION，核对 C# 返回值。

用 `unloads.csv` 查看 6 次切换后旧托管上下文的回收结果。用 `materials.csv` 和 `material-gc.txt` 核对材质读数和两次 UE 回收后旧代理失效的结果。这两种回收分别由 .NET 和 UE 管理。日常换版无需手动触发 GC。

脚本探针每步向主目标发送 `Charge(3)`。第 11 至 16 步同时向第二个由 UE 创建的目标发送事件。第 14 步两者从各自的 12 和 9 增加到 18 和 15。第 28 步临时编译缺少活动脚本的 V2，检查拒绝、卸载及 V1 继续工作。第 29 步再创建一个 UE 目标，最后验证解绑后它仍存活，预置网格和脚本仍在，动态盒体和相机已经清理。详见 `scripts.csv`、`external.csv` 和 `rejected.txt`。常规运行不自动投递这些探针事件。

[组件生命周期检查](Managed/Host/ComponentLifetimeProbe.cs) 在原生目标点创建五种组件，检查父子变换、不同 Actor 的 ID 隔离和逐个销毁。`native-components.txt` 记录销毁顺序。`frames.csv` 和 `external.csv` 包含主目标、UE 创建目标的注册状态、挂接关系、组件编号、盒体半尺寸和相机视野角。

UE 通过世界遍历单独核对场景，`actors.txt` 和 `components.txt` 记录托管代理校验。第 10 步由 C# 销毁，第 23 步先由 UE 主动销毁，再点击重置。第 25 步在 V2 创建立方体，第 27 步切回 V1 继续控制同一组件。`component-queries.csv` 记录启动、三次重置和六次换版的查询结果。实包测试在换版前给网格和脚本添加同一个测试标签，检查按类型分别命中一个，换版保留两者的句柄，重置后旧引用失效。报告中的组件表可以跳到相应步骤的截图。退出前先卸载面板，再显式停止世界会话，确认没有残留的受管目标。
