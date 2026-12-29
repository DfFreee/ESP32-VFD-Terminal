# 固件架构与源码导航（`firmware/`）

[返回中文首页](../README.md) | [零基础图文复刻指南](../docs/BUILD_GUIDE.md) | [二次开发与硬件魔改指南](../docs/DEVELOPER_GUIDE.md)

本目录是运行在 **ESP32-S3-WROOM-1-N16R8** 上的完整 PlatformIO 嵌入式固件源码。工程设计尽量保持简洁直观：**零外部第三方 `lib_deps` 依赖**（只使用 ESP32 Arduino / ESP-IDF 官方底层组件），代码按职责拆成清晰的 4 层，方便直接阅读和二次修改。

---

## 一图看懂固件整体架构

![固件分层架构与 60Hz 主循环数据流图](../docs/images/firmware_architecture.png)

---

## 固件是怎么跑起来的？

可以把整个固件的工作流程理解为 **「开机安全自检 + 每秒 60 次的主循环」**：

### 1. 开机初始化顺序（`src/main.cpp` 的 `setup()`）
1. **读配置**：从闪存里加载用户的 Wi-Fi、城市、亮度、界面风格和菜单顺序。
2. **启动硬件与安全亮屏**：初始化 I2C（温湿度、实时时钟）、雷达串口、拨轮与蜂鸣器；如果检测到 12V PD 供电已就绪，会严格执行护屏时序——**先拉高灯丝使能脚预热至少 100ms，再开启 75V/50V 高压**，防止损伤 VFD 荧光屏。
3. **后台联网**：异步连接 Wi-Fi、通过 NTP 校时并同步到高精度时钟芯片 `RX8025T`，同时开启内置网页控制台、60FPS 屏幕镜像和 USB 直连通信。

### 2. 日常主循环（`src/main.cpp` 的 `loop()`，约每 16ms 跑一轮）
每一帧按固定顺序干 4 件事：
1. **收输入与网络数据**：检查拨轮和侧键操作、处理来自 Wi-Fi 或 USB 线的遥控指令、接收电脑伴侣推过来的性能监控/音乐频谱/双语歌词数据包。
2. **周期读取传感器**：按固定间隔更新室内温湿度、光敏自动亮度、以及毫米波雷达的「有人/无人」状态（人离开超过设定时间自动息屏，回来瞬间唤醒）。
3. **当前页面往双平面画布画画**：调用当前活动页面的 `render()` 方法，把文字、图表和动画画到一块 `253×63` 的 **2-bit 四级灰度双平面画布（`GfxCanvas`，共 `4,048 B`：`[MSB 2,024 B][LSB 2,024 B]`）**里。
4. **刷上物理屏幕并同步电脑镜像**：把画布通过 SPI2（4MHz）送给 GP1247AI 屏幕点亮；如果电脑端连着实时镜像，顺手把本帧变化的部分压缩发给电脑。

---

## 目录结构与文件速查表

想改某个功能时，直接按下面这张表定位对应文件就行：

### 核心配置（`include/`）
| 文件 | 负责什么 |
| --- | --- |
| `include/board_pins.h` | 整块主板的 GPIO 引脚总表（硬件改板改引脚看这里） |
| `include/app_config.h` | 全局配置结构体、页面 ID 列表、默认参数与存储版本号 |
| `include/fonts_*.h` | 内置点阵英文字库、中文字库与大号数字字库 |
| `include/rhine_boot_tracks.h` | 开机动画帧序列数据 |

### 硬件驱动层（`src/drivers/`）
| 文件 | 负责什么 |
| --- | --- |
| `vfd_gp1247.h/.cpp` | GP1247AI 屏幕 SPI 驱动、2-bit BAM 75Hz 双页交替四级灰度引擎、亮度调节、安全开关灯丝与高压时序 |
| `gfx_canvas.h/.cpp` | `253×63` 2-bit 双平面四级灰度画布（`4,048 B`，`GRAY_0..GRAY_3`、直线、圆弧、裁剪、文字混排） |
| `sensors.h/.cpp` | AHT20 温湿度、RX8025T 实时时钟、GL5528 光敏自动调光 |
| `radar_ld2410.h/.cpp` | HLK-LD2410D 毫米波雷达串口通信、灵敏度参数读写与有人检测 |
| `input_wheel.h/.cpp` / `sw2_button.h` | 三向拨轮与侧键消抖、单击/双击/长按识别 |
| `buzzer.h/.cpp` | 无源蜂鸣器非阻塞旋律播放（多套内置提示音） |
| `custom_card_store.h/.cpp` | 信息面板 4 张自定义卡片与待办事项本地持久化存储 |

### 功能页面层（`src/apps/`）
所有页面统一继承 `app_base.h` 里的 `AppBase` 接口：

| 文件 | 对应屏幕上的页面 |
| --- | --- |
| `app_clock.h/.cpp` / `clock_earth_horizon.h` | 时钟页（立体动态天气时钟、静止同步卫星实时地球、滚动数字、状态标识） |
| `app_briefing.h/.cpp` | 日常简报负一屏（天气、媒体、6 日温度曲线、温湿度、自定义卡片、待办） |
| `app_audio.h/.cpp` | 音乐监测（双语歌词自适应滚动 + 32 段全宽频谱、卷盘动画、音频分析） |
| `app_pcmon.h/.cpp` | 电脑性能监控（CPU/显卡/内存条形图、历史趋势、功耗与双轨网速） |
| `app_pomodoro.h/.cpp` | 番茄专注计时器（可调时长与轮次） |
| `app_inbox.h/.cpp` | 桌面弹窗通知历史中心 |
| `app_dashboard.h/.cpp` | 硬件自检与实时传感器状态页 |
| `app_lab.h/.cpp` | 3D 线条图形演示（`LAB3D`）、8-bit 音乐盒（`AppMusicBox`）与宽屏小游戏（`AppLabGame`） |
| `app_badapple.h/.cpp` | 本地单色 `.vfdv` 视频播放页 |

### 绘图与界面层（`src/ui/`）
| 文件 | 负责什么 |
| --- | --- |
| `m3e_kit.h/.cpp` | 简洁现代风格通用绘图组件（对称圆冒号、圆角卡片、60 秒进度环、花瓣徽章、进度条） |
| `lone_trail_kit.h/.cpp` / `lone_trail_pages.cpp` | 高对比工业风格通用绘图组件（斜纹、网点、进度条、翻页圆点、数字滚轮、扩展菜单） |
| `ui_transition.h/.cpp` / `vfd_tube_fx.h/.cpp` | 开机动画、切页转场、镇流器微闪、单数字雷暴闪电与亮屏/息屏物理光效 |
| `astra_lite.h` | 菜单导航条与顶部弹窗横幅系统 |

### 静态资源（`src/assets/`）
| 文件 | 负责什么 |
| --- | --- |
| `earth_horizon_assets.h` | 256×128 真实地球陆海、城市夜光与静态云层量化阵列（署名见根目录 [NOTICE](../NOTICE)） |

### 网络与通信层（`src/net/`）
| 文件 | 负责什么 |
| --- | --- |
| `web_portal.h/.cpp` / `web_ui_gz.h` | 板端自带的应急配网与设置网页（`:80`）、天气与 B 站数据拉取（含 `wxRefresh=1` 即时刷新）、地球云图更新接口、外部画布、9 路蜂鸣器开关与插件槽 HTTP 接口 |
| `ext_canvas.h` | 外部 2-bit 4 级灰度画布接管管理器（含 5 秒自动超时看门狗与拨轮/侧键事件队列） |
| `plugin_slot.h` | `ota_1` 4MB 离线独立插件槽管理（镜像魔数校验、流式顺序写入、安全切分区引导） |
| `ws_mirror.h/.cpp` | Wi-Fi 60FPS 实时屏幕镜像与零延迟双向遥控（`:81`） |
| `usb_bridge.h/.cpp` | 原生 USB-CDC 60FPS 屏幕镜像、遥控与免 Wi-Fi 读写配置通道 |
| `offload_link.h/.cpp` | 与电脑端伴侣程序的心跳联动与远程启停（UDP `4211`） |

---

## 如何自己编译和烧录固件？

1. 安装 **VS Code** 并在扩展商店安装 **PlatformIO IDE** 插件（或直接使用命令行 `pio`）。
2. 在终端进入本目录执行编译：
   ```bash
   cd firmware
   pio run
   ```
3. 用 USB 线连接主板（全新空白芯片首次刷写请先按住 `SW2 (BOOT)` 再点按 `SW1 (RST)` 进下载模式），执行上传：
   ```bash
   pio run -t upload
   ```
   > 注：`platformio.ini` 已将构建输出 `build_dir` 重定向至系统临时目录（`%TEMP%`），避免污染或臃肿源码目录。
   > 如果你只是想刷现成固件而不改代码，不需要装 PlatformIO，直接从 GitHub Releases 下载 **`GP1247AI_Studio_Portable_v1.2.1.zip`** 或 `VFD_Flasher.exe` 一键刷入 `full.bin` 即可，详细步骤见 [零基础图文复刻指南](../docs/BUILD_GUIDE.md)。

---

## 4 级硬件灰度与三层扩展机制

- **2-bit BAM 75Hz 真四级灰度**：GP1247AI 实测帧同步中断 `VFD_INT` 约 `224–227Hz`。固件使用两块内部显存页（Bank A 权重 `1/3`、Bank B 权重 `2/3`），由独立高优先级任务按 `1:2` 时序以 `0xC0` 命令交替翻页，实现无频闪的 `~75Hz` 四级亮度层次（`L0`–`L3`）。
- **同步卫星实时地球云图**：`POST /api/earth/clouds` 接收 `256×128` 2-bit 打包云层数据（`8,192 B` 原始字节或 Base64），写入 PSRAM 缓冲并在地球地平线表盘上叠加缓飘云层；未推送或断网时自动回退至内置静态云层（署名见根目录 [NOTICE](../NOTICE)）。
- **离线独立插件槽（`ota_1`，4MB）**：`partitions_16mb.csv` 将 `0x10000..0x40FFFF` 划为主固件 `app0`，`0x410000..0x80FFFF` 划为独立插件槽 `ota_1`。主固件与插件之间遵守三重防砖规则（写入前校验魔数与描述符、插件 `setup()` 首行恢复 `app0` 为下次启动分区、Studio 提供 USB 8KB 引导区一键恢复）。示范工程见 [firmware_plugins/life_gray4/](../firmware_plugins/life_gray4/)。
- **延伸阅读**：想新增功能页面或深入了解底层通信协议，请继续阅读 [二次开发与硬件魔改指南](../docs/DEVELOPER_GUIDE.md)。
