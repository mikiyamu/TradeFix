# TradeFix V4.0.0

《文明 VI：风云变幻》Windows Steam 单机商路寻路修复。支持 **XP2 构建 26595377**。多人游戏尚未验证。

**[下载 V4 主包](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/TradeFix-V4-Windows-XP2-26595377.zip)** · [发布页](https://github.com/mikiyamu/TradeFix/releases/tag/v4.0.0) · [完整卸载](#完整卸载) · [MIT 许可证](LICENSE)

V4 会修改游戏核心文件，并在启动时加载补丁 DLL。主包已含启动器、DLL、安装与还原脚本及中文说明。日常游玩只需下载主包。

| 可选附件 | 内容 |
|---|---|
| [TradeLab-TestMaps-XP2.zip](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/TradeLab-TestMaps-XP2.zip) | 五张地图、两份首回合存档和监测模组 |
| [TradeOriginFix.zip](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/TradeOriginFix.zip) | 独立的原版商路总览起点漏列修复 |
| [SHA256SUMS.txt](https://github.com/mikiyamu/TradeFix/releases/download/v4.0.0/SHA256SUMS.txt) | 三个压缩包的 SHA-256 |

## 安装与使用

### 1. 找到两个目录

完全退出游戏，备份存档和原有 Steam 启动选项。安装与卸载需要 Python 3.9 或更新版本，无需额外依赖。日常启动无需 Python。打开 PowerShell，运行 `python --version` 确认版本。如果本机用 `py -3` 启动 Python，请在下文命令中把 `python` 换成 `py -3`。

- **补丁目录**。把主包解压到 `D:\Mods`，确认得到下面三个文件。也可选择其他可写目录，后续命令和 Steam 启动选项都要改成实际路径。
- **游戏目录**。在 Steam 库右键《文明 VI》，选择“管理 → 浏览本地文件”，复制打开的文件夹地址。下文以 `D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI` 为例。不要将补丁放进游戏的 Expansion2 目录或文档下的 Mods 目录。

```text
D:\Mods\TradeFix\injector.exe
D:\Mods\TradeFix\TradeFix.dll
D:\Mods\TradeFix\filepatch.py
```

**从 V3 升级**时，移除 Steam 启动选项里的旧启动器命令，另建目录解压 V4，完成下方全部步骤。已使用 V4-dev 的用户先核对核心及备份的哈希。两者均与下方对应值一致时，可直接替换整套补丁文件并更新启动路径，无需重复修改核心。

### 2. 安装磁盘补丁

在 PowerShell 中执行。按实际位置修改前两行。游戏路径里的英文单引号需要保留，外层使用双引号。

```powershell
$game = "D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI"
$tool = "D:\Mods\TradeFix"
$core = Join-Path $game "DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll"
python "$tool\filepatch.py" "$core" --in-place
```

看到 `patched in place` 后再继续。脚本首次安装时在核心旁创建 .orig 备份。**保留备份和 filepatch.py，完整卸载时需要用到。** 遇到版本不匹配请停止安装。

```text
游戏核心
D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI\DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll
原版备份
D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI\DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll.orig
```

可在同一 PowerShell 窗口运行 `Get-FileHash -LiteralPath $core,"$core.orig" -Algorithm SHA256` 核对文件。

| 文件状态 | SHA-256 |
|---|---|
| 原版核心及 .orig 备份 | `4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8` |
| V4 安装后的核心 | `34dc3d22fe3cce198e0ceb9ad069bca6c5f343f059e17e8b1159c84122172068` |

### 3. 配置 Steam 并启动

Steam 库 → 右键《文明 VI》→ 属性 → 通用 → 启动选项。保存原有内容后填入以下一整行，保留双引号、空格和 `%command%`。

```text
"D:\Mods\TradeFix\injector.exe" %command%
```

以后直接从 Steam 启动。请在启动器检测到游戏后的 5 分钟内进入《风云变幻》对局，选中商人并打开建立商路面板。无需每次重装。

### 4. 确认生效

将对应路径粘贴到文件资源管理器的地址栏。检查文件更新时间，确认属于本次启动。

```text
D:\Mods\TradeFix\injector.log
%LOCALAPPDATA%\Firaxis Games\Sid Meier's Civilization VI\Logs\TradeFix.log
```

- 启动器日志出现 `injected OK` 表示启动器报告加载成功。若出现 `not loaded after 300s`，退出后重启并及时进入对局。
- 游戏日志中应有 `TradeFix V4.0.0` 和 `OK: TradeFix wired`。后者表示游戏核心已经调用补丁。`solve: OK` 表示补回了一条路径，普通查询无需出现该行。
- 没有日志时先检查 Steam 启动选项和解压路径。若有加载记录但查询后仍没有 wired，检查游戏更新或 Steam 验证是否还原了核心。仅在原版哈希匹配时重新安装。

## 临时停用

完全退出游戏，恢复安装前的 Steam 启动选项，原先为空就清空。重新启动后，标准安装方式下的补丁会回退到原版寻路。此操作保留磁盘修改。重新启用时恢复第 3 步的命令。

## 完整卸载

1. 完全退出游戏。到 Steam 库 →《文明 VI》→ 属性 → 通用 → 启动选项，恢复安装前的内容。原先为空就清空。**先保留补丁目录**。
2. 打开新的 PowerShell 窗口，按实际位置修改前两行，然后还原核心并检查哈希。

```powershell
$game = "D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI"
$tool = "D:\Mods\TradeFix"
$core = Join-Path $game "DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll"
python "$tool\filepatch.py" "$core" --restore
Get-FileHash -LiteralPath $core -Algorithm SHA256
```

3. 看到 `restored` 或 `Already original`，且核心 SHA-256 与上方原版值一致后，可删除自己解压的 `D:\Mods\TradeFix` 文件夹及核心旁的 `GameCore_XP2_FinalRelease.dll.orig`。保留游戏使用的 `GameCore_XP2_FinalRelease.dll`。
4. **备份缺失、版本已更新、脚本丢失或还原报错**时，保持 Steam 启动选项已恢复，进入 Steam 库 →《文明 VI》→ 属性 → 已安装文件 → 验证游戏文件的完整性。Steam 会恢复当前版本，也可能覆盖其他手动修改。游戏已更新时不要用旧备份覆盖新核心。
5. 如另装过测试地图或总览模组，请在“额外内容”中停用，按测试包清单移走对应文件。主补丁的还原脚本不会修改玩家存档和模组。

## 修复原理

罗马商人本来能绕到贸易站补给，再走到目的地。给他多开一条平地直道，绕行路线明明还在，目的地却从列表里消失了。

两条路在同一格汇合时，原版寻路可能只留下累计代价较低的分支。走直道的商人少花了代价，也错过了补给，剩余距离不足以抵达终点。TradeFix 在原版搜索失败时，按**累计代价和剩余贸易距离**保留多种到达方式，再从可行的完整路线中选择代价最低的一条。原版已找到的路线保持不变。

**[算法讲解](docs/algorithm.md) · [构建和日志](TradeFix/README.md) · [测试与复现](docs/testing.md) · [发布包地图](TradeLab/combined_guide.txt) · [运河侧面上岸对照](TradeLab/PortugalCanalSide.md) · [三环港口](TradeLab/PortugalHarbor.md)**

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

### V4 新增地图

以下三张图已包含在 V4 测试包中，请从地图新建对局。两份首回合存档只对应罗马综合图和葡萄牙原始运河图。

| 地图 | 用途 | 安装与记录 |
|---|---|---|
| [葡萄牙三环港口](TradeLab/TradeLab_Portugal_Harbor.Civ6Map) | 比较二环、三环港口和无港口目标 | [三环港口说明](TradeLab/PortugalHarbor.md) |
| [葡萄牙运河侧面上岸](TradeLab/TradeLab_Portugal_CanalSide.Civ6Map) | 检查葡萄牙陆路限制 | [运河对照说明](TradeLab/PortugalCanalSide.md) |
| [罗马运河侧面上岸](TradeLab/TradeLabRomeCanalSide/TradeLab_Rome_CanalSide.Civ6Map) | 用图拉真复测同一地形，检查奥斯蒂亚派出前后的路径 | [实机记录](TradeLab/PortugalCanalSide.md#实机对照与跳格复查) |

V4 新增葡萄牙起点和目的地港口的三格接驳补救。目的地三环港口已实机建路，起点三环和双端三环已通过离线回放。只在常规搜索和原有补救都失败时重试。运河、第三方港口和贸易站没有独立豁免。详见[港口复测说明](TradeLab/PortugalHarbor.md#双向港口接驳复测)。

## 仓库导航

| 目录或文件 | 用途 |
|---|---|
| [TradeFix](TradeFix/) | V4 磁盘补丁、Windows 启动器和离线验证 |
| [PortugalProbe](PortugalProbe/) | 可选模组，记录商人的目标查询和运河提示 |
| [TradeLab/TradeLabUI](TradeLab/TradeLabUI/) | 可选模组，监测罗马和葡萄牙测试地图 |
| [TradeLab/TradeOriginFix](TradeLab/TradeOriginFix/) | 独立的商路总览起点漏列修复 |
| [tests](tests/) | 统一测试入口 |
| [merge_probe.py](merge_probe.py) 和 [range_probe.py](range_probe.py) | 在本机运行的离线地图和距离验证工具 |

使用其他商路总览替换模组时，请停用 Trade Overview Origin Fix。

## 反馈问题

请在 [GitHub Issues](https://github.com/mikiyamu/TradeFix/issues) 中注明游戏构建、文明、起点和终点、启用的模组，以及开关补丁后的差异。分享日志或存档前请检查其中的个人信息。

## 特别致谢

感谢 [cru121](https://github.com/cru121) 在 [civ6-gamecore-reference](https://github.com/cru121/civ6-gamecore-reference/tree/89311d9c22f1fa6b5feb6a00d2d0e000022923de) 中分享《文明 VI》游戏核心参考资料，为本项目分析商路寻路逻辑提供了帮助。
