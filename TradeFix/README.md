# TradeFix V4-dev 构建与验证

使用 Windows x64 和 MinGW-w64 的 64 位 g++。在仓库根目录执行以下 PowerShell 命令，输出到独立的 `build` 目录。重新编译前请退出使用该目录的游戏实例。

```powershell
New-Item -ItemType Directory -Force -Path build | Out-Null
g++ -std=c++17 -O2 -Wall -Wextra -shared -s TradeFix/hook.cpp -o build/TradeFix.dll -lpsapi -static -static-libgcc -static-libstdc++
g++ -std=c++17 -O2 -s -mwindows TradeFix/injector.cpp -o build/injector.exe -static -static-libgcc -static-libstdc++
```

两个产物放在同一目录，按[安装说明](../README.md)填写 Steam 启动项。常规运行无需 Python 或编译器。

## 目标版本

Windows《文明 VI：风云变幻》XP2 构建 26595377。开发时使用的 `GameCore_XP2_FinalRelease.dll` 的 SHA-256 如下。

```text
4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8
```

游戏核心由玩家本地安装提供。版本不匹配时请停用补丁。

## 日志

| 位置 | 如何判断 |
|---|---|
| 启动器旁的 `injector.log` | `injected OK` 表示 DLL 已加载 |
| 游戏日志目录的 `TradeFix.log` | 当前开发版会记录 `V4-dev solver patch applied`。首次补回路径会记录 `solve: OK` 和 `route=` 摘要 |

在资源管理器中打开 `%LOCALAPPDATA%\Firaxis Games\Sid Meier's Civilization VI\Logs`。需要排查时，在该目录中创建空文件 `TradeFix.normal` 记录每条恢复的路线，或创建 `TradeFix.verbose` 查看逐次搜索记录。移除这两个标记文件后恢复默认日志级别。

以商人实际能否建立并沿路线移动作为最终验收依据。参见[测试与复现](../docs/testing.md)。
