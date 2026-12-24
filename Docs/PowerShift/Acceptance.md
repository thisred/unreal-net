# PowerShift 插件验收

以 UE 5.9 Win64 的 [PowerShiftManaged](../../Samples/PowerShiftManaged/) 为基准。每次升级插件先把示例的受版本控制文件复制到独立的 `out/…/PowerShiftManaged`，在该副本执行一次 `prepare`。同一轮可复用副本和编译缓存。各项测试增加的脚本和资产仅供测试，不能带入正式地图和发行包。运行前关闭该副本的编辑器。

## 一次运行整体验收

在源码仓库用 PowerShell 7、Git 和 .NET 11 执行。将 `$engine` 指向已安装的 UE 5.9 根目录。

```powershell
./Tools/Tests/Test-SdkCompatibility.ps1
./Tools/Tests/Run-PowerShiftAcceptance.ps1 -Engine $engine
```

第一条命令无需 UE，检查 SDK 可重复打包、文件清单、原生与托管调用表、独立编译以及方法、启动更新和多玩法测试。第二条命令从 Git 跟踪的示例输入创建一份副本，依次运行准备、原图蓝图和 PIE、方法增量、Shipping 打包以及 44 步热更回放。每阶段核对输入哈希，全部通过后仅清理本次创建的目录。失败时保留目录供定位。

`-Phase Inputs` 只验证复制、文件一致性和清理。可以用 `-Phase Editor` 或 `-Phase Shipping` 单跑一个阶段。复用已有干净副本时额外传 `-Project <out 下的 PowerShiftManaged 路径>`，编辑器验收还需在工程同级保留 `PowerShiftShared/TestRules.py`。脚本不会删除传入的工程。专服需要额外的测试控制器和 Server 目标，使用支持 Win64 Shipping Server 的引擎单跑以下命令。它会构建服务器和客户端，再执行断开和重连验收。

```powershell
./Tools/Tests/Run-PowerShiftAcceptance.ps1 -Engine $engine -Phase Dedicated
```

下面的分项检查用于开发时定位具体功能。多玩法使用另一套入口和分块设置，见[后台下载与挂载](../GameplayFeatures.md)。

## P0-1　Actor 默认值

```powershell
./Tools/Tests/Test-PowerShift.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-PowerShiftCook.ps1 -Project $game
```

第一个脚本在原生构建结束后新增 `ADefaultsProbe`。在同一个编辑器进程里编译两次，验证命名根、组件挂接、标签、Actor 和脚本组件的 Tick 分组，并保留子蓝图和关卡实例的独立设置。随后另启编辑器加载已保存的测试地图，检查文件哈希。可加 `-ReopenOnly` 重复验证第二段。

第二个脚本检查打包前的工厂选择，并用临时清单分别改动标签、根名、分组及整段默认值，确认过期资产被拒绝。它不执行 Cook 或启动实包。涉及 `APowerLab`、原关卡和整套回放的验收单独进行。

## P0-2　角色与相机

```powershell
./Tools/Tests/Test-ShiftPlayer.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-PowerShiftCook.ps1 -Project $game -Player
```

从示例的 `AShiftPlayer.cs` 提取角色和相机的原始声明，用新类测试首次注册，避免替换默认 Pawn。验证胶囊、视点、移动参数、控制器旋转、相机相对位置及后处理。再次编译把步速从 400 调到 520、视野从 90 调到 105，核对子蓝图和实例单独设置的步速及视野，保存并重开地图。打包前检查覆盖显式的零值、布尔值和缺少整段配置。

## P0-3　Actor 类选择器

```powershell
./Tools/Tests/Test-ShiftPicker.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-PowerShiftCook.ps1 -Project $game -Picker
```

把示例中的 `BP_Rules`、`BP_Lift` 和 `BP_Calibration` 选入动态 Actor 的三个类属性，分别测试父类约束和自由选择。在关卡实例覆盖、清空或继承选择后新增一个普通属性，重新编译并重开。检查变量 GUID、类属性标记、子类和实例上的选择，以及打包前对错误类型、名称和缺少声明的拒绝。

## P0-4　编辑器预览

```powershell
./Tools/Tests/Test-ShiftPreview.ps1 -Project $game -Engine $engine
```

新增预览工厂并生成派生蓝图。通过详情面板的属性通知路径修改灯光倍率，随后仅修改 C# 工厂方法体，检查两个实例的灯光、网格位置、预览组件数和正常组件的挂接。再故意让工厂抛错，确认活动 DLL、类型清单和预览文件保持原样，重开地图复核最后一次成功发布的结果。

## P0-5　动态类引用原生类

```powershell
./Tools/Tests/Test-ShiftReferences.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftReferences.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-PowerShiftCook.ps1 -Project $game -References
```

只在构建基线时加入带场景组件选择器的原生 Actor。构建后新增动态 Actor，直接引用和结构体内引用指向两个不同的原生实例。核对函数参数和返回值的真实 UE 类型，修改动态声明，保存并重开关卡。原生目标无需生成额外的蓝图。打包前校验会拒绝丢失、替换和跨两种注册方式重复声明的目标。

## P0-6　原地图和打包回放

让 `$game` 指向只含原示例输入的隔离副本。同级放置 `PowerShiftShared`，供 UE Python 执行原始规则检查。复用之前的工程时先移出本轮新增的测试源文件、测试蓝图及地图，保留编译缓存。下列命令在仓库根目录执行。

```powershell
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-PowerLab.ps1 -Project $game -Engine $engine
./unreal-net.ps1 build $game -Engine $engine
./Samples/PowerShiftShared/Test-Play.ps1 -Project $game -HotReload -Engine $engine
```

验收脚本核对 5 个 Actor 的声明、`Calibration` 地图和 3 个原蓝图。它临时改变 `APowerLab` 预览工厂并恢复，重开后再次检查预览和资产哈希，再分别在编辑器世界和 PIE 执行 `CheckFacility.py`，在 PIE 执行 `TestRules.py`。原关卡继续使用已保存的原生父类，编辑器不对用户资产执行自动换父类。

最后两条命令单独验证 Win64 Shipping。传入 `-Project` 后，回放的用户数据、截图和结果写入副本的 `out/Play-*/Saved/ShiftTest`。压力板压住箱子时执行 V1 → V2 → V1，要求进程正常退出、两次切换都成功且结果为 `PASS step=44`。

## P0-7　PIE 增量更新

```powershell
./Tools/Tests/Test-FeatureMethods.ps1
./Tools/Tests/Test-ShiftMethods.ps1 -Project $game -Engine $engine
```

先用两份真实程序集验证 Roslyn 增量更新和拒绝条件。之后在已准备的示例副本运行原地图，通过 `RestartChamber` 调用临时测试方法，依次插入普通方法、同文件和独立文件的辅助类，修改私有方法的参数和调用点。用私有计数器、缓存委托、Actor 和规则实例的身份验证连续性。故意产生编译错误或改变反射布局时，原有调用仍能返回上次成功的值。最终停止 PIE，恢复示例源码并重新编译。

## P1-1　常用值类型

```powershell
./Tools/Tests/Test-ShiftMath.ps1 -Project $game -Engine $engine
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftMath.ps1 -Project $game -Engine $engine -Prepared
```

第一次运行在已准备的 PowerShift 副本中动态增加 `AShiftMathProbe`，第二次让 UHT 编译同一份声明。两次都进入 PIE，验证旋转、变换和线性颜色的读写、数组、字典值、结构体嵌套与带 `ref/out` 的蓝图原生事件。另运行 UE 自动化测试 `UnrealNet.Editor.MathTypes` 检查字节顺序、截断数据及非法四元数。

```powershell
./Tools/Tests/Test-ShiftNames.ps1 -Project $game -Engine $engine
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftNames.ps1 -Project $game -Engine $engine -Prepared
```

在同一项目的原地图验证 `FName`、`FText` 和 `FGameplayTag`。核对名称后缀、文本命名空间和键、已注册标签、空值、嵌套结构体和容器，以及真实 UE 调用的参数和返回值。脚本只在隔离工程注册 `Orbit.Shift.Probe`。独立自动化用例为 `UnrealNet.Editor.NameTypes`。

## 强类型类引用

```powershell
./Tools/Tests/Test-ShiftClasses.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-ShiftClasses.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftClasses.ps1 -Project $game -Engine $engine -Prepared
```

动态测试在原地图创建新类，分别检查自引用和 `TSubclassOf<AActor>` 对已有 `BP_Lift` 的接收。第二次把约束收紧为地图所用的原生 `APowerGate`，再通过 UHT 核对 `BP_Lift`。两次都检查属性、参数、返回值、事件、`ref/out`、清空以及拒绝错误类 `BP_Rules` 后原值不变。

## 软对象和软类

```powershell
./Tools/Tests/Test-ShiftSoft.ps1 -Project $game -Engine $engine
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftSoft.ps1 -Project $game -Engine $engine -Prepared
```

在原地图使用 `BP_Lift` 的蓝图资产路径和生成类路径、尚未加载的引擎资产、未安装的可选玩法类，验证属性和蓝图事件的往返及空值。测试用 UE 的 `ResolveObject` 检查软引用读取前后资源仍未加载。

## 弱引用与垃圾回收

```powershell
./Tools/Tests/Test-ShiftWeak.ps1 -Project $game -Engine $engine
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftWeak.ps1 -Project $game -Engine $engine -Prepared
```

在 PIE 内用两个临时 Actor 测试 `FWeakObjectProperty`。销毁目标 Actor 并运行 UE GC 后，Actor、脚本、根组件及只通过弱引用持有的 UObject 都应失效。检查 C# 缓存、属性重新读取和写回 `default` 后的原生空值。

## 自定义 UE 接口

```powershell
./Tools/Tests/Test-ShiftInterfaces.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftInterfaces.ps1 -Project $game -Engine $engine -Prepared
```

由 UHT 生成 `UShiftPower` 和 `IShiftPower`。原地图 PIE 中走 `IShiftPower::Execute_Charge`，两个 C# 实现分别按一倍和三倍计算增量。检查 UE 的 `FInterfaceProperty`、实现对象和原生接口地址、读写切换及清空。

## 原生 UObject 基类

```powershell
./Tools/Tests/Test-ShiftBases.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftBases.ps1 -Project $game -Engine $engine -Prepared
```

在原地图创建 `USaveGame → UShiftSave → UShiftSaveChild` 对象，核对两级属性、父类方法的虚派发、蓝图参数和返回值，以及强引用在 UE GC 后的身份。测试只使用内存对象。

## 原生 Actor 基类

```powershell
./Tools/Tests/Test-ShiftActorBases.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftActorBases.ps1 -Project $game -Engine $engine -Prepared
```

在 PIE 生成基于 `AStaticMeshActor` 的两级脚本类型和基于 `ACameraActor` 的类型。检查原生根组件、附加组件挂接、标签、Tick、父类函数调用和相机视场角。

## 子系统作用域

```powershell
./Tools/Tests/Test-ShiftSubsystems.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftSubsystems.ps1 -Project $game -Engine $engine -Prepared
```

核对世界、游戏实例和首个本地玩家的原生子系统及其 Outer。反复获取、调用函数、执行 GC 和读写属性后使用同一代理。验证 `NewObject` 不能创建重复实例。退出 PIE 后在当前测试进程内检查三次停止回调，每个作用域一次。晚加入时的查询和代理回滚另有托管测试。

## 游戏框架

```powershell
./Tools/Tests/Test-ShiftFramework.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftFramework.ps1 -Project $game -Engine $engine -Prepared
```

仅测试进程选择 C# GameInstance，PIE 会话临时覆盖 GameMode，沿用原有角色和控制器。核对 C# 和 UE 查询到同一组游戏实例、游戏规则、游戏状态和玩家状态，测试跨帧读写、函数和类型选择。脚本检查工程配置、地图及三个蓝图未发生修改。

## UMG 绑定

```powershell
./Tools/Tests/Test-ShiftWidgets.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftWidgets.ps1 -Project $game -Engine $engine -Prepared
```

测试在内存中创建两个 Widget Blueprint，一个有可选图标，一个没有。用 C# 创建界面、加入视口、读写标题、按钮和进度条，再从 UE 端修改控件并读回，最后移除并释放引用。蓝图不落盘。

## 已有蓝图的 C# 代理

```powershell
./Tools/Tests/Test-ShiftProxies.ps1 -Project $game -Engine $engine
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftProxies.ps1 -Project $game -Engine $engine -Prepared
```

代理实际的 `BP_Calibration`、`BP_Rules` 和 `BP_Lift`。测试反射属性、别名、驱动升降台的方法以及内存 K2 蓝图定义的函数。错误类型、只读属性写入和错误签名必须失败。验证错误调用未改变升降台进度。

## 数据资产和数据表

```powershell
./Tools/Tests/Test-ShiftData.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftData.ps1 -Project $game -Engine $engine -Prepared
```

在原地图 PIE 中临时创建 `UPrimaryDataAsset` 子类资产和 `UDataTable`。核对按路径读取的实例、字段变化、行名、中文、大小写、缺失行，以及两个同布局行类型之间的错误读取保护。退出后验证测试资产可回收。

## 引擎、项目和运行时插件

```powershell
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -Engine $engine -Prepared
./Tools/Tests/Test-ShiftModules.ps1 -Project $game -Clean
```

在没有 `Managed/Api.json` 的验收副本中，临时加入两个游戏模块类和一个插件类，模拟已有的原生依赖。核对 UHT 模块统计、只读及被过滤的成员，在原图 PIE 通过生成的代理读位置、写属性并调用三个不同的同名函数。保留地图原有的脚本包重定向，验证按精确包名查找当前模块。`-Clean` 只删除内容未变的测试输入，下次测试前重新运行 `prepare`。

## 同进程双世界 PIE

```powershell
./Tools/Tests/Test-ShiftWorlds.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftWorlds.ps1 -Project $game -Engine $engine -Prepared
```

在原 Calibration 地图启动监听服与客户端，两轮各自创建、交错调用并销毁探针。要求一个编辑器进程、四个不同挂载号、八条开始和结束记录，验证静态字段、查找结果和计分互不串扰。保留自动化报告零警告检查，覆盖角色移动依赖的程序化地板网络引用。

## 动态网络声明和蓝图冷启动

```powershell
./Tools/Tests/Test-ShiftNet.ps1 -Project $game -Engine $engine
```

在已准备且未含该探针的副本中，首次加入带两个复制字段、通知函数和四个 RPC 的 C# Actor。用监听服和客户端验证初始状态、后续更新、客户端请求、服务端回复、多播和回执。检查生成的网络声明，保存蓝图后在新编辑器进程中用派生蓝图再跑一次。两轮均检查 UHT 头和原生 DLL 不变。可用 `-ReopenOnly` 重跑冷启动。

## 条件复制、组件与子对象

```powershell
./Tools/Tests/Test-ShiftReplication.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftReplication.ps1 -Project $game -Engine $engine -Prepared
```

在双世界中检查权威 Actor、默认组件和动态创建的 UObject 子对象。首次通知的旧值分别为 3、4、5，第二批为 13、14、15。检查 `OwnerOnly`、`SkipOwner`、`InitialOnly` 的客户端结果，确认子对象持续更新、从注册列表移除且客户端引用清空。

## 独立服务器连接和重连

```powershell
./Tools/Tests/Test-ShiftServer.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftServer.ps1 -Project $game -Engine $engine -Prepared
```

默认用 `UnrealEditor-Cmd` 运行独立 `-server` 进程，分别启动两个 `-game` 客户端。各进程有独立的用户目录，仅绑定回环地址。每次进入本地地图先验证零端口被拒绝，再通过控制器的 `ConnectToServer` 加入。每轮核对 Join、连接票号、RepNotify、双向 RPC、多播及双方退出记录。

1. 第一个客户端从原地图入服，双方完成回执后由客户端调用 `OpenLevel` 返回本地 Calibration。
2. 同一客户端进程再次加入。旧控制器必须先结束，新控制器必须收到新票据。服务端同一时刻只允许一个活跃会话。
3. 客户端退出且服务端完成第二次 EndPlay 后，另启一个进程连接同一个服务端，检查新进程也能完成全部交互。

使用仅包含 Editor 和 Game 目标的引擎时，可以单独验证 Win64 Shipping 客户端连接同一个 `UnrealEditor-Cmd -server` 进程。这个阶段会准备编辑器、打包客户端并启动两个真实游戏进程。默认在通过后清理临时工程。指定 `-Project` 复用副本时，只移除本次新增且内容未变的测试控制器源码。该阶段不验证 Shipping Server 的构建或部署。

```powershell
./Tools/Tests/Run-PowerShiftAcceptance.ps1 -Engine $engine -Phase ShippingClient
```

本轮使用 UE 5.9 Win64，Shipping 客户端在同一个进程中先后收到票据 75620、75720。换进程后收到 75820。三轮服务端与客户端回执分别为 113000、113100、122916，双方的 EndPlay 记录均一致。测试覆盖主动退回本地地图后重新加入、重启后入服。未模拟突然断网或验证超时后的自动恢复。当前安装版引擎缺少 Win64 Shipping Server 目标，独立专服实包仍待验证。

要验收独立二进制，使用支持 Win64 Server 的引擎，对同一个带探针的副本运行 `server` 和 `build`，在最后一条命令增加 `-ServerExe` 和 `-ClientExe`，传入各自 Binaries/Win64 下的实际进程路径。

## Shipping 启动更新

在验收副本中构建内置版本 1，再用相同绑定生成 `Revision` 为 2 和 4 的两份 DLL。测试仅在原包没有更新配置时运行。

```powershell
$bin = "$game/out/Package/Windows/PowerShiftManaged/Binaries/Win64"
./Tools/Tests/Test-ShiftStartup.ps1 -Project $game -Player "$bin/PowerShiftManaged-Win64-Shipping.exe" -Managed "$bin/Managed" -UpdatedGame $v2 -ThirdGame $v4
```

本地回环 HTTP 驱动九次冷启动，逐次读取游戏入口写出的实际版本。检查原包、安装、离线、错误签名、下载损坏、签名正确但 DLL 版本错误、更高版本、旧清单和本地缓存损坏。成功后清除测试密钥、隔离用户目录和未被外部改动的测试配置。

## 多入口和后台安装

同一份多入口 Shipping 包分别跑本地安装和后台 HTTP 测试。详见[多玩法验收](../GameplayFeatures.md)。两种方式共用同一个项目，独立的用户目录在通过后清理。大厅、练习和 PowerShift 各有入口，和单入口工程的默认地图、程序集归属、分块规则不同，需单独准备这份项目。

## 跨语言调用、容器和垃圾回收长测

```powershell
./Tools/Tests/Test-ShiftStress.ps1 -Project $game -SeedOnly
./unreal-net.ps1 prepare $game -Engine $engine
./Tools/Tests/Test-ShiftStress.ps1 -Project $game -Engine $engine -Prepared -Seconds 150 -Rounds 3
```

总时长由多轮 PIE 平分，默认 60 秒、3 轮。第一组经 UE 反射进入 C#，读写标量属性。第二组包含嵌套蓝图事件、`ref/out` 和数组、字典、集合的整值与元素操作。每轮重复触发 UE GC，检查临时 UObject 弱引用失效、挂载号、调用次数和最终状态。

测试目录中的 `Stress.json` 记录每轮调用耗时、游戏线程托管分配、GC 次数与托管堆快照。复合调用含多次跨语言操作。计时用于相同机器和工作负载之间的比较，单次堆快照不能证明不存在泄漏。

本轮 UE 5.9 Win64 的原图验收运行 150 秒、3 轮，通过 9,107,456 次标量调用、569,216 次复合调用和 78 次 UE GC。三轮均值范围分别为 1.933–2.306 和 7.519–9.074 微秒，游戏线程每次托管分配约 104 和 1,083 字节。第一轮与其他测试进程并行运行，这组结果用于功能回归和定位分配，未做独占机器基准或跨语言排名。

## 本轮 UE 5.9 Win64 回归记录

| 验收项 | 结果 |
| --- | --- |
| 原版 PowerShiftManaged | 重新准备后五个业务类型全部进入编辑器清单。Calibration、BP_Calibration、BP_Rules、BP_Lift、PIE 的 49 项规则检查和增量编译通过，受版本控制的输入哈希一致。 |
| 无额外测试模块的自动代理 | 88 个模块、815 个类、2,872 个方法、1,933 个属性。该数量随项目和启用插件变化。 |
| 单入口 Shipping | 加入联机接口后重跑 44 步用时 37.83 秒。箱子压住开关时同一 PID 内完成 V1 → V2 → V1，最终状态 0，13 张截图、8 个音效对象。 |
| 启动更新 | 9 次 Shipping 冷启动通过。实际运行版本依次为 1、2、2、2、2、2、4、4、2。 |
| 多入口 Shipping | 后台 HTTP 交付与本地安装分别用时 35.93、35.92 秒完成 44 步回放。下载测试覆盖损坏拒绝、中断、续传、首次挂载和返回后免下载。 |
| 网络与专服 | 双世界 PIE、动态 RPC、组件及子对象通过。独立编辑器专服与 Shipping 客户端完成同进程重连和新进程入服。安装版 UBT 拒绝编译 Server 目标，未验证独立 Shipping 专服二进制。 |
| SDK | Windows 本地兼容性测试通过。源码 ZIP 共 333 个文件，两次打包字节一致。 |

上述测试覆盖 Windows 客户端和编辑器。没有在这轮重跑 iOS，也没有验证外网 CDN、跨地域联机或商店交付。
