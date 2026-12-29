# GP1247AI PC 伴侣后台套件

本目录包含运行在 Windows 电脑上的后台数据采集与推送源码，负责把电脑的实时状态传给桌面上的 VFD 终端。

> 提示：普通用户直接下载使用便携版 **GP1247AI Studio（v1.2.1）** 即可，软件内部已经集成并自动托管这些后台服务，无需手动配置命令行。本说明主要面向希望从源码运行或二次开发的玩家。

---

## 包含哪些服务？

1. **电脑性能监控（`services/pc_monitor_sender.py` + `services/vfd_sensors.cs`）**
   - 通过 **UDP `4210`** 实时推送 CPU、显卡、内存占用率、真实温度、风扇转速以及双轨上传/下载网速。
   - 配合可选管理员权限运行的传感器辅助程序（基于 LibreHardwareMonitor），无真实传感器时绝不伪造假温度。
2. **音乐频谱与实时双语歌词（`services/vfd_audio_sender.cs` + `services/smtc_lyrics.py`）**
   - `vfd_audio_sender.exe`（由 `services/vfd_audio_sender.cs` 编译）通过 WASAPI 环回实时采集系统播放音频，生成 **32/128 段频谱** 经 **UDP `4214`** 推送。
   - `smtc_lyrics.py` 读取 Windows 媒体会话与同步歌词，使用 **`fonts/cn10_gb2312.bin`（10×10 纯像素点阵汉字）** 与 **`fonts/Montserrat-*.ttf`** 渲染防粘连、防削头的双语歌词与黑胶三行滚动歌词；超长快歌句自动按 LRC 剩余时长计算滚动速度。
3. **系统通知转发与自定义提醒（`vfd_companion.py` / `watchers/win_notify.py` / `vfd_notify.py`）**
   - 只读监听 Windows 系统通知，支持白名单/黑名单过滤并转发弹窗，设备离线自动缓存补发。
   - 附带一行命令行推送工具 `vfd_notify.py`。
4. **轻量传统托盘程序（`src/VFD_Companion_Tray.cs`）**
   - 不想运行完整图形界面 Studio 时，可使用 `build_tray.ps1` 编译出纯托盘版后台程序。

---

## UDP 帧格式速查（便于移植 Linux / macOS）

所有伴侣 UDP 包（端口 `4210` / `4211` / `4214`）统一采用以下轻帧封装：

```text
[0] 0xAA   [1] 0x55   [2] type   [3] lenL   [4] lenH   [5..5+len-1] payload   [5+len] crc8
```

- **UDP `4210`**：PC 性能监控帧（CPU/GPU/RAM/温度/风扇/双轨网速）
- **UDP `4211`**：伴侣在线心跳与远程启停协同通道
- **UDP `4214`**：音频与歌词通道
  - `0x02`：频谱（32B 或 128B，可选末尾 2B 左右声道 VU）
  - `0x03`：纯文本歌词兜底
  - `0x05`：1-bit 预光栅化歌词条（`flags`, `scrollPps`, `widthLE`, `height`, MSB-left 行像素）
  - `0x07`：媒体元信息（播放状态/进度/总时长/回传端口/歌名/歌手）
  - `0x08`：黑胶三行滚动歌词（PackBits RLE 压缩）

---

## 从源码运行

### 1. 准备配置文件与 Python 依赖
复制 `config.example.json` 为同目录 `config.json`（已 `.gitignore`，请勿提交个人密钥）：

```bash
pip install pillow psutil winrt-Windows.Media.Control winrt-Windows.Foundation winrt-Windows.Foundation.Collections
```
（如环境无 `winrt` 包，亦可回退使用 `winsdk`。）

### 2. 常用命令
```bat
:: 启动通知转发服务
python vfd_companion.py

:: 仅终端测试打印，不推送到设备
python vfd_companion.py --dry-run

:: 手动发送一条测试弹窗
python vfd_notify.py "测试提醒" "这是一条来自电脑的通知" --source MyScript --priority 1 --melody 1

:: 运行实时双语歌词推送
python services/smtc_lyrics.py --host vfd.local

:: 运行电脑性能监控
python services/pc_monitor_sender.py --host vfd.local
```

### 3. 编译 C# 辅助程序（仅需 Windows 自带 .NET Framework 4.8）
```powershell
powershell -ExecutionPolicy Bypass -File build_tray.ps1
```
> **前置依赖提醒**：编译 `vfd_sensors.exe` 之前，请先将 **`LibreHardwareMonitorLib.dll`** 与 **`System.Text.Json.dll`**（及其依赖）放入 `services/sensors/` 目录。

---

## 开源协议

本目录软件源码采用 [MIT License](../LICENSE)。字体文件 `fonts/Montserrat-*.ttf` 遵循 `fonts/OFL-Montserrat.txt`（SIL OFL 1.1）。
