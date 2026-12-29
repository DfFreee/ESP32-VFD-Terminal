# GP1247AI 桌面 VFD 终端 · 二次开发与硬件魔改指南

[返回中文首页](../README.md) | [English README](../README_EN.md) | [开放接口文档](../studio/OPEN_API.md) | [硬件复刻清单](../hardware/README.md)

无论你是想**5 分钟写个脚本给屏幕发弹窗**、**给主板加一颗新传感器/改板加扩展口**、**给 VFD 自己写一个新页面**，还是**改外壳尺寸 / 移植 Linux 和 macOS 伴侣**，看这一篇就够了。全文按大白话整理，尽量少绕弯子。

---

## 第一部分：硬件架构与二次开发（PCB1 V2.2）

### 1. 一根 Type-C 线进来的「五路供电地图」

整块主板只需一根 Type-C 线供电，内部清晰分成**安全低压区**和**受控高压/灯丝区**两大块：

1. **入口快充取电与保护**（`USB1` + `U1 CH224A` + `R1 24kΩ` + `F1 2A 自恢复保险丝` + `TVS1 SMBJ13A`）
   - **插 12V PD 充电头（C-to-C 线）**：`CH224A` 通过 `24kΩ` 电阻向充电头申请 **12V 直流电**（`VIN_12V`），同时把状态脚 `PD_PG_N`（`U1-10`）拉低（`< 0.2V`），解锁屏幕高压电路。
   - **直接插电脑 USB 口（5V 或 A-to-C 线）**：拿不到 12V 时，`PD_PG_N` 保持 `3.3V` 高电平，板上的硬件「与门」互锁保护（`Q4`、`Q5`）会**强制锁死灯丝电源和高压升压**——哪怕程序误开引脚也绝对不会启动高压，避免拉垮电脑 USB 口或欠压烧管。但 **3.3V 降压仍正常工作**，插电脑时可以安心刷固件、连 Wi-Fi、调传感器，只是 VFD 屏不亮。
2. **低压双路降压**（`U4` + `U9` 两颗 `TPS54302DDCR`）
   - `U4`（`R14=100kΩ / R15=22.1kΩ`）：输出稳定 **`3.3V`**（理论 `3.29V`），给 ESP32-S3 主控、屏幕逻辑端、AHT20、RX8025T、蜂鸣器、光敏与拨轮供电（插 5V 或 12V 均正常）。
   - `U9`（`R30=100kΩ / R31=13.3kΩ`）：输出 **`5.08V`**（`5V_RADAR`），专门供 HLK-LD2410D 毫米波雷达（插电脑 5V 时处于直通区约 `4.4~4.8V`，插 12V PD 时稳定 `5.08V`）。
3. **隔离灯丝供电**（`Q3 AO3401A` + `U6 WRB1205S-3WR3` + `R17 0.82Ω` + `D5 1N4728ATR 3.3V 稳压管`）
   - VFD 荧光屏需要先给细灯丝加热才能发射电子。`U6` 是一颗 **12V 转 5V 3W 宽压稳压隔离电源模块（SIP-8 7 脚）**，输出完全浮空隔离的 `5V`，经 `0.82Ω` 限流电阻 `R17` 接到灯丝两端（`F+ / F-`），带载亮屏后实测约 `4.5~4.9V DC`（手册推荐 `4.7V`）。
   - 灯丝负端 `FIL_F-` 经 `3.3V` 稳压管 `D5` 垫高到主地 `GND` 以上约 `+3.3V`（即 VFD 要求的截止偏压 `Ek`），让不该亮的像素彻底关断、不泛「鬼影微光」。
4. **高压双路供电**（`U3 LM3478` + `Q1 AOD2544` 升压 `75V`，再经 `Q2 MJD340` 线性稳出 `50V`）
   - `LM3478`（频率电阻 `R4=68kΩ`，约 `240kHz`）驱动 `150V N-MOS Q1`、`100uH` 功率电感 `L1` 与 `200V` 肖特基 `D2 (SS320F)`，将 `12V` 升压至约 **`75.6V`**（`VHP_75V`，由 `R10=118kΩ / R9=2kΩ` 决定）供阳极驱动。
   - 再由 `300V NPN Q2 (MJD340)` 配合 `51V` 稳压管 `D3 (BZT52C51)` 线性降出约 **`50.3V`**（`VHG_50V`）供栅极驱动。`50V` 电流仅约 `21~25mA`，`Q2` 发热约 `0.5~0.6W`（双面铺铜 + 15 颗散热过孔可控）。
5. **双脚护屏上电/断电时序**（防止冷阴极轰击损伤荧光屏）
   - 灯丝由 `GPIO14 (VFD_FIL_EN)` 控制，高压由 `GPIO15 (VFD_HV_EN)` 控制（两路均受 `PD_PG_N` 硬件与门互锁）。
   - **开屏顺序**：先拉高 `GPIO14` 给灯丝预热 **`>= 100ms`**，再拉高 `GPIO15` 开 `75V/50V` 高压。
   - **熄屏顺序**：先发指令停止扫描并拉低 `GPIO15` 关高压，再拉低 `GPIO14` 断灯丝。

---

### 2. 主控与外设引脚连接总览（ESP32-S3-WROOM-1-N16R8）

- **VFD 屏幕**（GP1247AI 顶面 180° 倒置安装，SPI2 LSB-First，最高 `4MHz`）：
  - `VFD_RST = GPIO9`（10k 上拉）、`VFD_CS = GPIO10`（10k 上拉）、`VFD_DIO = GPIO11`（MOSI）、`VFD_CLK = GPIO12`（SCK）、`VFD_INT = GPIO13`（帧同步中断）。
- **原生 USB 与按键**：`GPIO19 (USB_DM)`、`GPIO20 (USB_DP)` 经 `USBLC6-2SC6 (D1)` 直连 Type-C；板边 `SW1 (EN 复位)` + `SW2 (GPIO0 BOOT)` 随时进下载模式。
- **独立调试串口（`J2` 底层 2.54mm 3P 弯针）**：`Pin1 = GPIO43 (TX)`、`Pin2 = GPIO44 (RX)`、`Pin3 = GND`（刻意不引出 `VCC`，方便插 12V PD 亮屏时同时用 USB-TTL 看串口日志，无倒灌烧电脑风险）。
- **I2C 传感器总线（`100kHz`，`R33/R34` 各 `4.7kΩ` 上拉至 `3V3`）**：`GPIO7 (SCL)`、`GPIO8 (SDA)`，挂载 `AHT20` 温湿度（`0x38`，位于带 U 型隔热镂空槽的孤岛上）和 `RX8025T` 高精度时钟（`0x32`，经 `BAT54C` + `CR1220` 断电走时）。
- **毫米波雷达接口（`J1` 顶面 1.27mm 5P 母座，从左到右 `5V / GND / TX / RX / OUT`）**：`LD2410_RX = GPIO4`（接雷达 TX）、`LD2410_TX = GPIO5`（接雷达 RX）、`LD2410_OUT = GPIO6`（高电平=有人），默认 `115200 bps`。
- **拨轮、蜂鸣器与光敏**：
  - 三向拨轮 `SW3 (WS-001)`：左拨 `GPIO18`、按下 `GPIO2`、右拨 `GPIO21`（低有效，每路均带 `10kΩ` 上拉 + `100nF` RC 消抖）。
  - 无源蜂鸣器 `BZ1 (MLT-7525)`：`GPIO16` 经 `1kΩ` 驱动低边 MOS `Q8 (AO3400A)`，带 `100kΩ` 下拉 `R41` 与续流管 `D7 (B5819W)`（空闲务必拉低 `GPIO16` 防线圈发烫）。
  - 光敏电阻 `LDR1 (GL5528)`：`GPIO1 (ADC1_CH0)`，配 `10kΩ` 上拉 `R36`，环境越亮电压越低。

---

### 3. 想自己加传感器或改板？看看能扩展什么

#### ✅ 可以直接扩展的接口与引脚
- **I2C 总线直接并联扩展（`GPIO7 / GPIO8`）**：
  - 板上仅占用了 `0x38`（AHT20）和 `0x32`（RX8025T），避开这两个地址即可并联扩展常见传感器：如空气质量 `SGP40 / SGP30 (0x59)`、气压 `BME280 / BMP280 (0x76/0x77)`、数字光照 `BH1750 (0x23/0x5C)`、功率计 `INA219 (0x40)` 等。
  - **上拉提示**：板上已有 `4.7kΩ` 上拉；外接 1~2 个自带上拉的模块一般无碍，超过 3 个建议拆掉外接模块上的多余上拉电阻，确保总线等效上拉不低于 `1.5kΩ`，飞线尽量短于 `15cm`。
- **现成排针复用**：日常不需要串口调试时，`J2` 上的 `GPIO43 / GPIO44` 可直接接串口外设（如 CO2 传感器、离线语音模块）或当普通数字 IO 用。
- **改板最推荐引出的 8 个干净空闲 GPIO**：
  - `GPIO17`（普通 IO / UART / ADC2）
  - `GPIO38`（干净普通 IO）
  - `GPIO39 / 40 / 41 / 42`（默认 JTAG，不用 JTAG 时可完全作为普通 IO / 第二路 I2C / SPI）
  - `GPIO47 / 48`（在 N16R8 3.3V 版本上是普通 3.3V IO，很适合加 WS2812 氛围灯珠或扩展按键）
- **改板加 Qwiic / SH1.0-4P 外部扩展口建议**：从 `U10/U11` 附近的 `GPIO7 / GPIO8 / 3V3 / GND` 引出到 PCB 底层空旷边缘即可，注意避开正面 VFD 玻璃区（`X=8.95..158.95, Y=-48.95..-0.95`）和玻璃抽气嘴区（`X=20.95..40.95, Y=-24.95..-14.95`）。

#### 🚫 改板绝对不要碰的红线引脚
- **`GPIO35 / GPIO36 / GPIO37`**：N16R8 模组内部已直连 8MB 八线 PSRAM，严禁复用或接任何外设，否则开机崩溃。
- **`GPIO3 / GPIO45 / GPIO46`**：属于启动配置脚（其中 `GPIO45` 上电被拉高会把内部 Flash 电源错切成 `1.8V` 导致彻底不开机；`GPIO46` 仅支持输入），强烈建议避开。

#### ⚡ 电源余量与高压禁区
- **`3V3` 轨（`U4`）**：整机日常约 `180~300mA`（Wi-Fi 峰值约 `600mA`），可安全外接约 **`300~500mA`** 的低功耗小模块（细支路飞线建议 `< 200mA`，大电流请就近从 `C14/C15` 取电）。
- **`5V_RADAR` 轨（`U9`）**：仅带一颗雷达（均值约 `80mA`），余量充裕，可安全扩展约 **`500mA ~ 1A`** 的 5V 小外设（如少量 WS2812 灯珠或微型静音风扇；注意加退耦电容避免干扰雷达，且插电脑 5V USB 时该轨不满 5V）。
- **严禁外接的三条轨**：`VHP_75V`、`VHG_50V`（高压小电流且 50V 为线性稳压，乱接极易烧 `Q2` 或击穿主控）以及 `FIL_F+ / FIL_F-`（隔离浮地且带 `+3.3V` 偏压，绝不可与主板 `GND` 短接或借电）。

---

### 4. 元器件代换避坑红线（买不到原料号怎么选）

- **快充芯片 `U1` 必须买 `CH224A`（ESSOP-10），严禁用老款 `CH224K` 直代！** `CH224A` 的 1 脚耐压 32V 直连 VBUS；而 `CH224K` 的 1 脚仅耐压 3.6V，焊到本板通电秒击穿。
- **隔离电源 `U6` 必须买 `WRB1205S-3WR3`（SIP-8 7 脚，宽压稳压）**，切勿错买成 4 脚定压的 `B1205S-3WR3`（脚位封装不兼容）。
- **入口保护 `TVS1` 用 `SMBJ13A`（或 `13CA / 14A / 15A`）**，千万别焊成 5V TVS（一握手 12V PD 瞬间短路）；临时调试可先空贴。
- **升压关键件底线**：
  - `Q1 (AOD2544)`：耐压 `>= 150V`、逻辑电平驱动、`Qg < 20nC`（TO-252）；
  - `D2 (SS320F)`：快恢复肖特基、`Vr >= 150V~200V`、`>= 2A~3A`；
  - `L1 (100uH)`：屏蔽功率电感、饱和电流 `>= 2.5A~3A`；
  - 高压电容（`C7/C47` `2.2uF` 及 `C8/C52/C9/C10/C24/C25` `22uF`）：耐压必须 **`>= 100V`**；
  - 检流电阻 `R8` 是 **`39mΩ (0.039Ω)`**、灯丝电阻 `R17` 是 **`0.82Ω`**，千万别看错小数点焊成 `39Ω` 或 `820Ω`！
- **Wi-Fi 信号增强免改板方案**：PCB 封装原生兼容带外置天线座的 **`ESP32-S3-WROOM-1U-N16R8`**，如需更强穿墙信号可直接购买 `-1U` 版本外接 IPEX 天线。
- **蜂鸣器 `BZ1` 必须是无源蜂鸣器**（不能换成有源蜂鸣器），并且**立贴 Type-C（原版脚长仅 1.0mm）**如果二次改板建议换成加长脚立贴（`>= 1.8mm`）或板边卧贴 16P Type-C。

---

### 5. 新板焊完怎么测？（分步上电 Checklist）

> **铁律：先测完所有电源，确认全部正常后，最后再焊昂贵的 GP1247AI 荧光屏！**

#### ① 断电冷测（拔掉所有线和 CR1220 电池，万用表通断/电阻档，黑表笔接 GND）
- `VBUS (C1+)`、`VIN_12V (C2+)`、`3V3 (C14+)`、`5V_RADAR (C32+)`、`VHP_75V (C8+)`、`VHG_50V (C10+)` 对地均**不可短路蜂鸣**。
- 正常参考阻值：`VBUS / VIN_12V > 10kΩ`；`3V3` 未焊 ESP32 前约 `20~120kΩ`（焊上后 `> 1kΩ`）；`5V_RADAR` 约 `50~113kΩ`；`VHP_75V` 约 `100~120kΩ`；`VHG_50V` 约 `95~100kΩ`。
- 测 `U1 (CH224A)` 的 6 脚（CC2）与 7 脚（CC1）对地约 **`5kΩ`**；如果测出无穷大，说明 `U1` 底部唯一的接地散热焊盘虚焊了。

#### ② 插电脑 5V USB 首测（最安全，还不焊屏幕、不插雷达）
- `VIN_12V (C2+)`：`4.80 ~ 5.20V`
- `3V3 (C14+)`：`3.22 ~ 3.36V`
- `PD_PG_N (U1-10)`：`3.20 ~ 3.36V`（高电平锁死高压，正常）
- 此时按住 `SW2 (BOOT)` 再点按 `SW1 (RST)` 进下载模式，先刷入固件并提前验好 Wi-Fi、AHT20、RX8025T、拨轮、蜂鸣器与光敏。

#### ③ 插 12V PD 充电头 + C-to-C 线测高压（仍不焊屏幕）
- `VIN_12V (C2+)`：`11.60 ~ 12.40V`；`PD_PG_N`：`< 0.20V`（12V 握手解锁成功）
- `3V3 (C14+)`：`3.22 ~ 3.36V`；`5V_RADAR (C32+)`：`4.95 ~ 5.20V`
- **未开启使能脚时**：`U6` 输入 `C27+ < 0.3V`；`VHP_75V` 约 `11.2 ~ 11.8V`（升压停振时经电感和二极管直通，属正常现象）。
- **开启使能脚后**（固件拉高 `GPIO14/15`）：
  - 灯丝输出（`C18` 两端）：`4.85 ~ 5.25V DC`（装屏带载后约 `4.5 ~ 4.9V DC`，且 `D5` 会自动建立 `+3.1 ~ +3.5V` 偏压）
  - `VHP_75V (C8+ 对地)`：`73.5 ~ 77.5V DC`
  - `VHG_50V (C10+ 对地)`：`48.0 ~ 52.5V DC`

#### ④ 放完高压电再装屏
- 拔电后务必等 **`>= 15 秒`** 且实测 `C8+ < 3V` 再碰板子！
- 顶面剪平背面插件伸出脚（`< 1.2mm`），在 VFD 玻璃背面贴高温绝缘胶带，保留 `>= 3.0~3.5mm` 间距避开抽气嘴，180° 倒置焊好 65 根排针即可插 12V PD 点亮。

#### ⚠️ 新手手焊最容易踩的 6 个坑
1. **怕热怕洗件一定最后手工焊**：`AHT20`（透气膜怕热风和洗板水）、`RX8025T`（内置晶振怕超声波和高温）、`BZ1 蜂鸣器`（塑料腔体上加热台必化壳）、塑料按键与电池座，都等洗完板子最后用烙铁手焊。
2. **测高压防打滑**：黑表笔先稳稳夹地，单手尖表笔点测，打滑把 `75V` 碰到 `3.3V` 区域会瞬间烧毁主控。
3. **加固立贴 Type-C**：焊好 16 脚测通后，趁没装屏从顶面给 4 个固定槽孔反灌满锡（修平 `< 1.0mm`）并在底部四周点一圈 AB 胶加固，裸板拔线时一只手按住接口壳。
4. **C-to-C 没反应多半是 `CH224A` 底部地焊盘虚焊**；一通电就烧多半是错买了 `CH224K`。
5. **雷达别插反、别漏焊 `C35/C19`**：`J1` 没防呆口，插反会把 5V 灌进 `GPIO6` 烧主控（务必对齐顶面丝印 `5V/GND/TX/RX/OUT`）；底层丝印打 `x` 的 7 颗预留空贴电容（`C16/17/20/34/36/43/44`）可不焊，但千万别错把旁边的 `C35`（雷达滤波）和 `C19`（灯丝偏压滤波）漏焊！
6. **拨轮和蜂鸣器排查**：`SW3` 公共脚虚焊会导致按键乱跳（正常静态三脚均为 `3.3V`，按下干脆跌到 `< 0.1V`）；若通电蜂鸣器长鸣发烫，立刻断电检查 `R41 (100kΩ)`、`Q8` 和 `D7` 方向。

---

## 第二部分：软件二次开发（从 5 分钟上手到深度魔改）

### 1. 零门槛玩法：用本机 HTTP 接口玩转屏幕（不用改一行固件）

只要电脑开着 **GP1247AI Studio**（不管设备是用 USB 线还是 Wi-Fi 连着），你就能直接向 **`http://127.0.0.1:41740/v1`** 发请求控制屏幕：

- **推送高优弹窗 + 响提示音**（适合接 Python 爬虫、AI 训练结束、Home Assistant 告警）：
  ```python
  import json, urllib.request

  payload = {
      "title": "渲染完成",
      "body": "项目导出完毕，共耗时 4 分 12 秒",
      "priority": 1,  # 0=普通通知, 1=高优反白弹窗
      "melody": 1     # 0=消息, 1=完成, 2=番茄胜利, 3=提醒
  }
  req = urllib.request.Request(
      "http://127.0.0.1:41740/v1/notify",
      data=json.dumps(payload).encode("utf-8"),
      headers={"Content-Type": "application/json"},
      method="POST",
  )
  print(urllib.request.urlopen(req).read().decode("utf-8"))
  ```
- **动态更新信息面板里的 4 张自定义卡片**（`slot` 为 `0 ~ 3`）：
  ```bash
  curl -X POST http://127.0.0.1:41740/v1/cards/0 \
    -H "Content-Type: application/json" \
    -d '{"title":"服务器负载","value":"23%","sub":"温度 46°C"}'
  ```
- **完整接口文档**（含切页、遥控拨轮、读取传感器 JSON、OpenAPI 规范和 API Key 鉴权）：见 [studio/OPEN_API.md](../studio/OPEN_API.md)。

---

### 2. 给固件新增一个全新的屏幕页面

固件基于 **PlatformIO + ESP32 Arduino**（`firmware/`），所有功能页面都继承自 [firmware/src/apps/app_base.h](../firmware/src/apps/app_base.h) 里的 `AppBase` 基类，结构非常清晰：

```cpp
class AppMyCustom : public AppBase {
public:
    AppId id() const override { return AppId::MY_CUSTOM; }
    uint32_t targetFrameMs() const override { return 16; } // 默认 60FPS

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override {
        // 切进本页时做初始化
    }

    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override {
        // 返回 true 表示自己吃掉这个按键事件；返回 false 则交给主循环切换上下页
        return false;
    }

    void render(GfxCanvas& gfx, const SensorSnapshot& snap,
                const DeviceSettings& cfg, uint32_t nowMs) override {
        gfx.clear();
        // 有效可视区域为 253 x 63（支持 4 级硬件灰度：setPixelGray(x, y, GfxCanvas::GRAY_0..GRAY_3)）
        gfx.drawRect(0, 0, 253, 63, true);
        gfx.setPixelGray(6, 6, GfxCanvas::GRAY_2); // L2 67% 柔亮
        gfx.drawText(10, 24, "HELLO VFD!", true);
    }
};
```

**新增页面完整步骤清单（5 步）**：
1. 在 `firmware/include/app_config.h` 的 `AppId` 枚举里加上你的页面 ID（以及默认页面顺序）；
2. 照上面模板在 `firmware/src/apps/` 新建 `.h/.cpp`，利用 `GfxCanvas`（`setPixelGray` / `GRAY_0..GRAY_3`）绘制界面；
3. 在 `firmware/src/main.cpp` 中实例化、注册该页面，并按需在 `web_portal.cpp` 的 `/api/control` / 页面标题表中映射名称；
4. 若需要在桌面端拖拽排序，在 `studio/src/constants/` 与 `studio/src/views/LayoutView.tsx` 中补齐对应 ID 与中文名称；
5. 运行 `cd firmware && pio run` 编译（产物位于系统临时目录 `%TEMP%` 下，详见 [firmware/README.md](../firmware/README.md)），再用 Studio「刷机与视频」或 `esptool` 刷入测试。

> **性能小贴士**：`render()` 每秒最多会被调用 60 次，请尽量使用纯整数运算和固定栈缓冲区，避免在渲染循环里频繁 `new / String` 拼接，以免产生堆碎片导致掉帧。

---

### 3. 想移植 Linux / macOS 伴侣或自己推画面？

如果你不用 Windows，想自己写脚本把电脑数据或画面推给 VFD，记住这几个通信通道就行：

- **电脑性能监控（UDP 端口 `4210`）**：将 CPU / GPU / 内存 / 温度 / 风扇 / 网速按固定帧打包发送到 `<设备IP>:4210`，协议定义可对照 `companion/services/pc_monitor_sender.py` 与 `firmware/src/apps/app_pcmon.cpp`。
- **音乐频谱与双语歌词（UDP 端口 `4214`）**：32/128 段频谱（`0x02`）、点阵歌词位图（`0x05`）和黑胶三行滚动歌词（`0x08` PackBits）直接发到 `<设备IP>:4214`，参考 `companion/services/vfd_audio_sender.cs`、`companion/services/smtc_lyrics.py` 与 `firmware/src/apps/app_audio.cpp`。
- **60FPS 实时屏幕镜像与遥控**：
  - **Wi-Fi 模式**：连接 `ws://<设备IP>:81/ws/screen` 接收差分压缩帧流，发送短文本指令（如 `A:0`、`K:right`、`T:1`）实现零延迟遥控；
  - **USB 模式**：ESP32-S3 原生 USB-CDC（`VID: 0x303A`）跑二进制帧头 `0xAA 0x55` + CRC-8 校验，编解码实现可直接参考 [studio/src/transport/codec.ts](../studio/src/transport/codec.ts)。

---

### 4. 定制桌面控制软件与外壳结构

- **定制 GP1247AI Studio 桌面软件**：
  - 前端在 `studio/src/`（React 19 + TypeScript + Tailwind CSS），原生串口、自动发现设备、刷机和开放 API 在 `studio/src-tauri/src/`（Rust + Tauri v2）；
  - 开发调试：`cd studio && npm install && npm run dev`，构建测试命令见 [studio/README.md](../studio/README.md)。
- **定制外壳和 15° 底座**：
  - 如果你换了不同厚度的亚克力、不同脚长的 Type-C 接口，或者想改底座倾角，直接打开 [enclosure/generate_enclosure.py](../enclosure/generate_enclosure.py) 调整顶部的机械参数并重新运行 Python 脚本，就能自动重新导出 `.dxf` 激光切割图、`.stl` 3D 打印底座以及网页 3D 装配预览！

---

### 5. 三层开源扩展与插件开发（4 级灰度画布 + `ota_1` 独立插件槽）

1. **本地卡片插件（`studio/plugins/cards/`）**
   - 无需改固件或重编译桌面端，放入一份 `*.json` 清单（支持 `http_json` 声明式字段提取，或 `script` 调用 `node`/`python`/`powershell` 输出末尾 JSON 行），启用后按间隔自动推送到日常简报 `S1..S4` 槽位。
2. **原生 4 级灰度画布直推与硬件按键回传（`/v1` Open API）**
   - 通过 `POST http://127.0.0.1:41740/v1/canvas/frame` 推送 `253×63` 的 2-bit 帧（支持 **4 种格式**：`4,048 B` 原始 `[MSB 2024B][LSB 2024B]`、`2,024 B` 原始 1-bit、JSON `{"pixels":"<Base64(15,939B 0..3)>"}`、或 JSON `{"gray2_b64":"<Base64(4,048B)>"}`），同时 `GET /v1/input/events?since=<seq>` 轮询 16 槽环形队列中的硬件三向拨轮与侧键事件（详见 [studio/OPEN_API.md](../studio/OPEN_API.md)）。
   - **安全看门狗**：超过 `5 秒` 未收到新帧自动释放接管并恢复时钟页面；长按 `SW2` 侧键或调用 `POST /v1/canvas/release` 亦可随时退出。零依赖 Python 示范见 [studio/examples/vfd_snake_gray4.py](../studio/examples/vfd_snake_gray4.py)。
3. **4MB 离线独立插件槽（`ota_1` 分区，`0x410000`）**
   - **分区边界**：`app0` (`ota_0`) 位于 `0x10000`（4MB），`app1` (`ota_1`) 位于 `0x410000`（4MB），绝不动 `nvs`（`0x9000`）与 `spiffs`（`0x810000`）。
   - **开发与三重防砖规范**：
     1. 写入/上传阶段仅校验 `0xE9` 镜像魔数与 `esp_app_desc_t` 合法性，流式上传中途断电绝不修改引导区；
     2. **必须在插件 `setup()` 第一行、任何外设初始化之前**调用 `esp_ota_set_boot_partition(ota0)`，确保任何异常复位、断电重开或长按侧键重启都自动回到主固件 `app0`；
     3. Studio 内置 USB 1 秒救砖命令，仅向 `0xE000` 写入 8KB `boot_app0` 引导区即可恢复主系统。
   - **严禁误用默认上传**：自建插件请只用 `pio run` 编译，然后通过 Studio、`/api/plugin-slot/upload` 或指定偏移 `0x410000` 的 `esptool` 刷入，详细步骤见 [firmware_plugins/life_gray4/README.md](../firmware_plugins/life_gray4/README.md)。
