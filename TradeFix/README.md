# TradeFix V4-dev 构建与验证

使用 Windows x64 和 MinGW-w64 的 64 位 g++。在仓库根目录执行以下 PowerShell 命令，输出到独立的 `build` 目录。重新编译前请退出使用该目录的游戏实例。

```powershell
New-Item -ItemType Directory -Force -Path build | Out-Null
g++ -std=c++17 -O2 -Wall -Wextra -shared -s TradeFix/hook.cpp -o build/TradeFix.dll -lpsapi -static -static-libgcc -static-libstdc++
g++ -std=c++17 -O2 -s -mwindows TradeFix/injector.cpp -o build/injector.exe -static -static-libgcc -static-libstdc++
```

两个产物放在同一目录。首次安装还需要 Python 和 Capstone，日常运行无需 Python 或编译器。

## 目标版本

Windows《文明 VI：风云变幻》XP2 构建 26595377。开发时使用的 `GameCore_XP2_FinalRelease.dll` 的 SHA-256 如下。

```text
4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8
```

游戏核心由玩家本地安装提供。版本不匹配时请停用补丁。脚本遇到未知哈希时可能只打印警告并继续写入，请先核对原文件。

## 安装磁盘补丁

完全退出游戏，在仓库根目录打开 PowerShell。将第一行改为实际游戏目录，核对输出的 SHA-256 与上方一致。

```powershell
$game = "D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI"
$core = Join-Path $game 'DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll'
Get-FileHash -LiteralPath $core -Algorithm SHA256
```

在同一窗口执行以下命令。首次安装会在原文件旁创建 `.orig` 备份。脚本会复用已有备份，请先确认它属于当前版本。已安装补丁的文件哈希会改变，无需每次启动都重新安装。

```powershell
python -m pip install capstone
python TradeFix/filepatch.py "$core" --in-place
```

按[根目录说明](../README.md#v4-dev-安装与停用)配置 Steam 启动选项。不要把 `TradeFix.dll` 复制到游戏的 Expansion2 目录，这可能导致模组加载失败。

## 还原游戏核心

退出游戏并恢复 Steam 启动选项。在上面定义了 `$core` 的窗口中执行以下命令。若游戏已更新或备份缺失，请使用 Steam 验证游戏文件完整性，避免恢复旧版核心。

```powershell
python TradeFix/filepatch.py "$core" --restore
```

## 日志

| 位置 | 如何判断 |
|---|---|
| 启动器旁的 `injector.log` | `injected OK` 表示启动器报告加载成功。该行仍有旧版 watchdog 提示，V4 已移除 watchdog |
| 游戏日志目录的 `TradeFix.log` | `TradeFix V4-dev (solver, on-disk patch) loaded` 表示 DLL 已加载。首次商路查询出现 `OK: TradeFix wired` 表示磁盘补丁已调用 DLL。首次补回路径会记录 `solve: OK` 和 `route=` 摘要 |

只检查本次启动产生的记录。若启动器日志没有更新，检查 Steam 启动选项和启动器路径。若出现 `not loaded after 300s`，请重启游戏并在 5 分钟内进入《风云变幻》对局。若已加载 DLL，查询商路后仍没有 `wired`，检查游戏核心是否已被 Steam 还原。原版就能找到的路线不会触发 `solve: OK`。

在资源管理器中打开 `%LOCALAPPDATA%\Firaxis Games\Sid Meier's Civilization VI\Logs`。需要排查时，在该目录中创建空文件 `TradeFix.normal` 记录每条恢复的路线，或创建 `TradeFix.verbose` 查看逐次搜索记录。移除这两个标记文件后恢复默认日志级别。

以商人实际能否建立并沿路线移动作为最终验收依据。参见[测试与复现](../docs/testing.md)。
