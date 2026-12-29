# GP1247AI Studio Open API（`/v1`）与板端直连接口参考

GP1247AI Studio 原生桌面端内置轻量本机回环 HTTP 服务（默认绑定 **`http://127.0.0.1:41740`**，仅监听本机回环防外网暴露）。入口位于 Studio 左侧 **「传感与接口」** 页面。

无论终端当前通过 **Wi-Fi** 还是 **纯 USB 线** 连接，Studio 都会按当前传输通道透明转发（个别仅限 Wi-Fi 的路由见下方说明）。

---

## 一、安全策略与通用限制

- **CORS 策略**：仅对回环来源（`http://127.0.0.1:*`、`http://localhost:*`）与 Tauri WebView 来源返回 `Access-Control-Allow-Origin`；来自非回环浏览器源的受保护请求直接返回 **`403 Forbidden`**（`forbidden_origin`）。
- **可选鉴权**：在「传感与接口」开启 `X-API-Key` 后，除 `/v1/health` 与 `/v1/openapi.json` 外的所有路由均须携带请求头 `X-API-Key: <你的Token>`，否则返回 **`401 Unauthorized`**。
- **限流与超时**：请求体上限 **`32 KB`**（超限返回 **`413 Payload Too Large`**）；读请求超时 **`5 秒`**（超时返回 **`408 Request Timeout`**）；并发信号量上限 **`32`**。
- **传输路由差异**：
  - `/v1/status`、`/v1/command`、`/v1/cards/{slot}`、`/v1/canvas/frame`、`/v1/canvas/release`、`/v1/input/events` 均同时支持 **USB** 与 **Wi-Fi** 双通道；
  - `/v1/notify` 仅走 Wi-Fi，当前处于 USB 模式且无可用 Wi-Fi 主机时返回 **`503`**（`{"ok":false,"err":"notify_requires_wifi"}`）；
  - `/v1/buzzer/test` 同样经 Wi-Fi 转发至板端 `/api/buzzer/test`。

---

## 二、`/v1` 路由总表

| 方法 | 路径 | 鉴权 | 双通道 | 说明 |
| --- | --- | --- | --- | --- |
| `GET` | `/v1/health` | 免鉴权 | — | Studio 状态与当前通道 (`usb` / `wifi` / `disconnected`) |
| `GET` | `/v1/openapi.json` | 免鉴权 | — | OpenAPI 3.0 规范 JSON |
| `GET` | `/v1/status` | 可选 Key | USB / Wi-Fi | 全量实时设备状态 JSON（温湿度、雷达、天气、灰度、蜂鸣器掩码、插件槽等） |
| `POST` | `/v1/command` | 可选 Key | USB / Wi-Fi | 发送短指令控制切页、拨轮、侧键、主题、灰度与动效 |
| `POST` | `/v1/notify` | 可选 Key | 仅 Wi-Fi | 推送自定义弹窗通知到 VFD |
| `POST` | `/v1/cards/{slot}` | 可选 Key | USB / Wi-Fi | 更新日常简报自定义卡片（`slot = 0..3`） |
| `POST` | `/v1/buzzer/test` | 可选 Key | 仅 Wi-Fi | 试播内置蜂鸣器旋律 |
| `POST` | `/v1/canvas/frame` | 可选 Key | USB / Wi-Fi | 推送 `253×63` 外部画布帧（支持原生 2-bit 四级灰度） |
| `POST` | `/v1/canvas/release` | 可选 Key | USB / Wi-Fi | 立即释放外部画布接管并返回时钟页 |
| `GET` | `/v1/input/events?since=<seq>` | 可选 Key | USB / Wi-Fi | 轮询硬件三向拨轮与侧键事件环形队列 |

---

## 三、核心接口详解

### 1. 健康检查（`GET /v1/health`）
```json
{
  "ok": true,
  "studioVersion": "1.2.1",
  "transportMode": "usb",
  "connected": true,
  "host": "vfd.local"
}
```

### 2. 控制指令表（`POST /v1/command`）
请求体：`{"cmd":"<指令>"}`

| 指令 | 说明 |
| --- | --- |
| `A:0` ~ `A:12` | 切换页面（`0=时钟`, `1=番茄/扩展`, `2=音乐频谱`, `3=电脑性能`, `5=番茄专注`, `6=硬件自检`, `8=日常简报`, `10=3D 演示` 等，具体与板端 `AppId` 对应） |
| `K:left` / `K:right` / `K:ok` / `K:double` / `K:longok` | 虚拟拨轮操作 |
| `K:longleft` / `K:longright` | 长按左拨 / 长按右拨 |
| `S:single` / `S:double` / `S:long` | 虚拟侧键操作（单击 / 双击打开通知 / 长按） |
| `T:0` / `T:1` | 切换界面风格（`0=简洁现代风`, `1=高对比工业风`） |
| `L:0` / `L:1` | 切换语言（`0=English`, `1=简体中文`） |
| `G:0` / `G:1` | 切换显存模式（`0=经典 1-bit`, `1=75Hz 四级硬件灰度`） |
| `W:1` | 触发护屏洗屏 / 刷新 |
| `B:1` | 试播开机动画 |
| `FX:COLDSTART` / `FX:EMP` | 试播荧光管冷启动 / 电磁脉冲撕裂特效 |
| `WXDEMO:<key>` | 试播天气特效（如 `sunny`、`clear_night`、`storm`、`heavy_snow`、`off`） |

### 3. 通知推送与蜂鸣器旋律映射差异（重要）
- **`POST /v1/notify`**（仅 Wi-Fi，字段 UTF-8 长度上限：`title <= 47 B`、`body <= 95 B`、`source <= 15 B`）：
  ```json
  { "source": "OPENAPI", "title": "任务已完成", "body": "导出完毕", "priority": 1, "melody": 1 }
  ```
  - `priority`：`0=普通横幅`，`1=高优反白弹窗唤醒`
  - **`/v1/notify` 旋律 ID（`0..3`）**：`0=消息提示`、`1=任务完成`、`2=番茄完成`、`3=提醒告警`
- **`POST /v1/buzzer/test`**（`kind` / `melody`，**范围 `0..5` 或别名**，即使对应事件被静音掩码关闭仍可试听）：
  - `0` / `chord`（和弦）、`1` / `pomo`（番茄完成）、`2` / `msg`（消息）、`3` / `ai`（任务完成）、`4` / `sit`（久坐提醒）、`5` / `level`（音量试听音）

### 4. 更新自定义卡片（`POST /v1/cards/{slot}`，`slot = 0..3`）
```bash
curl -X POST http://127.0.0.1:41740/v1/cards/0 \
  -H "Content-Type: application/json" \
  -d '{"title":"室温监测","value":"23.4°C","sub":"湿度 48%"}'
```
> USB 模式下会以 `title|value|sub` 转发，服务端自动将字段内的 `|` 替换为空格避免分隔冲突。

---

## 四、原生 4 级灰度画布直推（`POST /v1/canvas/frame`）

支持 **4 种载荷格式**（画布固定 `253×63`，位序 **MSB 在上**，每行 253 字节，共 `8` 个竖带 = `2,024 B/平面`）：

1. **原始二进制 2-bit 双平面（`4,048 B`）**：`Content-Type: application/octet-stream`，布局 `[MSB 2024B][LSB 2024B]`。
2. **原始二进制 1-bit 单平面（`2,024 B`）**：自动复制到 MSB 与 LSB 作为满亮 `L3` 显示。
3. **JSON `{"pixels":"<Base64(15,939 B)>"}`**：长度 `253×63 = 15,939` 字节，每字节低 2 位取值 `0..3`（`L0..L3`），Studio 自动打包为 `4,048 B` 双平面。
4. **JSON `{"gray2_b64":"<Base64(4,048 B)>"}`**：直接传已打包好的 `4,048 B` 双平面 Base64。

**Python 2-bit 打包示例**：
```python
W, H = 253, 63
PLANE = 8 * W  # 2024 B

def pack_gray2(pixels):
    msb, lsb = bytearray(PLANE), bytearray(PLANE)
    for y in range(H):
        boff, mask = (y >> 3) * W, 0x80 >> (y & 7)
        roff = y * W
        for x in range(W):
            lv = pixels[roff + x] & 3
            if lv & 2: msb[boff + x] |= mask
            if lv & 1: lsb[boff + x] |= mask
    return bytes(msb) + bytes(lsb)
```

- **5 秒安全看门狗**：若超过 `5,000 ms` 未收到新帧，板端自动退出画布接管并恢复时钟页面。
- **物理退出**：在设备上**长按侧键 `SW2`** 可随时强行退出接管。
- **完整示范**：见 [examples/vfd_snake_gray4.py](examples/vfd_snake_gray4.py)（零第三方依赖）。

### 释放画布（`POST /v1/canvas/release`）
主动结束接管并返回主界面：
```bash
curl -X POST http://127.0.0.1:41740/v1/canvas/release
```

---

## 五、硬件输入事件回传（`GET /v1/input/events?since=<seq>`）

板端维护 **16 槽单调递增序号环形队列**，用于让外部画布脚本实时接收物理按键：
- 支持的 7 种键码：`LEFT`、`RIGHT`、`OK`、`DOUBLE`、`LONG`、`BACK`、`ACTION`。
- 若直连设备 WebSocket（`ws://<设备IP>:81/ws/screen`），按键也会同步推送文本帧：`INPUT:<seq>:<key>`。

```bash
curl "http://127.0.0.1:41740/v1/input/events?since=0"
```

---

## 六、Studio 本地卡片插件 Schema（`studio/plugins/cards/*.json`）

放入 `plugins/cards/` 目录即可被 Studio 自动发现，支持两种安全类型：

### 1. `http_json`（声明式零代码拉取）
- 响应体上限 **`512 KB`**，请求超时 **`6 秒`**，支持 `extract` 点路径提取与 `{{var}}` 模板插值：
```json
{
  "id": "http_json_template",
  "name": "Home Assistant / REST 模板",
  "description": "零代码 JSON 卡片模板",
  "type": "http_json",
  "enabled": false,
  "slot": 1,
  "intervalSec": 60,
  "url": "http://127.0.0.1:8123/api/states/sensor.room_temperature",
  "headers": { "Authorization": "Bearer YOUR_TOKEN" },
  "extract": { "state": "state", "unit": "attributes.unit_of_measurement" },
  "template": { "title": "室温", "badge": "HA", "value": "{{state}} {{unit}}", "sub": "自动同步" }
}
```

### 2. `script`（受限单文件脚本）
- 命令白名单：仅允许 `node`、`python`、`py`、`powershell`；
- 路径安全：只允许当前目录内的**单文件名**，禁止 `..`、`/`、`\`、`:` 与软链目录穿越；
- 执行限制：隐藏黑框窗口（`CREATE_NO_WINDOW`）、**`8 秒` 超时**、解析 `stdout` 末尾最后一行合法 JSON（`{"title":"...","badge":"...","value":"...","sub":"..."}`）。

---

## 七、板端直连接口速查（`http://<设备IP>:80`）

1. **`ota_1` 离线独立插件槽**
   - `GET /api/plugin-slot`：查询已安装插件名称与状态；
   - `POST /api/plugin-slot/upload`：流式上传 `.bin` 插件镜像（自动校验 `0xE9` 魔数与描述符）；
   - `POST /api/plugin-slot/launch`：安排重启并进入 `ota_1` 插件槽（插件首行自动切回 `app0`）；
   - `POST /api/plugin-slot/erase`：擦除插件槽。
2. **同步卫星实时地球云图**：
   - `POST /api/earth/clouds`：接收 `256×128` 2-bit 打包云层数据（**`8,192 B`** 原始字节或 Base64），写入 PSRAM 缓冲驱动实时缓飘云层。
3. **设置接口扩展字段（`POST /api/settings`，`application/x-www-form-urlencoded`）**：
   - `buzzerMask`：9 位无符号掩码（`0..511`），位定义：bit0 拨轮按键音、bit1 启辉音效、bit2 雷声、bit3 切页/主题音、bit4 番茄提醒、bit5 久坐提醒、bit6 普通通知、bit7 高优告警、bit8 小游戏音效；
   - `wxRefresh=1`：立即清除天气缓存并重新联网拉取最新天气，无需修改城市或密钥；
   - 同时支持 `wxCity`、`qwLocId`、`lat`、`lon`、`wxSrc` 等字段，与 USB `SET_KV` 完全对等。
