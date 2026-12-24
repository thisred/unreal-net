# 玩法下完就能进吗？商业游戏的分包与更新案例

**UnrealBindings 技术调研 · 2026-12-24 · UE 5.9 / Win64**

**建议把“即下即玩”定成一条玩家能验证的目标。** 玩家在大厅补齐 PowerShift 所缺的内容，原进程直接进入第一局。以后玩 A 时也能下 B，回到大厅就能切换。实现这两件事都可以保留 A 当前运行的代码。

下文按证据区分游戏公告、平台源码和项目建议。公告能说明玩家看见的行为，通常不披露文件格式或进程寿命。案例用于比较设计取舍，不能据此统计行业采用率。

## 1. 六款游戏怎样处理下载

| 产品与范围 | 厂商公开的实际行为 | 对 PowerShift 的启发 |
|---|---|---|
| 《炉石传说》移动端 | 28.2 新装时移出佣兵战纪和单人内容，玩家可在游戏里补下。28.4 增加删除模块的管理界面。28.6 酒馆战棋也可独立下载和移除。[28.2](https://hearthstone.blizzard.com/en-us/news/24008697/28-2-patch-notes) · [28.4](https://hearthstone.blizzard.com/en-us/news/24046221/28-4-patch-notes) · [28.6](https://hearthstone.blizzard.com/en-us/news/24056184/28-6-patch-notes) | 一开始只拿一个玩法验证首包缩减，后续再做删除、空间回收和更多玩法。 |
| 《堡垒之夜》UEFN 岛屿 | 34.10 把原先连接服务器后才进行的内容下载提前到大厅。队伍所有成员下完必需内容才开始匹配。[Epic 更新说明](https://dev.epicgames.com/documentation/en-us/fortnite/34-10-fortnite-ecosystem-updates-and-release-notes) | 给玩家在大厅解决缺包的机会，避免占着对局位置等下载。 |
| 《Free Fire》 | 组队或在房间内可补下地图与模式资源，队友能看见谁缺资源及其下载进度。[Garena 补丁说明](https://ff.garena.com/en/article/735/) | 队长能看到“还在等谁”和进度，队员无须退出队伍。 |
| 《使命召唤手游》35.0 | Android 的 Isolated 地图下完才能玩，高清音频未完成时先用低音质。该版 iOS 基础包已含两者。DMZ Recon 随更新下载，到 12 月 11 日才开放。[动视更新说明](https://support.activision.com/cod-mobile/articles/call-of-duty-mobile-updates) | 地图影响开局，音质允许降级，玩法开放时间单独判断。相同玩法可以因平台选用不同打包策略。 |
| 《原神》历史版本 | 该次 PC 预下载允许玩家继续当前游戏，移动端预下载时无法游玩。版本发布后 PC 仍需重新打开启动器安装更新。[米哈游预下载说明](https://ys.mihoyo.com/main/news/detail/116789) | 预下载减少将来的等待时间。界面要明确写“已预下载，更新后生效”。 |
| 《EVE Online》Scylla | 2015 年的按需下载方案让新用户完成基本安装即可进入，游戏过程中遇到相应资产时再获取。[CCP 发布公告](https://www.eveonline.com/news/view/important-information-download-on-demand) | 对允许延迟出现的表现资源有参考价值。首次尝试可先按整张地图准备，避免在战斗中等待关键内容。 |

还有一个容易忽略的成本。PUBG MOBILE 玩家曾反馈自动下载占流量和存储，团队恢复了按喜欢的模式选择资源包的能力。后台下载建议先由玩家主动触发，允许暂停，确认时显示新增下载量和可用空间。[PUBG MOBILE 开发团队答疑](https://www.pubgmobile.com/webplat/info/news_version3/35372/60922/60923/60924/61221/m22609/202206/916766.shtml)

## 2. 同一款游戏也有多条更新路径

**《炉石传说》把模式安装和战斗调整分开处理。** 除了上面的选装功能，17.0 的一次服务器修复明确说明已升级玩家无需再下载。28.0.2 曾临时在服务端调整卡牌费用，结果收藏界面仍显示旧值，实际出牌时才显示调整值。33.6.3 的一项服务端修复则明确要求玩家重启客户端才能生效。[17.0 修复](https://us.forums.blizzard.com/en/hearthstone/t/170-hotfix-update/27437/1) · [28.0.2 调整及限制](https://us.forums.blizzard.com/en/hearthstone/t/2802-patch-notes/116446) · [33.6.3 修复](https://us.forums.blizzard.com/en/hearthstone/t/3363-hotfix-patch/153154)

这给运营配置划出了边界。开关、活动时间和预先设计成可配置的数值可以独立发布。如果数值同时影响大厅展示和对局结算，应让两处使用同一版数据，并在开局时确定该局的规则版本。

**《堡垒之夜》也需要分两层看。** Epic 的技术文章确认 Fortnite 大量使用 UE 的 Modular Game Features 管理季节性和日常内容。34.10 公告则说明了 UEFN 岛屿内容何时下载。两份资料都没有给出“一座岛对应一个原生插件或一个 DLL”的映射关系。[Epic 模块化功能技术文章](https://www.unrealengine.com/en-US/blog/modular-game-features-in-ue5-plug-n-play-the-unreal-way) · [UEFN 匹配流程](https://dev.epicgames.com/documentation/en-us/fortnite/34-10-fortnite-ecosystem-updates-and-release-notes)

## 3. 真正公开多 DLL 机制的产品

### s&box · 最贴近 C# 加载器的参考

Facepunch 的 s&box 是已发售的 PC 游戏创作平台。以下核对的是开发商公开引擎仓库的固定提交 `10c9c88`，能说明该版本的实现，无法保证每一版零售客户端都与它完全一致。[Steam 产品页](https://store.steampowered.com/app/590830/sbox?l=english)

1. **确定要安装的版本。** 加入指定服务器时，按服务器要求的修订号安装。普通启动会在安装后装载程序集，加入服务器的路径把主机代码加载延后到网络初始化阶段。[GameInstance.cs](https://github.com/Facepunch/sbox-public/blob/10c9c8856c95350bdbc7746770d1bf597c081a59/engine/Sandbox.GameInstance/GameInstance.cs#L230-L292)
2. **并行获取，按依赖安装。** 在安装依赖的同时预取文件，减少串行等待。网络完成顺序不会决定模块启动顺序。[PackageManager.cs](https://github.com/Facepunch/sbox-public/blob/10c9c8856c95350bdbc7746770d1bf597c081a59/engine/Sandbox.Engine/Services/Packages/PackageManager/PackageManager.cs#L85-L102)
3. **获取与引擎兼容的程序集。** 存在下载后端编译 DLL 和从代码归档编译的路径。下载缓存键包括包标识、包修订号、引擎 API 版本。[ActivePackage.cs](https://github.com/Facepunch/sbox-public/blob/10c9c8856c95350bdbc7746770d1bf597c081a59/engine/Sandbox.Engine/Services/Packages/PackageManager/PackageManager.ActivePackage.cs#L204-L289)
4. **载入一个包里的多个 DLL。** 先处理引用的包，再收集包内 DLL，按程序集引用关系排序、逐个加载。可以让一个玩法拥有一个公开入口和多个内部库。[PackageLoader.cs](https://github.com/Facepunch/sbox-public/blob/10c9c8856c95350bdbc7746770d1bf597c081a59/engine/Sandbox.Engine/Services/Packages/PackageManager/PackageLoader.cs#L381-L438)

对联机项目尤其有用的是第一条。假设大厅展示最新版 B v8，受邀房间仍运行 B v7。客户端要么准备服务端允许的 v7，要么提示版本不兼容并重新匹配。若当前进程已经固定了不兼容的版本，首版可提示重启。直接下载最新版无法独自解决房间兼容性。

### FiveM · 需要独立启停时的参考

FiveM 的资源可以含客户端脚本、服务端脚本和流式资产。客户端脚本会进入资源包，支持 `.net.dll`、Lua 和 JavaScript，资源之间可以声明依赖。运行时支持单个资源启动、停止和重启。[资源清单](https://docs.fivem.net/docs/scripting-reference/resource-manifest/#client_script) · [资源生命周期](https://docs.fivem.net/docs/scripting-manual/introduction/introduction-to-resources/)

这两例都面向创作者或社区服务器，独立分发代码的价值很高。FiveM 的资源重启也不能直接证明一个 UE 世界能保留任意托管对象并原地切换程序集。

### 移动端 C# 的证据边界

HybridCLR 的热重载文档明确描述了大厅中退出 A、卸载 A、进入 B、再回 A 时载入新版的方式。厂商的商业案例页另列有《球球大作战》《月圆之夜》等产品。该名单只说明厂商识别到这些游戏采用了框架，没有披露它们是否购买或使用这一热重载能力。[热重载文档](https://www.hybridclr.cn/docs/business/reload/intro) · [厂商案例统计](https://www.hybridclr.cn/docs/other/businesscase)

## 4. 给 UnrealBindings 的取舍

以下是对[多玩法方案](GameplayPackages.md)的实施建议。当前项目仍在单业务程序集阶段，下面的流程需要实测。

### 一个具体的玩家流程

| 时机 | 首版建议行为 | 何时需要重启 |
|---|---|---|
| 启动游戏 | 检查基础客户端、桥接版本和必需更新。选好兼容的公共代码后加载大厅，列出可选玩法。 | 必须替换正在运行的基础程序或原生模块时，由启动器更新并重启。 |
| 在大厅首次点 B | 先确定目标版本，只下缺失依赖。完成校验、资源挂载、首次加载 B 的代码和地图预加载。若玩家仍想进入且玩法已开放，满足组队条件后匹配。 | 首次加载兼容内容，目标为原进程开局。 |
| 正在玩 A，后台下载 B | 只把 B 安装到磁盘。A 对局结束，回大厅再准备 B。高清音频等可降级资源继续下载。 | B 从未激活且兼容时无需重启。 |
| 已运行过 B v1，收到 B v2 | v2 单独保存，当前进程保留 v1。服务器仍接纳 v1 时允许继续。 | 下次启动启用 v2。若 v1 停服，则在下一局前提示重启。 |
| 已下完但活动尚未开始 | 显示“已安装”和开放时间，开放后重新检查版本与组队状态。 | 单纯开放入口无需重启。 |

### 建议按以下顺序验证

1. **先用 PowerShift 验证同进程进入。** 本机打包目录中 `Orbit.Game.dll` 为 79,872 字节，恰好 78 KiB。把它移出首包能直接减少的原始文件量很小。首轮让玩法 DLL 随包安装、延后加载，把地图及专属资产拆为可选资源。测量实际减小的首包、首局等待和进入前后的进程 ID。不要把整个 UE 容器算作玩法体积。
2. **再验证多 DLL。** 大厅依赖公共接口，B 的入口 DLL 可引用自己的规则库。由构建工具生成依赖清单，开发者不手写 JSON。用一个只换地图的玩法和一个有私有 DLL 的玩法各测一次。首版把 UE 需要提前注册的原生类型放在基础包，避免以为更新托管代码就能补出新的原生反射布局。
3. **独立发版确有价值时再下发代码。** 例如需要在基础客户端版本不动时单独修复 B 的逻辑。复用同一套加载器，增加可信发布、签名校验、版本兼容检查和失败回退。首轮只验证尚未加载的 B 能在当前进程首次进入。已运行玩法的局间换版单独评估。开发期 PIE 方法增量更新继续独立使用。

**首个验收场景**是两名玩家组队，一人已有 PowerShift，另一人缺地图、缺高清音频。两人留在大厅，能看见下载进度。缺图一方暂时断网，恢复后继续。地图就绪、双方版本兼容、玩法已开放时即可开局，高清音频还可以在下载。记录两端进程 ID、开局时的玩法版本和下载字节数。这样一次测试就能验证首包、续传、组队等待、降级和免重启。
