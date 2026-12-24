# 多玩法分包、后台下载与延后加载

**UE 5.9 · Win64 · .NET 11**

原有工程继续用 `Managed/<项目名>.csproj` 和 `Orbit.Game.dll`。有可选玩法时，这个入口负责大厅。`build` 同时生成基础客户端、可选玩法目录和一份随基础包发布的清单。玩家进入世界时只创建当前入口和它的私有脚本。安装文件可以晚于启动进程。

## 复现 PowerShift 验收

在源码仓库根目录用 PowerShell 7 运行。目标路径必须是新目录。测试从 `Samples/PowerShiftManaged` 拷贝源文件和资源，不会修改原工程。不要直接在用于开发的工程上运行测试。

```powershell
$game = Join-Path $PWD 'out/PlayModes'
./Tools/Tests/Gameplay/New-Project.ps1 -Destination $game
./unreal-net.ps1 build $game
./Tools/Tests/Gameplay/Test-Shipping.ps1 -Project $game -Visits 20
./Tools/Tests/Gameplay/Test-Shipping.ps1 -Project $game -Download
```

验收程序以单独的 `-UserDir` 运行 Shipping 游戏，使用真实渲染，分别验证本地安装和回环 HTTP 下载。它检查基础目录没有可选包文件，依次验证缺包留在大厅、练习玩法往返并跨世界共享计数、截断 DLL 或容器被拒绝、首次挂载 PowerShift、返回大厅与重新进入。最终跑原有 44 步关卡回放，检查复位和 8 个音效对象。通过后清理本次用户目录。失败时结果和截图在 `<测试工程>/out/Tests/<运行编号>/Saved`。`FeatureTest/log.txt` 记录 PID、地图和计数，`ShiftTest/Result.txt` 记录回放断言。音效对象有效不等于听感验收。

## 给现有工程增加玩法

```text
Managed/MyGame.csproj                    大厅入口，程序集名 Orbit.Game
Shared/Journey/Game.Shared.csproj       可选的公共项目
Features/PowerShift/Managed/Game.PowerShift.csproj
Features/PowerShift/Rules/PowerShift.Rules.csproj
Features/Practice/Managed/Game.Practice.csproj
Content/PowerShift/Calibration.umap
```

1. 为每个 `Features/<ID>/Managed` 准备一个 C# 工程。入口和私有库都可以沿用原项目的引用、分析器和目标框架，从该目录到绑定的相对路径是 `../../../Intermediate/UnrealNet/References`。设置各自唯一的程序集名。每个入口工程提供一个公开、非抽象、有无参构造函数的 `IGameEntry`。该版本的 `Version` 取 1，`BindingSchema` 返回 `ActorWorld.Schema`。
2. 玩法通过 `ProjectReference` 引用同一玩法目录中的私有库。把共用项目放到 `Shared/`，并让大厅和使用方都引用它。大厅不能引用可选玩法，玩法之间不能相互引用。共享库适合接口、值类型和跨世界业务逻辑，禁止声明 UE 脚本。World、Actor、委托等短期对象由所在会话释放。插件不规定业务代码如何获取共享服务。
3. 在每个入口工程声明目标地图。下面是 PowerShift 入口工程的相关片段。完整工程由 [New-Project.ps1](../Tools/Tests/Gameplay/New-Project.ps1) 生成。不需要手写 JSON。

```xml
<PropertyGroup>
  <AssemblyName>Game.PowerShift</AssemblyName>
  <OrbitMap>/Game/PowerShift/Calibration</OrbitMap>
  <OrbitGameMode>/Script/OrbitBridge.OrbitPlayerGameMode</OrbitGameMode>
  <OrbitChunk>1</OrbitChunk>
</PropertyGroup>
<ItemGroup>
  <ProjectReference Include="../Rules/PowerShift.Rules.csproj" />
  <ProjectReference Include="../../../Shared/Journey/Game.Shared.csproj" />
</ItemGroup>
```

`OrbitMap` 必填且全局唯一。大厅取 `Config/DefaultEngine.ini` 中的 `GameDefaultMap`。`OrbitGameMode` 可省略，提供时应指向已经编进基础包的 UE 原生类。示例把大厅默认角色留给引擎，在进入 PowerShift 时选择生成的游戏模式。当前仍只生成一套默认玩家角色和控制器。

`OrbitChunk` 可省略，省略时地图随基础包交付，只延后加载 DLL。指定 1 到 32767 的独占编号时，以入口地图所在的 `/Game` 一级子目录为分块单位。样例里整个 `/Game/PowerShift` 归分块 1，包括按字符串加载的音频。公共资产应另放，基础地图不能硬引用可选内容。构建临时向 Cook 配置追加地图和资源分块规则，结束后恢复配置，并用 UnrealPak 核对实际 IoStore 索引。只支持默认命名、未分卷的 Win64 容器。重新构建多玩法工程时，上一次 Windows 目录保留在 `out/Previous-<编号>`，便于检查旧产物。

## 安装与进入

- `out/Package/Windows` 是基础客户端。`Binaries/Win64/Managed/Orbit.Features.json` 记录本次构建编号、共享库、地图、程序集、容器、文件大小和 SHA-256。仅客户端随附的清单决定加载哪些文件。
- `out/Features/<BuildId>/<ID>/` 是对应玩法的交付目录。保留这个目录结构发布到 HTTPS 站点，也可以把完整目录放到游戏实际的 `Saved/Features/<BuildId>/<ID>/`。可通过 `world.GetSavedDirectory()` 获取 Saved 目录。
- 在游戏线程调用 `world.EnterFeature("PowerShift")`。文件缺失或哈希不符时抛错并留在原世界。校验通过后挂载容器、请求切图，目标世界重新校验加载的代码，按程序集绑定脚本。`world.ReturnToLobby()` 请求回大厅。切图请求返回不表示新世界已经就绪。
- 共享库按需载入常驻上下文，玩法入口和它的私有库使用同一个可回收上下文。离开世界时请求卸载，挂载的资源保留到进程退出。首次启动后不切换清单版本。重建基础包会产生新的构建编号。

## 编辑与限制

使用 `prepare` 编译编辑器支持。PIE 从编辑器输出加载玩法，使用工程源资产。修改当前玩法入口或私有库中的同步方法，保存后点「编译 C#」。一次可在同一程序集更新方法体、新增普通方法和辅助类，或安全地修改私有辅助方法的基本类型参数。若同时修改多个 DLL，整批拒绝。需要完整编译时停止播放再点「编译 C#」。共享库、原生声明发生变化时关闭编辑器重新 `prepare`。多玩法工程不使用 V1/V2 替换玩法。

## 在大厅后台下载

在游戏线程的有效回调中开始。进度按当前文件报告，包括续传前缀。进度回调可能运行在后台线程，其中不要访问 UE 对象。调用方负责处理网络错误和取消。

```csharp
async Task PlayAsync(ActorWorld world, CancellationToken cancellation)
{
    await world.DownloadFeatureAsync("PowerShift", new Uri("https://cdn.example.com/modes/"),
        cancellationToken: cancellation);
    await world.SwitchToGameThreadAsync();
    cancellation.ThrowIfCancellationRequested();
    world.EnterFeature("PowerShift");
}
```

客户端只下载随包清单指定的 `<BuildId>/<ID>/<文件>`。正式源使用 HTTPS，回环测试允许 HTTP。取消、网络中断或世界退出后，临时数据保存在同一构建目录的 `.<ID>.partial` 下。再次请求会尝试 HTTP Range 续传，服务器不支持时重新下载。所有文件的 SHA-256 通过后，才把整个临时目录改名为正式目录。已经安装的同版完整包会直接复用。已发布目录损坏时拒绝覆盖，请在退出游戏后修复该版本的目录。

`EnterFeature` 在游戏线程重新校验并挂载容器，大包的校验耗时仍需计入切换预算。编辑器和专服使用随包玩法，禁止下载覆盖。新构建有独立目录，不会自动复用旧构建文件。远端不能替换基础包清单或新增本地未声明的 DLL。

`-Download` 使用本地 HTTP，验证错误包、部分下载后取消、未完成时拒绝进入、分段续传、挂载、返回大厅后复用以及 44 步回放。
