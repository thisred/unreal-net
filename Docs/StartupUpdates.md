# Win64 Shipping 启动更新

打开游戏后，托管 Host 在第一个基础世界加载游戏 DLL 之前检查一次版本。配置可选，缺少配置时直接运行内置版本。只更新基础游戏的 `Orbit.Game.dll`。编辑器、专服和独立玩法入口各自沿用原有加载方式。

## 准备发布

先 `build` 出基础客户端，保留它的绑定引用和内置版本 1。使用相同的 UE 声明、绑定和网络协议编译下一版，令 `IGameEntry.Version` 与发布版本一致。每次发布使用更大的整数。改变原生布局、协议或共享库时重建客户端，并分配新发布目录。

发布机需要 .NET 11 SDK。发布脚本在独立进程中用客户端的 Host 比较包内版本 1 和候选 DLL 声明的蓝图类路径、属性、函数引脚及值类型布局。差异会在创建发布文件之前被拒绝。旧 Host 缺少此检查时请重新打包。客户端启动时还会独立复查，读取候选失败时沿用原回退策略。该检查无法发现未重新扫描的蓝图资源变更，发版前需要用实际打包资源验证。

```powershell
$publish = @{
    Managed = 'D:\Build\Windows\MyGame\Binaries\Win64\Managed'
    Output = 'D:\Release\MyGame\win64-a'
    ManifestUrl = 'https://cdn.example.com/MyGame/win64-a/manifest.json'
    PrivateKey = 'D:\Signing\GameUpdate.pem'
}
./Tools/Updates/Publish-GameUpdate.ps1 @publish -Game 'D:\Build\V2\Orbit.Game.dll' -Version 2 -GenerateKey
```

首次操作在 Managed 中写入 `Orbit.Update.json`，固定本次构建编号、清单地址、P-256 公钥和超时。将配置随客户端发出。已有 PKCS#8 PEM 签名私钥时省略 `-GenerateKey`。私钥留在受控签名环境，限制文件权限，禁止放入客户端、代码仓库和分发目录。脚本只生成本地交付文件，上传时先部署版本子目录，再替换清单。

```powershell
./Tools/Updates/Publish-GameUpdate.ps1 @publish -Game 'D:\Build\V3\Orbit.Game.dll' -Version 3
```

后续发布复用同一客户端配置、密钥和目录。新一轮 `build` 会保留含更新配置的旧归档，在新包里重新配置，防止新客户端误用旧更新源。

## 运行行为

1. 从配置指定的 HTTPS 地址读取 `manifest.json`。仅回环测试允许 HTTP，不接受重定向。两次请求共用超时，默认 8 秒，可用 `-TimeoutSeconds` 指定 1 至 30 秒。等待会占用启动时间。
2. 验证 ECDSA P-256 / SHA-256 签名、构建编号和递增版本，再下载相对路径 `<版本>/Orbit.Game.dll`。检查长度、64 MiB 上限与 SHA-256。签名覆盖原始 UTF-8 载荷，签名格式为 IEEE P1363。
3. 文件校验通过后写入实际 `Saved/Updates/<BuildId>` 下的版本目录。记录尝试过的最高版本，在独立程序集上下文检查入口、版本和绑定标识。入口加载失败时，本次进程尝试之前确认的版本，再退回内置版本。
4. 基础世界启动完成后确认版本。若业务代码已进入 `StartWorld` 后异常退出，下次冷启动回退，以免在同一个世界重复产生副作用。已拒绝的版本要发布更高版本才会重试。
5. 同一进程后续基础世界复用选定的镜像。断网或下载失败时重新验证已确认的缓存，当前缓存损坏时再检查上一版。状态与缓存存放在用户可写目录，完整删除这份历史会丢失本机版本记录。

调试期方法增量更新、运行中玩法包安装和该启动流程分别启用。客户端只信任随安装包配置的发布密钥，安装包本身仍需通过可信渠道交付。
