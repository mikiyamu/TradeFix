# TradeFix

修复《文明 VI：风云变幻》的商路寻路。商人明明可以绕到贸易站补给，再走到目的地，原版却可能把这座城市从目的地列表里漏掉。TradeFix 会找回这些商路。

**[创意工坊](https://steamcommunity.com/sharedfiles/filedetails/?id=3867672825)** · [算法讲解](docs/algorithm.md) · [反馈问题](https://github.com/mikiyamu/TradeFix/issues) · [MIT 许可证](LICENSE)

## 5.1.0 更新

商人可以在贸易站补给后原路返回路口，再继续前往终点。启用 Better Trade Screen 4.2 时，预览会分段绘制长航线和折返路线，保持跨地图边界的白线连续。选城前沿用总览设置，选城后只显示当前路线。180° 掉头时箭头衔接仍较生硬，已列入[待办事项](TODO.md)。

使用过本地测试包的玩家请先停用折返试验版和独立商路预览，再启用工坊正式版。Better Trade Screen 为可选模组。预览适配基于 [astog 的 MIT 许可代码](TradeFixWorkshop/vendor/BetterTradeScreen/)。

可用[罗马折返地图](TradeLab/TradeLab_Rome_Revisit.Civ6Map)和[测试说明](TradeLab/RomeRevisit.md)核对两处折返，也可以用[锐角地图](TradeLab/TradeLab_Rome_Acute.Civ6Map)检查 60° 转弯。

## 安装

1. 在[创意工坊](https://steamcommunity.com/sharedfiles/filedetails/?id=3867672825)订阅“TradeFix 商路寻路修复”。
2. 在游戏主菜单的“额外内容”里启用它。
3. 开始或读取《风云变幻》对局。旧存档可以直接使用。

TradeFix 不修改游戏文件，也不需要 Python 或 Steam 启动选项。停用或取消订阅就会恢复原版寻路。

| 项目 | 支持情况 |
|---|---|
| 系统 | Windows。请不要在 macOS 和 Linux 原生版上启用 |
| 资料片 | 需要《风云变幻》 |
| 游戏版本 | 1.0.12.74，即 XP2 构建 26595377。游戏更新后修复会自动关闭，直到 TradeFix 适配新版本，期间游戏照常运行 |
| 联机 | 尚未验证。想尝试时，所有玩家都要启用相同版本 |
| 其他模组 | 支持 Civ6DllLoader，可以和“原版bug修复”同时启用 |

### 从 V4 换过来

V4 会修改游戏核心，换用创意工坊版之前请先还原。

1. 完全退出游戏。在 Steam 库右键《文明 VI》，打开“属性”，把“通用”里的启动选项恢复成安装 V4 之前的内容。原先为空就清空。
2. 在同一窗口的“已安装文件”里验证游戏文件的完整性。Steam 会还原游戏核心，其他手动改过的游戏文件也会一并还原。
3. 删除自己解压的 V4 补丁目录，以及游戏目录 `DLC\Expansion2\Binaries\Win64` 中的备份 `GameCore_XP2_FinalRelease.dll.orig`。

V4 仍可从[发布页](https://github.com/mikiyamu/TradeFix/releases/tag/v4.0.0)下载，安装、停用和用脚本还原的方法见 [V4 说明](https://github.com/mikiyamu/TradeFix/blob/v4.0.0/README.md)。

### 确认生效

进入对局后，打开下面的日志文件。

```text
%LOCALAPPDATA%\Firaxis Games\Sid Meier's Civilization VI\Logs\TradeFixV5.log
```

- `active` 表示修复已启用，`found` 表示补回了一条路线。
- `inactive` 表示修复没有启用，同一行写有原因。
- 没有这个文件时，请确认模组已启用，并且进入过《风云变幻》对局。

## 修复原理

罗马商人本来能绕到贸易站补给，再走到目的地。给他多开一条平地直道，绕行路线明明还在，目的地却从列表里消失了。

两条路在同一格汇合时，原版寻路可能只留下累计代价较低的分支。走直道的商人少花了代价，也错过了补给，剩余距离不足以抵达终点。TradeFix 在原版搜索失败时，按**累计代价和剩余贸易距离**保留多种到达方式，再从可行的完整路线中选择代价最低的一条。原版已找到的路线保持不变。补回路线若重复经过铁路或贸易站，游戏可能按经过次数计算收益。

葡萄牙的国际商路还可以在城市与它自己的第三环港口之间接驳，起点和目的地都可以。TradeFix 只在上述搜索仍然失败时尝试接驳。运河、第三方港口和贸易站没有独立豁免。

详见[算法讲解](docs/algorithm.md)和[三环港口说明](TradeLab/PortugalHarbor.md)。

## 复现实验

在同一份首回合存档中分别停用和启用 TradeFix，每次切换时重启游戏。先比较商人面板，再尝试建立商路。以下格数包含起点和终点。

| 场景 | 原版预期 | 启用 TradeFix 后的实机查询 |
|---|---|---|
| 罗马第 12 行，平地捷径与贸易站绕行并存 | 无路径 | 18 格 |
| 罗马第 22 行，直道经过森林丘陵 | 18 格 | 18 格 |
| 罗马第 18 行，超距且无贸易站 | 无路径 | 无路径 |
| 葡萄牙第 10 行，里斯本到 RA_KEDET | 无路径 | 7 格 |

地图、两份首回合存档和监测模组都在 [TradeLab-TestMaps-XP2.zip](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/TradeLab-TestMaps-XP2.zip) 中，安装方法见[地图说明](TradeLab/combined_guide.txt)。葡萄牙场景需要葡萄牙文明包。罗马综合图的原版预期来自离线回放。

里斯本的两格海岸各计 150，进入运河再计 200，累计寻路代价为 500。普通无道路平地与运河各计 200，捷径合计 400。两条来路在运河处还分别能走 42 步和 1 步。详见[单步代价与地形对照](docs/algorithm.md#400-和-500-怎样算出来)及[离线记录](docs/testing.md#单步寻路代价对照)。

测试包里另有三张地图，没有配套存档，请从地图新建对局。

| 地图 | 用途 | 安装与记录 |
|---|---|---|
| [葡萄牙三环港口](TradeLab/TradeLab_Portugal_Harbor.Civ6Map) | 比较二环、三环港口和无港口目标 | [三环港口说明](TradeLab/PortugalHarbor.md) |
| [葡萄牙运河侧面上岸](TradeLab/TradeLab_Portugal_CanalSide.Civ6Map) | 检查葡萄牙陆路限制 | [运河对照说明](TradeLab/PortugalCanalSide.md) |
| [罗马运河侧面上岸](TradeLab/TradeLabRomeCanalSide/TradeLab_Rome_CanalSide.Civ6Map) | 用图拉真复测同一地形，检查奥斯蒂亚派出前后的路径 | [实机记录](TradeLab/PortugalCanalSide.md#实机对照与跳格复查) |

## 商路总览漏列起点

这是原版界面的另一个问题，由独立的模组 [TradeOriginFix](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/TradeOriginFix.zip) 修复，TradeFix 不包含它。解压后放进文档下的 `My Games\Sid Meier's Civilization VI\Mods`，再在“额外内容”里启用。使用其他商路总览替换模组时请停用它。

## 仓库导航

| 目录或文件 | 用途 |
|---|---|
| [TradeFixWorkshop](TradeFixWorkshop/) | 创意工坊版的源码，以及构建、测试和发布说明 |
| [TradeFix](TradeFix/) | 两个版本共用的求解器和港口规则，以及 V4 的磁盘补丁和启动器 |
| [tests](tests/) | 统一测试入口，用法见[测试与复现](docs/testing.md) |
| [TradeLab](TradeLab/) | 测试地图、存档、实机记录和监测模组 |
| [PortugalProbe](PortugalProbe/) | 可选模组，记录商人的目标查询和运河提示 |
| [merge_probe.py](merge_probe.py) 和 [range_probe.py](range_probe.py) | 在本机运行的离线地图和距离验证工具 |

## 反馈问题

请在 [GitHub Issues](https://github.com/mikiyamu/TradeFix/issues) 中注明文明、起点和终点、启用的其他模组，并附上 `TradeFixV5.log`。分享日志或存档前，请检查其中的个人信息。

## 特别致谢

感谢 [cru121](https://github.com/cru121) 在 [civ6-gamecore-reference](https://github.com/cru121/civ6-gamecore-reference/tree/89311d9c22f1fa6b5feb6a00d2d0e000022923de) 中分享《文明 VI》游戏核心参考资料，为本项目分析商路寻路逻辑提供了帮助。
