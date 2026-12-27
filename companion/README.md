# GP1247AI PC 伴侣后台套件

本目录包含运行在 Windows 电脑上的后台数据采集与推送源码，负责把电脑的实时状态传给桌面上的 VFD 终端。

> 提示：普通用户直接下载使用便携版 **GP1247AI Studio** 即可，软件内部已经集成并自动托管这些后台服务，无需手动配置命令行。本说明主要面向希望从源码运行或二次开发的玩家。

---

## 包含哪些服务？

1. **电脑性能监控（`services/pc_monitor_sender.py` + `services/vfd_sensors.cs`）**
   - 通过 UDP `4210` 实时推送 CPU、显卡、内存占用率，以及上传/下载网速。
   - 配合可选管理员权限运行的传感器辅助程序（基于 LibreHardwareMonitor），可读取真实的 CPU 温度与风扇转速。
2. **音乐频谱与实时双语歌词（`services/vfd_audio_sender.cs` + `services/smtc_lyrics.py`）**
   - 实时采集系统正在播放的音频并生成 32 段频谱动画（UDP `4214`）。
   - 自动读取 Windows 正在播放的曲目信息与同步歌词，支持中/英/日/韩混排和双语翻译；遇到超长歌词会根据本句演唱时长自动匹配滚动速度，保证唱完前完整显示。
   - 内置开源字体 Montserrat（SIL OFL 1.1），缺失时自动回退至系统字体。
3. **系统通知转发与自定义提醒（`vfd_companion.py` / `watchers/win_notify.py` / `vfd_notify.py`）**
   - 只读监听 Windows 系统通知，支持按软件白名单/黑名单过滤并转发到 VFD 屏幕弹窗，遇到设备离线会自动缓存并在恢复后补发。
   - 附带一行命令行推送小工具 `vfd_notify.py`，方便自己在脚本里随手发提醒。
4. **轻量传统托盘程序（`src/VFD_Companion_Tray.cs`）**
   - 如果不想运行完整图形界面的 GP1247AI Studio，也可以用系统自带的 .NET Framework 编译器（`build_tray.ps1`）编译出纯托盘版后台程序。

---

## 从源码运行

### 1. 准备配置文件
复制 `config.example.json` 为同目录下的 `config.json`（`config.json` 已被 `.gitignore` 忽略，切勿把个人密码、Cookie 或密钥提交到公开仓库）：

```jsonc
{
  "vfd_ip": "vfd.local",       // 默认自动通过局域网域名查找，也可直接填设备 IP
  "timeout_sec": 3.0,
  "notify_bridge": {
    "enabled": true,
    "poll_interval_sec": 1.0,  // 通知检测间隔（秒）
    "cooldown_sec": 3.0,       // 相同内容防刷屏间隔
    "allow_apps": [],          // 留空表示除黑名单外全部放行
    "ignore_apps": ["Windows.SystemToast.SecurityAndMaintenance", "Microsoft.Windows.Shell"]
  }
}
```

### 2. 常用命令
```bat
:: 启动通知转发服务
python vfd_companion.py

:: 仅在终端测试打印，不推送到设备
python vfd_companion.py --dry-run

:: 手动发送一条测试弹窗
python vfd_notify.py "测试提醒" "这是一条来自电脑的通知" --priority 1 --melody 1

:: 运行歌词推送（需安装 pillow 以及 winrt 或 winsdk）
python services/smtc_lyrics.py --host vfd.local

:: 运行电脑性能监控
python services/pc_monitor_sender.py --host vfd.local
```

### 3. 编译 C# 辅助程序（仅需 Windows 自带 .NET Framework 4.8）
```powershell
powershell -ExecutionPolicy Bypass -File build_tray.ps1
```

---

## 开源协议

本目录软件源码采用 [MIT License](../LICENSE)。字体文件 `fonts/Montserrat-*.ttf` 遵循 `fonts/OFL-Montserrat.txt`（SIL OFL 1.1）。
