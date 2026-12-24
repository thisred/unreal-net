# PowerShift 插件验收

以 UE 5.9 Win64 的 [PowerShiftManaged](../../Samples/PowerShiftManaged/) 为基准。每次升级插件先把示例的受版本控制文件复制到独立的 `out/…/PowerShiftManaged`，在该副本执行一次 `prepare`。同一轮可复用副本和编译缓存。各项测试增加的脚本和资产仅供测试，不能带入正式地图和发行包。运行前关闭该副本的编辑器。

## P0-1　Actor 默认值

```powershell
./Tools/Tests/Test-PowerShift.ps1 -Project $game -Engine $engine
./Tools/Tests/Test-PowerShiftCook.ps1 -Project $game
```

第一个脚本在原生构建结束后新增 `ADefaultsProbe`。在同一个编辑器进程里编译两次，验证命名根、组件挂接、标签、Actor 和脚本组件的 Tick 分组，并保留子蓝图和关卡实例的独立设置。随后另启编辑器加载已保存的测试地图，检查文件哈希。可加 `-ReopenOnly` 重复验证第二段。

第二个脚本检查打包前的工厂选择，并用临时清单分别改动标签、根名、分组及整段默认值，确认过期资产被拒绝。它不执行 Cook 或启动实包。涉及 `APowerLab`、原关卡和整套回放的验收单独进行。
