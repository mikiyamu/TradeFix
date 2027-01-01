# TradeFix V4.0.0 构建与验证

V4 是修改磁盘上游戏核心的旧版，玩家请改用[创意工坊版](../README.md)。本目录的 [solver.hpp](solver.hpp) 和 [harbor.hpp](harbor.hpp) 由两个版本共用。

使用 Windows x64 和 MinGW-w64 的 64 位 g++。在仓库根目录执行以下 PowerShell 命令，输出到独立的 `build` 目录。重新编译前请退出使用该目录的游戏实例。

```powershell
New-Item -ItemType Directory -Force -Path build | Out-Null
g++ -std=c++17 -O2 -Wall -Wextra -shared -s TradeFix/hook.cpp -o build/TradeFix.dll -lpsapi -static -static-libgcc -static-libstdc++
g++ -std=c++17 -O2 -s -mwindows TradeFix/injector.cpp -o build/injector.exe -static -static-libgcc -static-libstdc++
```

两个产物放在同一目录。安装与卸载需要 Python 3.9 或更高版本，只用标准库，日常运行无需 Python 或编译器。

## 目标版本

Windows《文明 VI：风云变幻》XP2 构建 26595377。开发时使用的 `GameCore_XP2_FinalRelease.dll` 的 SHA-256 如下。

```text
4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8
```

游戏核心由玩家本地安装提供。版本不匹配时请停用补丁。脚本遇到未知哈希会停止写入。发布包用户请按 V4 说明的[安装与使用](https://github.com/mikiyamu/TradeFix/blob/v4.0.0/README.md#安装与使用)或[完整卸载](https://github.com/mikiyamu/TradeFix/blob/v4.0.0/README.md#完整卸载)操作。

## 安装磁盘补丁

完全退出游戏，在仓库根目录打开 PowerShell。将第一行改为实际游戏目录，核对输出的 SHA-256 与上方一致。

```powershell
$game = "D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI"
$core = Join-Path $game 'DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll'
Get-FileHash -LiteralPath $core -Algorithm SHA256
```

在同一窗口执行以下命令。首次安装会在原文件旁创建 `.orig` 备份。脚本会复用已有备份，请先确认它属于当前版本。已安装补丁的文件哈希会改变，无需每次启动都重新安装。

```powershell
python TradeFix/filepatch.py "$core" --in-place
```

按 [V4 说明](https://github.com/mikiyamu/TradeFix/blob/v4.0.0/README.md#安装与使用)配置 Steam 启动选项。不要把 `TradeFix.dll` 复制到游戏的 Expansion2 目录，这可能导致模组加载失败。

## 还原游戏核心

退出游戏并恢复 Steam 启动选项。在上面定义了 `$core` 的窗口中执行以下命令。若游戏已更新或备份缺失，请使用 Steam 验证游戏文件完整性，避免恢复旧版核心。

```powershell
python TradeFix/filepatch.py "$core" --restore
```

## 日志

| 位置 | 如何判断 |
|---|---|
| 启动器旁的 `injector.log` | `injected OK` 表示启动器报告加载成功 |
| 游戏日志目录的 `TradeFix.log` | `TradeFix V4.0.0 (solver, on-disk patch) loaded` 表示 DLL 已加载。首次商路查询出现 `OK: TradeFix wired` 表示磁盘补丁已调用 DLL。首次补回路径会记录 `solve: OK` 和 `route=` 摘要 |

只检查本次启动产生的记录。若启动器日志没有更新，检查 Steam 启动选项和启动器路径。若出现 `not loaded after 300s`，请重启游戏并在 5 分钟内进入《风云变幻》对局。若已加载 DLL，查询商路后仍没有 `wired`，检查游戏核心是否已被 Steam 还原。原版就能找到的路线不会触发 `solve: OK`。

### 运行中切换日志

当前 V4.0.0 在有日志请求时约每 0.5 秒重新检查一次标记文件。游戏启动时可能清理日志目录。请在启动后、复现问题前打开 `%LOCALAPPDATA%\Firaxis Games\Sid Meier's Civilization VI\Logs`，按下表创建空文件，注意不要带 `.txt` 后缀。两个文件都存在时 verbose 优先。删除两个标记可恢复 quiet。启动行的 `log=` 只反映加载时的状态。

| 标记文件 | 记录内容 |
|---|---|
| 无 | quiet 记录首次成功补回、坐标差绝对值之和至少为 4 的原版搜索，以及异常邻接等诊断 |
| `TradeFix.normal` | 额外记录每次成功补回的路线和摘要 |
| `TradeFix.verbose` | 再加入短距离原版搜索等详细记录 |

### 如何读一次商路查询

V4.0.0包含实验性的[葡萄牙双向港口接驳](../TradeLab/PortugalHarbor.md#双向港口接驳复测)。它按 XP2 搜索参数识别禁陆路、初始和陆路距离均为 3、海路至少 45、目的地接驳距离为 3 的查询。改变这些参数的模组可能影响识别。命中时即使在 quiet 下也记录 `harbor: endpoint transfer` 及补回路径。这条日志表示补丁返回了候选路线，仍需检查游戏是否允许派出。

- `GP ... ok` 表示原版搜索成功。`GP ... FAIL` 表示原版搜索失败，之后补丁仍可能找到路线。缓存命中时可能没有新的 GP 记录。
- `solve: OK` 表示补丁找到了候选路线。其下的 `path` 从终点往起点打印，和地图监测模组在 `Lua.log` 中打印的方向相反。quiet 下没有后续摘要也不能排除再次补回。
- `reject non-hex child` 或 `reject inconsistent child` 表示补丁丢弃了不符合六边形邻接规则或坐标与节点表不一致的候选。此消息本身不能证明最终商路跳格。

复现后、下次启动前保存同一局的 `TradeFix.log` 和 `Lua.log`。若预览和派出后的路线不同，按[运河对照说明](../TradeLab/PortugalCanalSide.md#实机对照与跳格复查)比较同一城市对的逐格记录。

以商人实际能否建立并沿路线移动作为最终验收依据。参见[测试与复现](../docs/testing.md)。
