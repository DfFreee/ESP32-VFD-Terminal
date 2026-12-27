# GP1247AI Studio 桌面控制软件

**GP1247AI Studio** 是为 GP1247AI 桌面 VFD 终端打造的开源控制中心，使用 **React + TypeScript + Tailwind CSS + Tauri（Rust）** 构建，支持打包成轻量免安装的 Windows 桌面程序。

---

## 主要功能

- **实时屏幕镜像与遥控**：支持 **USB 直连** 或 **Wi-Fi 连接**，60FPS 同步显示 VFD 画面，可直接在电脑上点按虚拟拨轮和侧键。
- **局域网自动发现**：点击自动扫描即可找出局域网里的设备 IP，免去翻路由器后台的麻烦。
- **页面编排与自定义内容**：拖拽调整主菜单页面顺序、切换界面风格、设置城市天气、配置 4 张自定义信息卡片（支持 B 站粉丝、GitHub 仓库、倒数日、电脑状态、自定义 JSON 接口等）以及管理待办清单。
- **内置后台伴侣管理**：一键启停电脑性能监控、音频频谱、实时双语歌词和桌面通知转发，关闭主窗口可缩进系统托盘持续在后台运行。
- **硬件在线调试与开放接口**：实时调整毫米波雷达灵敏度、光敏亮度曲线、温湿度校准、蜂鸣器试听、弹窗测试，并内置本地 HTTP 接口方便二次开发（详见 [OPEN_API.md](OPEN_API.md)）。
- **一键 USB 刷机与视频转码**：直接选择固件包刷写（默认跳过配置区保留 Wi-Fi 设置，也支持整片擦除救砖）；拖入 MP4/WebM 视频即可在本地转码并上传到 VFD 播放。
- **配置一键备份与恢复**：导出/导入脱敏 JSON 配置文件，换主板或分享设置只需几秒。

---

## 本地开发与构建

```bash
cd studio

# 1. 安装前端依赖
npm install

# 2. 运行前端单元测试与构建
npm test
npm run build

# 3. 浏览器开发预览模式
npm run dev

# 4. 构建 Windows 原生桌面程序（需安装 Rust 工具链）
cd src-tauri
cargo test --lib
cargo build --release
```

> 提示：打包带内置刷机功能的便携版时，请将 `esptool.exe` 与官方 `VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin` 放入便携包的 `resources/flasher/` 目录中。

---

## 开源协议

本目录软件源码采用 [MIT License](../LICENSE)。
