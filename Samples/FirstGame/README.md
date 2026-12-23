# FirstGame · 第一个 C# Actor

从 [GameEntry.cs](Managed/GameEntry.cs) 看世界启动，从 [AFirstGameBeacon.cs](Managed/AFirstGameBeacon.cs) 看可热更的行为。项目使用 UE 自带的 Entry 地图，Beacon 没有可见网格，验证结果记录在文件中。

## 运行

需要 Windows x64、PowerShell 7.2+、.NET 11 x64 SDK、UE 5.7.4 和能编译 UE C++ 项目的 MSVC 工具链。打开 PowerShell，进入包含 `FirstGame.uproject` 的目录。把第一行改为 SDK 中脚本的实际位置。

```powershell
$net = 'D:\UnrealNet\unreal-net.ps1'
& $net prepare . -Open
```

首次准备后，可以直接打开 `FirstGame.uproject`。编辑器内打开 **工具 → C# · Unreal .NET**。停止播放时可以创建 C# Actor、打开项目和编译 C#。单人 PIE 播放时，修改 `Managed/AFirstGameBeacon.cs` 并保存，点「热更新 C#」加载本次改动，点「恢复 C# 原版」回到上次编译的 V1。大纲中选择 Beacon 查看位置与 `DistanceMoved`，或检查 `Binaries/UnrealNet/Win64/Beacon.csv`。

新建一个 `AMyPickup` 后，关闭编辑器，双击项目内的 `out/OpenEditor.lnk` 重建并打开。UE 中按 `MyPickup` 查找类型，放入关卡后可观察 `ActivationCount` 在播放、热更、回退时依次变为 1、2、3。恢复时反射属性暂不可写，模板通过 `await World.NextFrameAsync()` 在下一帧写入。编译错误请在输出日志中搜 `LogUnrealNetEditor`。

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
- 改 UE 可见类型、属性、函数签名或绑定范围后，编辑器运行 `prepare`，Shipping 运行 `build`。生成目录 `Plugins/OrbitBridge/`、`Binaries/`、`Intermediate/`、`out/` 由工具维护。项目自定义 API 列表放在 `Managed/Api.json`，可从 SDK 的 `Tools/Generator/Api.json` 起步。
- 当前命令只验证 Win64 本地开发。游戏目录需可写。`run` 和 `verify` 为子进程启用本地 DLL 加载，只使用可信代码。直接启动包默认关闭这个通道。
