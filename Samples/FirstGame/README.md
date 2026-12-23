# FirstGame · 第一个 C# Actor

从 [GameEntry.cs](Managed/GameEntry.cs) 看世界启动，从 [AFirstGameBeacon.cs](Managed/AFirstGameBeacon.cs) 看可热更的行为。项目使用 UE 自带的 Entry 地图，Beacon 没有可见网格，验证结果记录在文件中。

## 运行

需要 Windows x64、PowerShell 7.2+、.NET 11 x64 SDK、UE 5.7.4 和能编译 UE C++ 项目的 MSVC 工具链。打开 PowerShell，进入包含 `FirstGame.uproject` 的目录。把第一行改为 SDK 中脚本的实际位置。

```powershell
$net = 'D:\UnrealNet\unreal-net.ps1'
& $net prepare . -Open
```

首次准备后，可以直接打开 `FirstGame.uproject`。编辑器内打开 **工具 → C# · Unreal .NET**。停止播放时可以创建 C# Actor、打开项目和编译 C#。单人 PIE 播放时，修改 `Managed/AFirstGameBeacon.cs` 并保存，点「热更新 C#」加载本次改动，点「恢复 C# 原版」回到上次编译的 V1。大纲中选择 Beacon 查看位置与 `DistanceMoved`，或检查 `Binaries/UnrealNet/Win64/Beacon.csv`。

## 不重启编辑器添加属性

停止播放，在「创建 C# Actor…」中输入 `AMyPickup`，等编译完成后用「预览动态 C# Actor…」输入同名类。选中临时实例，把 `ActivationCount` 改为 37。在 `Managed/AMyPickup.cs` 的类体里加入下面的属性。

```csharp
[UProperty(12, BlueprintReadWrite = true)]
public partial int StackCount { get; set; }
```

保存并点「编译 C#」。预览实例应保留 37，新增属性为 12。播放、热更、回退后计数依次为 38、39、40。模板用 `await World.NextFrameAsync()` 在恢复结束后写入属性。也可以用 `world.SpawnActor<AMyPickup>(new FVector(100, 0, 0))` 从 C# 创建实例。错误信息在输出日志的 `LogUnrealNetEditor` 下。

动态更新支持 `int`、`float`、`bool` 反射属性。停止 PIE 后再改变属性。UE 可能重建实例，同名同类型字段保值，改类型或新增使用新默认值，删除或改名丢弃原值。复杂属性和类型删除需要重新生成原生声明，此时关闭编辑器，双击项目内的 `out/OpenEditor.lnk`。

## 把 C# Actor 保存到关卡

停止播放。已创建的临时预览只在非分区关卡中使用，不会保存。先记录需要的值并移除该类型的预览，也可以跳过预览直接从编译好的类创建蓝图。

1. 在 **工具 → C# · Unreal .NET → 创建 C# 派生蓝图…** 输入 `AMyPickup`。
2. 在内容浏览器中打开 `Content/UnrealNet/BP_MyPickup`。给子蓝图添加组件、蓝图变量，或覆盖继承的默认值，编译并保存。将子蓝图拖入关卡，设置实例值，保存地图。
3. 改动 C# 属性后点「编译 C#」，再保存子蓝图和关卡。重新打开工程检查实例值。播放中可以继续热更方法体。

请把 `Content/UnrealNet/Generated/CS_MyPickup.uasset` 和同名 `.json`、子蓝图、地图及 C# 源码一起提交。生成的父蓝图由工具维护，手写内容放到子蓝图中。首次安装新版插件需要重新运行一次 `prepare`。

## 新增蓝图函数和事件

在 `AMyPickup` 类中加入以下代码，停止 PIE 并点「编译 C#」。

```csharp
[UFunction]
public int Grant(int points)
{
    int result = AdjustReward(points);
    OnReward(result);
    return result;
}

[UFunction(BlueprintNativeEvent = true)]
public partial int AdjustReward(int points);

private int AdjustReward_Implementation(int points)
{
    return points * 2;
}

[UFunction(BlueprintImplementableEvent = true)]
public partial void OnReward(int amount);
```

在子蓝图中重写 `AdjustReward`，将父调用的结果加 5 再返回。在事件图中添加 `Event On Reward`，将 `Amount` 传给 `Set Activation Count`。从 `Event BeginPlay` 调用 `Grant(7)`，预期返回 19，计数也会变成 19。保存蓝图和地图。

动态函数和两种蓝图事件都支持 0 到 16 个参数。可以混用 `int`、`float`、`bool`、`string`、`FVector`、`AActor?`、`UObject?`、`int[]` 和标有 `[UEnum]` 的字节枚举，可以返回其中一种或 `void`。以下方法可以直接加入同一个 Actor。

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

停止 PIE，点「编译 C#」，在子蓝图里调用 `Collect`。将 `Count` 引用输入连接到蓝图整数变量，`Target` 和 `Return Value` 从输出引脚读取。以 `Count = 2`、`Enabled = true`、`Label = 宝箱`、`Scale = 1.5` 和零向量为例，原版会把变量改成 3，返回 `宝箱#3`，目标为 `(1.5, 0, 0)`。

可新增函数，已有函数的种类、参数顺序、引脚名称、方向和类型都要保持稳定。方法体可以在播放中热更。

### 让子蓝图接收 C# 的掉落通知

在 Actor 类外声明一个枚举。每个成员都要有唯一的字节值，包含 0，保留 255 给 UE。

```csharp
[UEnum]
public enum ELootTier : byte
{
    Common = 0,
    Rare = 7,
    Epic = 42
}
```

在同一个 `partial` Actor 类里加入这两个成员。

```csharp
[UDelegate]
public partial void LootSignal(AActor? source, UObject? asset, ELootTier tier, int[] items);

[UFunction]
public void AnnounceLoot()
{
    LootSignal(this, GetLevel(), ELootTier.Epic, [GameEntry.Revision, 7, 42]);
}
```

1. 停止播放，点「编译 C#」。在子蓝图的 `Event BeginPlay` 后连接 `Bind Event to Loot Signal`，从红色事件引脚创建自定义事件。
2. 在绑定节点后调用 `Announce Loot`。自定义事件会收到当前 Actor、关卡对象、`Epic` 和含三个整数的数组。可以用 `Switch on UE_ELootTier` 分支，或读取数组第一个元素确认当前版本。
3. 只在开始播放时绑定一次。C# 组件的 `BeginPlay` 早于子蓝图的绑定，直接在 C# 启动时广播需要等到下一帧。保存子蓝图和地图，并把 `Content/UnrealNet/Generated/Enums/UE_ELootTier.uasset` 与生成的父蓝图、JSON 一起加入版本管理。

`[UDelegate]` 声明的是动态多播委托，最多 8 个普通输入，无返回值，也没有 `ref/out`。普通函数中的 `int[]` 使用 UE 的 `TArray<int32>`，按值传递，需回写到调用方时请用 `ref` 或 `out`。对象代理只借用 UE 对象，跨帧使用前检查 `IsValid()`。

## 单独验证 Shipping

关闭编辑器，在同一个 PowerShell 中执行以下命令。

```powershell
& $net build .
& $net verify .
Get-Content .\out\Verify.json
```

UE 安装在其他位置时，给 `prepare`、`build` 或 `generate` 加上 `-Engine 'D:\Epic\UE_5.7'`。首次构建会编译原生插件、运行 UHT、生成双向绑定、烘焙并打包 Win64 Shipping，随后复制本地 .NET 11 运行时。只需生成绑定和 C# 编译引用时运行 `& $net generate .`，再打开 [FirstGame.csproj](Managed/FirstGame.csproj)。

## 改动一次行为

`verify` 会自动启动并关闭游戏，按模板原始步长检查三次移动。在修改示例后，可用下面的命令手动验证。

```powershell
& $net run .
# 现在编辑 Managed/AFirstGameBeacon.cs，把第二个步长从 25 改为 37，保存
& $net hotfix .
& $net hotfix . -Restore
Get-Content .\out\Package\Windows\FirstGame\Binaries\Win64\Beacon.csv -Tail 3
& $net stop .
```

每行依次记录进程号、回调、版本、Actor 标识、原生类、开始帧、结束帧、移动前后的 X 坐标和累计距离。默认坐标变化为 100 → 110 → 135 → 145。改成 37 后应为 100 → 110 → 147 → 157。第二次移动发生在 `OnReload` 后的下一帧，累计距离来自原生 `DistanceMoved` 属性。

## 写自己的游戏

- 保留一个实现 `IGameEntry` 的公开具体类，提供公开无参构造函数。`StartWorld` 在新世界中运行一次。替换 DLL 时，已挂载的脚本收到 `OnReload`，之后入口收到可选的 `OnWorldReload`。
- 常改 `Managed/` 下的业务代码。保持程序集名 `Orbit.Game` 和模板的 V1、V2 版本约定。补丁构建定义 `GAME_PATCH`，可以反复提交新版 V2。回退会重新加载包内 V1，场景状态继续保留。
- 静态类型或绑定范围变化后，编辑器运行 `prepare`，Shipping 运行 `build`。生成目录 `Plugins/OrbitBridge/`、`Binaries/`、`Intermediate/`、`out/` 由工具维护。项目自定义 API 列表放在 `Managed/Api.json`，可从 SDK 的 `Tools/Generator/Api.json` 起步。
- 当前命令只验证 Win64 本地开发。游戏目录需可写。`run` 和 `verify` 为子进程启用本地 DLL 加载，只使用可信代码。直接启动包默认关闭这个通道。
