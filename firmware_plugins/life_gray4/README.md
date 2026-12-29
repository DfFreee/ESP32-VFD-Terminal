# GP1247AI-Life4G — 4 阶真灰度康威生命游戏独立插件（`ota_1` 示范工程）

- **MIT 开源许可** · 独立自包含 PlatformIO 工程，编译产物可安全写入 **`ota_1`（`0x410000`, `4MB`）**。
- **第一行防砖保险**：`setup()` 第一句立刻将下次启动分区写回 `ota_0`（`app0`），无论重启、崩溃或断电，下次上电 100% 自动回到主固件。
- **实体交互**：
  - 拨轮 `OK`：重新播撒当前预设
  - 拨轮 `左 / 右`：切换速度（暂停 / 慢 / 中 / 快）
  - 侧键 `SW2` 短按：切换预设（随机族群 / 双 Gosper 滑翔机枪 / 脉冲星）
  - 侧键 `SW2` 长按（1.2s）：4 阶淡出并安全回归主固件

---

## 一、如何编译

> **⚠️ 严禁直接执行 `pio run -t upload`！** 默认上传命令会把本插件写进 **`0x10000` 主固件区**，直接覆盖主系统。

```bash
cd firmware_plugins/life_gray4
pio run
```

本工程的 `platformio.ini` 已将编译输出重定向到系统临时目录，编译完成后镜像位于：

```text
%TEMP%/gp1247_life_build/life_gray4_s3/firmware.bin
```

---

## 二、3 种安全刷入 `ota_1`（`0x410000`）的方式

1. **GP1247AI Studio 图形界面（推荐）**：打开 Studio → 左侧「**刷机与视频**」→「**离线插件槽**」，选择编译好的 `.bin`（或便携包 `plugins/ota_apps/GP1247AI_Plugin_GameOfLife_4Gray.bin`）一键上传，支持 USB 或 Wi-Fi。
2. **板端 HTTP 直传（Wi-Fi）**：
   ```bash
   curl -X POST -F "file=@GP1247AI_Plugin_GameOfLife_4Gray.bin" http://<设备IP>/api/plugin-slot/upload
   ```
3. **命令行 `esptool` 指定偏移直刷（严禁加 `erase_flash`）**：
   ```bash
   esptool --chip esp32s3 --port <你的串口> --baud 921600 write-flash -z 0x410000 firmware.bin
   ```

刷完后在设备上进入 **「扩展模块 → 启动插件槽」**（英文界面为 **`MODULES -> PLUGIN: GP1247AI-Life4G`**）即可启动。

---

## 三、自建 `ota_1` 插件防砖检查清单

- [ ] `setup()` **第一行**在初始化 SPI/VFD/Wi-Fi 之前，必须调用 `esp_ota_set_boot_partition(ota0)` 将下次启动分区切回主固件 `app0`；
- [ ] 提供明确的退出按键（推荐长按侧键 `SW2 >= 1.2s` 调用 `ESP.restart()`）；
- [ ] 编译时使用与主固件一致的 `partitions_16mb.csv`，固件体积 `< 4MB`；
- [ ] 绝不擦除或覆盖 `0x9000..0xDFFF`（NVS 配置）和 `0x810000`（LittleFS 字库/视频）；
- [ ] 若误操作无法回主系统，打开 Studio「刷机与视频」执行一键 USB 恢复引导区（仅重写 `0xE000` 处的 8KB `boot_app0`）。
