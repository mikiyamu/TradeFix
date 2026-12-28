# 测试与复现

## 不启动游戏的检查

在仓库根目录执行。使用 Python 3.10 或更新版本，确保命令行能找到 `texlua`。

```powershell
python tests/check.py
```

默认检查模组清单引用的文件，并运行商人诊断、总览起点、罗马及葡萄牙监测的模拟测试。它不读取玩家存档。

## 使用本机游戏核心离线回放

额外安装 [Python 依赖](../tests/requirements.txt)。将环境变量设置为本机已安装的 [XP2 对应版本](../TradeFix/README.md) 文件。下面路径仅为示例。

```powershell
python -m pip install -r tests/requirements.txt
$env:CIV6_XP2_DLL = "D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI\DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll"
python tests/check.py --xp2
```

额外检查距离边界和多标签搜索结果。回放在合成地形上执行，验证搜索失败后能找回路线，且游戏的路径复制函数能按顺序读出它。实机建路需单独验证。

## 实机验收

1. 按[测试包说明](../TradeLab/combined_guide.txt)安装两张地图和首回合存档。初次对比时保留相同的游戏版本及模组组合。
2. 分别在关闭和开启补丁时加载同一存档。先看目标是否可选，再建立商路并观察商人移动。每次切换补丁均完全退出游戏。
3. 罗马重点检查第 12 行和第 22 行，两名商人分别读档测试。第 18 行没有有效补给，应保持不可达。葡萄牙第 10 行应能从里斯本沿 7 格路线抵达目标。
4. 再次读档，检查同一城市对的路径长度是否稳定。如需排查，可查看监测模组写入 `Lua.log` 的 `TLROME`、`TLPT` 和 `PTROUTE` 记录。

[返回首页](../README.md)
