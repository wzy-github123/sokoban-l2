# Sokoban L2

推箱子游戏 — 运行在 [micropixel](https://github.com/78/micropixel) WASM 游戏框架上，为 [Seeed Wio Tracker L2](https://wiki.seeedstudio.com/) 开发板定制。

![Sokoban](assets/player.png)

## 特性

- **90 关**（全 BFS 验证可解，按最优步数排序，1~85 步难度递增）
- **Kenney CC0 精灵**（墙/箱/角色/地面/目标点，[Kenney Sokoban Pack](https://kenney.nl/assets/sokoban)）
- **箱子变色**（推到目标点自动换精灵颜色）
- **砖墙背景**（程序化生成，暖色调）
- **翻页式关卡选择**（左右滑动，每页 6 关）
- **DEMO 演示**（BFS 预计算最优解，点击逐步回放）
- **无限 UNDO**（悔一步，随时反悔）
- **进度存档**（通关状态持久化，重启不丢）
- **音效**（走步/推箱/到位/通关，四种音调）

## 快速开始

### 前提条件

| 工具 | 安装方式 |
|------|---------|
| micropixel SDK | [micropixel.ai/docs/environment](https://micropixel.ai/docs/environment/) |
| Wio Tracker L2 开发板 | USB 连接电脑 |
| micropixel 固件 | 已刷入设备（见 [固件](#固件烧录)） |

### 编译运行

```bash
git clone https://github.com/wzy-github123/sokoban-l2.git
cd sokoban-l2

# 安装到设备（编译 → 安装 → 启动，一条命令）
micropixel --transport usb --port COM7 run
```

改代码后重跑 `micropixel run` 即可，秒级热更新。

### 操作方式

| 手势 | 功能 |
|------|------|
| 滑动 | 朝该方向走一步 / 推一箱 |
| 点击棋盘某格 | 朝该方向走一步 |
| 点击底栏 `UNDO` | 悔一步 |
| 点击底栏 `DEMO` | 演示最优解法（点击逐步看） |
| 点击底栏 `LIST` | 打开关卡选择 |
| 左右滑动（关卡选择中） | 翻页 |
| 通关后点击屏幕 | 下一关 |

### 自定义关卡

```bash
# 生成 200 关
python gen_levels.py --count 200

# 只要 30 步以上的高难度关
python gen_levels.py --min-moves 30

# 验证现有关卡
python gen_levels.py --verify-only

# 重新编译上机
micropixel --transport usb --port COM7 run
```

## 固件烧录

如果设备还没有 micropixel 固件，先刷入：

```bash
# 下载 micropixel 固件（以 szpi 板为例，同为 ESP32-S3 16MB）
# https://github.com/78/micropixel/releases

python -m esptool --port COM7 --chip esp32s3 write-flash \
  --flash_mode dio --flash_size 16MB --flash_freq 80m \
  0x0 bootloader.bin \
  0x8000 partition-table.bin \
  0x10000 ota_data_initial.bin \
  0x30000 micropixel.bin \
  0x800000 app-store.bin
```

## 项目结构

```
sokoban-l2/
├── main.cpp            ← 游戏主逻辑（~500 行 C++23）
├── levels.inc          ← 90 关数据 + BFS 最优解（自动生成）
├── gen_levels.py       ← 关卡生成器（可自定义数量和难度）
├── app.json            ← 应用清单（ID、标题、屏幕要求、输入需求）
├── micropixel.lock.json← SDK 版本锁定
└── assets/
    ├── manifest.json   ← 资源清单
    ├── wall.png        ← 墙壁精灵（64x64，Kenney CC0）
    ├── crate.png       ← 箱子精灵
    ├── crate_on.png    ← 箱子到位精灵（不同颜色）
    ├── player.png      ← 角色精灵
    ├── ground.png      ← 地面精灵
    ├── goal.png        ← 目标点精灵
    └── background.png  ← 砖墙背景（程序化生成）
```

## 技术细节

- **语言**: C++23，编译到 WebAssembly（WASI SDK）→ AOT（wamrc xtensa）
- **框架**: micropixel SDK 0.20.2
- **目标**: ESP32-S3 (xtensa)，320x240 横屏
- **资源**: Kenney Sokoban Pack (CC0) + 程序化砖墙背景
- **关卡验证**: 每关通过 BFS 求解器验证可解性并记录最优解

## 许可证

- 代码: Apache-2.0
- 精灵: [Kenney](https://kenney.nl) CC0 (公有领域)
- 背景: 程序化生成（无版权）
