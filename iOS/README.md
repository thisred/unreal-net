# Orbit 在 iOS 上的运行方式

当前示例接口指纹以 [OrbitTable.inc](Probe/OrbitTable.inc) 和 [OrbitBindings.g.cs](../Managed/Bindings/OrbitBindings.g.cs) 为准。v9 在 Win64 上通过了生成器的 UIKit 函数表隔离测试。旧应用需要重新生成绑定并构建。以下模拟器记录对应旧版，尚未在 iOS 重跑 v9。两轮 UIKit 模拟器测试各完成 4 次换版，旧上下文全部回收，应用目录内 211 个文件的哈希保持不变。其中一轮使用了 Win64 实包测试生成的同一份 V2 业务 DLL，已核对 SHA-256。

| 目标 | 最近一次验证 |
|---|---|
| UIKit 模拟器应用 | ARM64 iPhone 15 Pro、iOS 17.5、CoreCLR 11.0.1，分别加载运行后构建的 V2 和 Win64 包的同一份 V2 DLL |
| UIKit 真机应用 | 使用 iPhoneOS 27.3 SDK 编译、链接和检查 arm64 产物，最低系统 17.0。未签名，未安装到 iPhone |
| UE 5.9 iOS | 当前构建脚本的目标版本。尚未在 Mac 验证 UE 5.9 的构建、烘焙、打包或 UMG 运行 |
| UE 5.7.4 iOS（历史验证） | 已接入插件、运行时资源和打包脚本。原生源码通过独立编译与部分链接。未在 Mac 用 UE 构建、烘焙或运行 UMG |
| Win64 Shipping | 当前版已验证等帧、游戏时间延时、切回游戏线程、脚本生命周期取消、异步资源加载、热更取消与回滚、动态材质换版、旧材质代理失效、Actor 数组和碰撞枚举，以及复杂函数、`ref/out` 回写与嵌套失败保护、实时属性、数组、枚举、Actor 引用、多播委托、蓝图父调用、原生 `TakeDamage` 和无 UI 换版 |

## 复用的部分

- UE 和验证程序都由原生程序作为进程入口。[OrbitAppleRuntime.mm](../Plugins/OrbitBridge/Source/OrbitBridge/Private/IOS/OrbitAppleRuntime.mm) 在进程内启动 CoreCLR 一次，解析框架 R2R 映像并取得 [Entry.Dispatch](../Managed/Host/Entry.cs) 的函数指针。没有启动第二个进程。主包内的 .NET 基础库使用运行时包的 R2R 映像，外部业务 DLL 为纯 IL。运行时包不包含在源码压缩包里。
- [生成器](../Tools/Generator/NativeEmitter.cs) 根据同一份 UHT 数据生成 UE 函数表、[验证程序的表](Probe/OrbitTable.inc) 和 C# 代理。两端都检查接口指纹和函数数量。UE 和 [UIKit 适配器](Probe/Controls.mm) 共享 13 个控件和 13 个控件调用槽位。UE 额外提供 101 个 Actor 方法、252 个组件方法、10 个动态材质方法和 30 个固定入口。自动生成的方法及其跳过原因见[绑定报告](../out/Bindings/index.html)。UIKit 中 `view.World` 为 `null`，扫描只更新界面，模拟器测试不覆盖世界时钟、游戏线程调度、Actor、蓝图、运行时组件、UE 同步或异步加载资源、材质和模型替换。原生控件、触摸命中和绘制在两个程序中有差异。
- [ScanScreen.cs](../Managed/Game/ScanScreen.cs) 无平台分支。共享状态保存在宿主中，[GameModule.cs](../Managed/Host/GameModule.cs) 把两个同名程序集装进各自的可回收 AssemblyLoadContext。每次替换整个业务 DLL。旧模块释放、拒绝坏补丁、事件解绑和同步读回均复用同一套逻辑。

## 在 Apple Silicon Mac 上复验

从项目根目录执行。需要 Xcode、iOS 模拟器运行时、Python 3、.NET 11 SDK 和对应 RID 的 CoreCLR 包。实测环境为 Xcode 27.3、.NET SDK 11.0.101，运行时版本默认锁定 11.0.1。原生宿主使用 .NET 11 的底层宿主接口，升级运行时后要重测启动、R2R 加载和回调。源码已经包含生成结果，无需在 Mac 安装 UE 即可运行本节。

```bash
xcrun simctl list devices available
UDID="替换成 iPhone 模拟器的 UDID"
python3 iOS/verify.py "$UDID"
cat "$(cat out/apple/LastRun.path)/results.json"
```

脚本重新安装 com.projecta.orbitprobe，只打 V1，先以 12% 测试损坏的 DLL，旧版继续扫描到 24%。V2 在启动后单独编译，原子写入本轮测试独有的 Documents 子目录。UIKit 主线程调用 UIButton 的 touchUpInside 事件，脚本读取原生控件状态。该路径不覆盖屏幕坐标命中或真实手势。

| 操作 | 模块 | 信号 | 次数 |
|---|---|---|---|
| 连续两次扫描，中间尝试坏补丁 | V1 | 24% | 02 |
| 切换 | V2 | 24% | 02 |
| 扫描 | V2 | 49% | 03 |
| 恢复并扫描 | V1 | 61% | 04 |
| 再切换并扫描 | V2 | 86% | 05 |
| 恢复并扫描两次 | V1 | 100% | 07 |
| 重置 | V1 | 0% | 00 |

脚本验证进程号、CLI 头中的 IL 标记、无原生映像头、字符串往返、按钮状态和进度。runtime.txt 应显示 compiled=False、supported=True。unloads.csv 的两列分别为累计替换次数和已回收的旧上下文数。测试结束后再次计算整个安装目录的 SHA-256。原始记录、截图及清单在 out/apple/Test-*。

也可以直接使用 Windows 版本通过验证的补丁。把 Win64 包中 Orbit/Binaries/Win64/Managed/Patch/Orbit.Game.dll 复制到 Mac，执行如下命令，并把 results.json 中的 v2IL 与 Windows 报告的 V2 对照。

```bash
python3 iOS/verify.py "$UDID" --patch /path/to/Orbit.Game.dll
```

## 手动运行和真机架构检查

自动测试安装的版本只有 V1。要手动体验，请恢复内置两版 DLL 的应用。

```bash
bash iOS/build-probe.sh iossimulator-arm64
xcrun simctl bootstatus "$UDID" -b
open -a Simulator
xcrun simctl install "$UDID" out/apple/iossimulator-arm64/OrbitProbe.app
xcrun simctl launch --terminate-running-process "$UDID" com.projecta.orbitprobe
bash iOS/build-probe.sh ios-arm64
```

编译脚本对宿主源文件关闭 ARC、异常和 RTTI，按 UE 5.7 的链接参数引入 7 个 framework。UIKit 验证界面本身使用 ARC。真机产物在 out/apple/ios-arm64/OrbitProbe.app，安装前需要开发签名和对应描述文件。

## 用 UE 构建

此前的独立编译使用 Windows 安装的 UE 5.7.4 iOS 组件中的真机头文件、项目已有的 Win64 UHT 生成文件，以及按 iOS 平台调整过的编译参数。在 Mac 直接用 clang 编译包含世界子系统、生成的 Actor、脚本组件及其反射代码在内的 24 个翻译单元后，使用 ld -r 与 UMG、Slate、SlateCore、Core、CoreUObject、Engine、InputCore、PhysicsCore 和 ApplicationCore 的 iOS Shipping 目标文件部分链接。项目最初引用的 1031 个外部符号中有 56 个仍待解析，待解析的符号集合与前一版相同。这项检查不能覆盖 UnrealBuildTool 生成的工程、资源烘焙、签名和启动。

1. 在 Mac 安装 [UE 5.9](https://dev.epicgames.com/documentation/en-us/unreal-engine/install-unreal-engine)，安装选项勾选 iOS。只在 Windows 补装该组件无法代替 Mac 版 UnrealEditor 的本地烘焙。
2. 本机 UE 5.9 的 `Engine/Config/Apple/Apple_SDK.json` 声明 Xcode 版本范围为 15.2.0 至 27.9.0，主版本为 26.1.1。预检以 Mac 上实际安装的引擎配置为准。此前 UE 5.7.4 的上限为 26.9.0。请完成 Xcode 首次启动并安装 iOS 平台和匹配的 Metal 工具链。默认使用 `xcode-select` 选中的 Xcode。需要单独指定时，可从 [Apple 开发者下载页](https://developer.apple.com/download/all/?q=Xcode) 安装兼容版本，并按实际路径设置 `UE_DEVELOPER_DIR`。
3. 如果修改了 UMG 字段或导出列表，先在 Windows 执行 Generate.ps1 和 Test-Generator.ps1。把生成结果和源码一起同步到 Mac。

```bash
export UE_ROOT="/Users/Shared/Epic Games/UE_5.9"
# export UE_DEVELOPER_DIR="/Applications/Xcode_26.1.1.app/Contents/Developer"
bash iOS/build-ue.sh --check
bash iOS/build-ue.sh
```

[build-ue.sh](build-ue.sh) 先预检工具链，再调用 [stage-runtime.sh](stage-runtime.sh) 把真机运行时、宿主和两版业务 DLL 放到 Plugins/OrbitBridge/ThirdParty/IOS。插件把 Managed 作为包内独立资源目录，Frameworks 包含 CoreCLR、基础库的复合 R2R 映像和系统库。System.Private.CoreLib.dll 必须与 libcoreclr 二进制放在同一个 framework 中。

脚本目标为未签名的 Shipping 应用，归档到 out/IOS/Orbit.*，并检查架构及资源布局。Mac 编辑器分支只用于烘焙。Windows 远程构建还依赖 Apple 设备支持、描述文件与证书，脚本采用 Mac 本地构建方式。Windows 上可执行 `RunUAT.bat Turnkey -command=VerifySdk -platform=IOS` 检查环境，请以输出中的 IOS Status 为准。此前的 Windows 检查未检测到 Apple Mobile Device Support，Status 为 Invalid。

## 分发边界

外部投放只在显式开启自动验证的 ARM64 模拟器进程中使用。真机和 UE 演示默认切换包内的两份 DLL，没有网络更新服务。仅使用可信补丁，程序集名称、版本及接口指纹无法认证发布者。App Store 对引入或改变功能的代码执行有限制，发布前应核对 [App Review Guidelines 2.5.2](https://developer.apple.com/app-store/review/guidelines/#software-requirements)。
