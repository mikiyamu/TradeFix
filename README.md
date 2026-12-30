# TradeFix

> 当前分支为 V4-dev，正在验证多人游戏的寻路一致性。下方发布包仍为 V3 单机版。两个版本均未通过多人实测。见[联机验证进度](docs/testing.md#v4-dev-联机验证)。

《文明 VI：风云变幻》单机商路寻路修复补丁。

**[下载最新版本](https://github.com/mikiyamu/TradeFix/releases/latest)** · [MIT 许可证](LICENSE)

| 发布附件 | 适用场景 |
|---|---|
| `TradeFix-V3-Windows-XP2-26595377.zip` | 日常单机使用，含启动器和 DLL |
| `TradeLab-TestMaps-XP2.zip` | 复现实验，含两张地图、首回合存档和可选诊断模组 |
| `TradeOriginFix.zip` | 独立修复原版商路总览漏列起点的问题 |
| `SHA256SUMS.txt` | 核对三个压缩包的 SHA-256 |

罗马商人本来能绕到贸易站补给，再走到目的地。给他多开一条平地直道，绕行路线明明还在，目的地却从列表里消失了。

两条路在同一格汇合时，原版寻路可能只留下累计代价较低的分支。走直道的商人少花了代价，也错过了补给，剩余距离不足以抵达终点。TradeFix 在原版搜索失败时，按**累计代价和剩余贸易距离**保留多种到达方式，再从可行的完整路线中选择代价最低的一条。原版已找到的路线保持不变。

**[算法讲解](docs/algorithm.md) · [构建和日志](TradeFix/README.md) · [测试与复现](docs/testing.md) · [地图使用说明](TradeLab/combined_guide.txt)**

## 适用范围

测试环境为 Windows 单机版《风云变幻》XP2，游戏构建 **26595377**。补丁依赖特定版本的游戏核心。游戏更新后请先检查兼容性，多人游戏尚未验证。

## V4-dev 安装与停用

**首次使用需要安装磁盘补丁，并配置 Steam 启动选项。之后从 Steam 启动即可，无需每次手动注入。** 磁盘补丁把商路查询转交给当前进程中的 `TradeFix.dll`。如果 DLL 没有加载，游戏会继续使用原版寻路。

1. 退出游戏并备份存档。按[开发版构建与安装说明](TradeFix/README.md)编译当前分支，核对游戏版本并安装磁盘补丁。请勿混用 V3 发布包和 V4 开发版。
2. 在 Steam 的《文明 VI》属性中保存原有启动选项，再填入下方命令。将路径改为本机编译出的启动器路径，保留引号和 `%command%`。将同一版本的 `TradeFix.dll` 放在启动器旁。

   ```text
   "D:\Mods\TradeFix\build\injector.exe" %command%
   ```

3. 从 Steam 启动，在启动器检测到游戏后的 5 分钟内进入《风云变幻》对局。打开商人面板查询目的地，检查[本次启动的日志](TradeFix/README.md#日志)中是否出现 `OK: TradeFix wired`。

如果之前能用、现在失效，先检查 Steam 启动选项是否为空。游戏更新或 Steam 验证文件完整性也可能还原磁盘补丁，重新安装前请核对版本。完整停用时退出游戏，恢复 Steam 启动选项，并按开发版说明还原游戏核心。

## V3 发布版安装与停用

1. 备份存档，退出游戏。将同一版本的 `injector.exe` 和 `TradeFix.dll` 放在同一文件夹。
2. 在 Steam 库中打开《文明 VI》的属性，保存原有启动选项。将下方示例路径改成实际路径，保留引号和 `%command%`。

   ```text
   "D:\Mods\TradeFix\injector.exe" %command%
   ```

3. 从 Steam 启动游戏。启动器会将 DLL 加载到游戏进程中。进入存档后，在游戏日志目录的 `TradeFix.log` 中查看本次启动是否出现 `V3 solver patch applied`。

停用时完全退出游戏，恢复原来的 Steam 启动选项，再次启动即可。

## 复现实验

在同一份首回合存档中分别关闭和开启补丁，每次切换时重启游戏。先比较商人面板，再尝试建立商路。以下格数包含起点和终点。

| 场景 | 原版预期 | 启用 TradeFix 后的实机查询 |
|---|---|---|
| 罗马第 12 行，平地捷径与贸易站绕行并存 | 无路径 | 18 格 |
| 罗马第 22 行，直道经过森林丘陵 | 18 格 | 18 格 |
| 罗马第 18 行，超距且无贸易站 | 无路径 | 无路径 |
| 葡萄牙第 10 行，里斯本到 RA_KEDET | 无路径 | 7 格 |

四商队版可直接载入测试包中的首回合存档，也可从地图新建对局。每组起点各有一名商人。罗马商路容量为 4，葡萄牙接触埃及后为 4。葡萄牙场景需要葡萄牙文明包。罗马综合图的原版预期来自离线回放。

里斯本的两格海岸各计 150，进入运河再计 200，累计寻路代价为 500。普通无道路平地与运河各计 200，捷径合计 400。两条来路在运河处还分别能走 42 步和 1 步。详见[单步代价与地形对照](docs/algorithm.md#400-和-500-怎样算出来)及[离线记录](docs/testing.md#单步寻路代价对照)。

## 仓库导航

| 目录或文件 | 用途 |
|---|---|
| [TradeFix](TradeFix/) | V4-dev 磁盘补丁、Windows 启动器和离线验证 |
| [PortugalProbe](PortugalProbe/) | 可选模组，记录商人的目标查询和运河提示 |
| [TradeLab/TradeLabUI](TradeLab/TradeLabUI/) | 可选模组，监测罗马和葡萄牙测试地图 |
| [TradeLab/TradeOriginFix](TradeLab/TradeOriginFix/) | 独立的商路总览起点漏列修复 |
| [tests](tests/) | 统一测试入口 |
| [merge_probe.py](merge_probe.py) 和 [range_probe.py](range_probe.py) | 在本机运行的离线地图和距离验证工具 |

测试地图和首回合存档同时保存在 TradeLab 目录及 Release 测试包中。使用其他商路总览替换模组时，请停用 Trade Overview Origin Fix。

## 反馈问题

请在 [GitHub Issues](https://github.com/mikiyamu/TradeFix/issues) 中注明游戏构建、文明、起点和终点、启用的模组，以及开关补丁后的差异。分享日志或存档前请检查其中的个人信息。

## 特别致谢

感谢 [cru121](https://github.com/cru121) 在 [civ6-gamecore-reference](https://github.com/cru121/civ6-gamecore-reference/tree/89311d9c22f1fa6b5feb6a00d2d0e000022923de) 中分享《文明 VI》游戏核心参考资料，为本项目分析商路寻路逻辑提供了帮助。
