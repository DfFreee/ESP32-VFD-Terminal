# GP1247AI 桌面 VFD 荧光屏多功能终端

**简体中文** | [English](README_EN.md) | [图文复刻指南](docs/BUILD_GUIDE.md) | [固件架构](firmware/README.md) | [二次开发指南](docs/DEVELOPER_GUIDE.md) | [实机视频 (B站)](https://b23.tv/fMRJmNO)

> **交流与讨论**
>
> - **实机演示视频**：[【[全开源] 一款拥有完整生态的桌面级 VFD 终端 - 哔哩哔哩】](https://b23.tv/fMRJmNO)
> - **DIY 复刻交流 QQ 群**：`1108119652`（欢迎来交流打板焊接、固件玩法与自定义插件！）

> **关于本项目**
>
> 本项目的初衷，一方面是想亲手做一台属于自己的 VFD 桌面终端，另一方面也是想探索「多 Agent 协作」模式，测试借助 AI 能否完成一个软硬件项目从零到一的搭建与维护。
>
> 本项目由我与 **Gemini 4 Neon、Gemini 4 Helium、Gemini 4 Hydrogen、DeepSeek V4.1 Flash** 共同完成：我负责硬件电路设计与焊接，AI Agent 负责软件开发与外壳设计。
>
> 由于是个人兴趣驱动的业余作品，项目难免有不够完善之处，后续更新和维护也可能不够及时，欢迎交流指正，敬请谅解。

> 一块放在电脑桌上的 505nm 蓝绿真空荧光屏小终端：平时当高颜值时钟和天气站，听歌时自动同步双语点阵歌词和 32 段跳动频谱，打游戏或跑程序时看电脑性能与网速曲线，有新消息还会弹窗响铃提醒；人走自动息屏，人来自动点亮。

本项目从硬件原理图/PCB、双层亚克力与 3D 打印外壳、ESP32-S3 固件、Windows 后台数据同步到桌面控制软件全部开源，拿回去就能直接打板焊接、一键刷机上手。

---

## 效果展示

- **实机视频**：[【[全开源] 一款拥有完整生态的桌面级 VFD 终端 - 哔哩哔哩】](https://b23.tv/fMRJmNO)

### 实物图（暂未装外壳）
| 正面（GP1247AI 荧光玻璃屏） | 背面（PCB1 V2.2 主板） |
| :---: | :---: |
| ![实物正面](docs/images/hardware_front_real.jpg) | ![实物背面](docs/images/hardware_back_real.jpg) |

### 板端应急 WebUI 与桌面端 GP1247AI Studio 对比
![WebUI 与桌面端 Studio 对比](docs/images/webui_vs_studio_compare.jpg)

### 高对比工业风格界面（75Hz 真四级硬件灰度）
![工业风格界面效果](docs/images/industrial_ui_preview.png)

### 简洁现代风格界面（75Hz 真四级硬件灰度）
![简洁现代风格界面效果](docs/images/modern_ui_preview.png)

### 双语点阵歌词 + 全宽 32 段音乐频谱
![音乐歌词与频谱效果](docs/images/lyrics_spectrum_preview.png)

### 三层开源插件生态（原生 4 级画布直推 + 4MB 离线独立插件槽）
![三层开源插件生态效果](docs/images/plugin_ecosystem_preview.png)

### 配套双层亚克力面板 + 15° 3D 打印底座
![外壳结构预览](enclosure/enclosure_preview_sheet.png)

---

## 核心功能与亮点

跟常见的 LCD / OLED 小屏不同，**Futaba GP1247AI** 是一块真正的 **253×63 单色真空荧光屏（VFD）**——自发光、视角极广、纯黑背景配复古 505nm 蓝绿荧光，放在桌面上质感独特。

### 1. 独立运行（不连电脑也能用）
- **75Hz 原生 4 级硬件灰度光影**：利用 GP1247AI 内部双页显存交替刷新与 2-bit 调制，实现无频闪的四级亮度层次（`L0`–`L3`）；支持复古荧光管物理启辉、老式镇流器微闪、单数字雷暴闪电与柔和息屏/亮屏过渡。
- **双风格多表盘体系（支持断电记忆）**：开机连上 Wi-Fi 自动对时，主板带高精度时钟芯片与纽扣电池，拔电不丢时间：
  - **简洁现代风（4 款表盘）**：立体天气时钟 / 极简 60 秒圆环时钟 / 现代桌面综合看板 / 同步卫星实时地球。
  - **高对比工业风（3 款表盘）**：机械翻页时钟 / 同步卫星实时地球 / 工业风桌面综合看板。
  - 其中**静止同步卫星实时地球**按本地时区锁定观测经线，可联动 5 颗公开气象卫星实时云图，断网自动回退内置云层。
- **实时天气与多日预报**：在电脑端或网页里搜索城市即可切换，支持保存后立即触发天气刷新，显示当前温度、天气状况和未来 6 天高低温曲线。
- **室内环境监测与自动调光**：板载温湿度传感器与光敏电阻，屏幕亮度随房间明暗平滑调节。
- **人在亮屏、人走息屏**：板载 24GHz 毫米波雷达，静止敲键盘也能稳定感应人在，离开后自动息屏保护荧光屏寿命。
- **9 路独立蜂鸣器事件开关**：可按按键音、启辉音效、雷声、切页、番茄钟、久坐提醒、通知弹窗、游戏音效等 9 类事件分别开启或静音（支持「全部开启 / 仅留重要提醒 / 全静音」预设）。
- **番茄专注、日常简报与小游戏**：内置番茄专注计时器、日常简报看板（天气、媒体、6 日趋势、4 张自定义信息卡、待办清单）、硬件自检仪、3D 线条演示、8-bit 音乐盒、宽屏小游戏与本地单色视频播放。

### 2. 连接 Windows 电脑后的联动玩法
- **10×10 纯点阵双语歌词 + 32 段全宽频谱**：自动识别电脑正在放的歌，采用纯点阵汉字渲染防粘连、防削头，支持中/英/日/韩混排；快歌超长句按 LRC 真实时长自适应滚动，黑胶视图支持 360° 独立平滑卷盘。
- **电脑性能监控**：把 CPU、显卡、内存占用率、真实硬件温度、风扇转速以及双轨上传/下载网速曲线投到屏幕上。
- **桌面通知转发弹窗**：微信、QQ、系统提醒或自定义脚本告警自动弹窗并播放提示旋律。

### 3. 配套桌面控制软件：GP1247AI Studio（v1.2.1）
- **USB / Wi-Fi 双模式连接**：插 USB 线免配网直享 **60FPS 真四级灰度实时镜像**与鼠标遥控；Wi-Fi 模式点击自动扫描即可自动发现局域网设备。
- **可视化编排与管理**：拖拽菜单排序、一键热切双风格与 4 级灰度/1-bit 模式、搜索城市天气、管理 4 张自定义卡片与待办、一键配置 9 路蜂鸣器开关、一键导出脱敏 JSON 备份。
- **后台伴侣托管**：性能监控、音频频谱、双语歌词、通知转发全部内置于「电脑联动」页，关窗自动缩进系统托盘。
- **一键 USB 刷机与视频转码**：「刷机与视频」页内置完整固件与刷机工具，默认保留 Wi-Fi 和全部个人设置；支持拖入 MP4/WebM 本地转码并上传播放，也支持一键上传 `cn10_gb2312.bin` 2.5 万字离线扩展字库。
- **三层开源插件生态**：
  1. **Studio 本地卡片插件（`studio/plugins/cards/`）**：零编译通过 HTTP JSON 或单文件脚本扩展自定义卡片（随包附 3 个示范插件）。
  2. **原生 4 级灰度画布直推与按键回传（`/v1` Open API）**：在 `http://127.0.0.1:41740/v1` 推送 `253×63` 4 级灰度画面并接收拨轮/侧键事件（附零依赖 Python 贪吃蛇示范 `studio/examples/vfd_snake_gray4.py`）。详见 [studio/OPEN_API.md](studio/OPEN_API.md)。
  3. **4MB 离线独立插件槽（`ota_1` + `firmware_plugins/`）**：通过 USB 或 Wi-Fi 上传运行大型离线独立固件；内置三重防砖回滚机制（启动校验 + 插件首行自动恢复主固件启动标记 + Studio USB 一键 8KB 恢复引导区），长按侧键或重启即可回到主系统（附 4 级灰度生命游戏示范 `firmware_plugins/life_gray4/`）。

---

## 硬件配置一览（PCB1 V2.2）

| 部件 | 选用型号 | 作用 |
| --- | --- | --- |
| 主控模块 | **ESP32-S3-WROOM-1-N16R8** | 16MB 闪存 + 8MB 内存，Wi-Fi + 原生 USB |
| 荧光显示屏 | **Futaba GP1247AI** | 253×63 单色 505nm 真空荧光屏 |
| 供电架构 | **CH224A + TPS54302 + WRB1205S-3WR3 + LM3478** | Type-C PD 取电 + 降压 + 隔离灯丝供电 + VFD 高压升压 |
| 人体存在雷达 | **HLK-LD2410D** | 24GHz 毫米波雷达，静态人在检测自动亮/息屏 |
| 温湿度 & 时钟 | **AHT20 + RX8025T（CR1220 电池）** | 室内温湿度采集、断电精准走时 |
| 光敏 & 交互 | **GL5528 + WS-001 三向拨轮 + 侧键 + MLT-7525** | 自动调光、单手拨轮切页确认、蜂鸣器提示音 |

> 完整嘉立创 EDA 工程、BOM、交互式焊接对照表、芯片手册及手焊避坑贴士见 [hardware/README.md](hardware/README.md)。
> **特别提醒**：无源蜂鸣器 `BZ1`（MLT-7525）请务必在贴片回流焊完成后**最后手工焊接**，切勿上加热台；VFD 高压区约 50V–75V，通电调试注意安全。

---

## 后续硬件规划（Future）

后续硬件改版计划在保留 V2.2 全部功能的基础上，重点补齐两项实用电源与保护能力：

1. **12V DC 圆口直入 + 保留 USB 串口通信与刷机共存**
   - 增加独立 12V DC 圆口供电输入，采用双路防倒灌 OR-ing 供电架构：12V DC 优先经肖特基或理想二极管接入主母线，USB-C `VBUS` 支路串联背靠背 P-MOS 负载开关；
   - 检测到 12V DC 插入时，硬件自动切断 USB 功率通路，杜绝 12V 倒灌损坏电脑主板，同时完整保留 `D+/D-/GND` 数据线，实现「**12V DC 满血点亮 + USB 60FPS 实时镜像 / 串口调试 / 刷机**」完全共存；
   - 将高压/灯丝解锁门禁由单一 PD 信号升级为主母线 `>= 10.5V` 硬件欠压锁定：仅插电脑 5V 时依然自动锁定高压，插 12V DC 或 12V PD 均可自动解锁亮屏。
2. **突然拔电安全下电保护（Power-Loss Protection）**
   - 在防倒灌二极管前端增加掉电检测电路（阈值约 `9.5–10V`），配合逻辑端储能电容（维持 `30–80ms` 工作时间）；
   - 在突然拔掉电源线瞬间，由硬件与中断联动自动走完 VFD 标准安全下电时序：**先发送全灭停扫描指令 → 硬件关断 LM3478 并触发主动泄放电路，在数十毫秒内抽干 75V 阳极 / 50V 栅极电解电容余电 → 最后再关断灯丝供电**；
   - 彻底消除直接拔电时屏幕上残留的高亮闪烁亮线，并有效延长荧光屏阴极寿命。

---

## 仓库目录结构

```text
├── hardware/           # 硬件资料（嘉立创 EDA 工程、BOM、芯片手册、焊接指南，CC-BY-NC-SA 4.0）
├── enclosure/          # 配套外壳与底座（2mm 亚克力激光切割 DXF + 15° 3D 打印底座 STL，CC-BY-NC-SA 4.0）
├── firmware/           # ESP32-S3 主固件源码（PlatformIO 工程，MIT）
├── firmware_plugins/   # ota_1 4MB 离线独立插件示范工程（含 4 级灰度生命游戏，MIT）
├── companion/          # Windows 后台伴侣源码（歌词/频谱/性能/通知，MIT）
├── studio/             # GP1247AI Studio 桌面控制软件源码、卡片插件与开放接口（MIT）
├── docs/               # 图文复刻指南、二次开发指南与渲染展示图
│   ├── BUILD_GUIDE.md
│   ├── DEVELOPER_GUIDE.md
│   └── images/
├── NOTICE              # 第三方地球贴图、卫星云图与字体版权署名声明
├── LICENSE             # 软件开源协议（MIT）
├── README.md
└── README_EN.md
```

---

## 新手从零上手步骤

1. **打板焊接**：导入 [ProPrj_GP1247AI_VFD_V2.2.epro2](hardware/eda/ProPrj_GP1247AI_VFD_V2.2.epro2) 导出制板文件，按 [BOM 表](hardware/bom/BOM_GP1247AI_PCB1_V2.2.xlsx) 备料；从 GitHub **Releases** 下载 `Interactive_BOM_PCB1_V2.2.zip` 解压后打开 HTML 对照焊接。先测通各路电压正常无短路后再焊 GP1247AI 荧光屏。
2. **解压即用桌面软件（内置完整固件与刷机工具）**：从 **Releases** 下载 **`GP1247AI_Studio_Portable_v1.2.1.zip`**，解压后双击 **`GP1247AI_Studio.exe`**。
   - 便携包内 `resources/flasher/` **已内置完整镜像 `VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin`** 与 `esptool.exe`，也可单独下载配合 `VFD_Flasher.exe` 刷机。
   - 首次刷写全新空白芯片选择完整写入；后续升级默认保留 Wi-Fi、天气、卡片与 9 路蜂鸣器设置。
3. **上传扩展中文字库（推荐）**：从 **Releases** 下载 **`cn10_gb2312.bin`**（2.5 万字点阵汉字），在 Studio「刷机与视频」页一键上传即可告别生僻字/日韩文方块。
4. **体验离线独立插件**：Releases 中的 `GP1247AI_Plugin_GameOfLife_4Gray.bin` 已内置于便携包 `plugins/ota_apps/`，写入 `ota_1` 插件槽后，在设备「**扩展模块 → 启动插件槽**」进入，长按侧键或重启回到主系统。

---

## 自己从源码编译（可选）

- **编译主固件**（PlatformIO）：
  ```bash
  cd firmware
  pio run
  ```
- **编译离线独立插件示范**（详见 [firmware_plugins/life_gray4/README.md](firmware_plugins/life_gray4/README.md)）：
  ```bash
  cd firmware_plugins/life_gray4
  pio run
  ```
- **编译桌面软件**（Node.js 20+ 与 Rust）：
  ```bash
  cd studio
  npm install
  npm run build
  cd src-tauri
  cargo build --release
  ```
- **独立运行伴侣脚本**：详见 [companion/README.md](companion/README.md)。

---

## 致谢与声明

- 感谢开源项目与字体：`React`、`Vite`、`Tauri`、`Tailwind CSS`、`lucide-react`、`sonner`、`cmdk`、`@dnd-kit`、`@number-flow/react`、`react-dropzone`、`@floating-ui/react`、`Montserrat`（SIL OFL）、`JetBrains Mono`（SIL OFL）、`LibreHardwareMonitor`。
- **地球贴图、卫星云图与字体署名**：详见 [NOTICE](NOTICE)。包括 NASA Blue Marble / Black Marble（Public Domain）、**Solar System Scope — 2K Earth Clouds（[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，已下采样量化为 256×128 2-bit 阵列）**、NASA GIBS / EUMETSAT 公开气象卫星云图、以及 Fusion Pixel 10×10 缝合像素字库（SIL OFL 1.1）。
- **同人视觉声明**：内置高对比工业风格界面为非商业性质的同人视觉致敬设计，相关原创设定与商标均归原版权方所有；本项目仅作个人开源学习与 DIY 交流使用。

---

## 开源协议

- **软件源码（`firmware/`、`firmware_plugins/`、`companion/`、`studio/`）**：**[MIT License](LICENSE)**（Copyright © 2026 DfFreee）。
- **硬件与外壳资料（`hardware/`、`enclosure/`，含原理图、PCB、BOM、交互式 BOM、亚克力 DXF 及 3D 打印 STL）**：**[CC-BY-NC-SA 4.0](hardware/LICENSE)**。欢迎个人学习、复刻及非商业二次修改，请保留原作者署名并禁止未经授权的商业售卖。
