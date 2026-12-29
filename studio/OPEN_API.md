# GP1247AI Studio Open API (`/v1`)

GP1247AI Studio 原生桌面端内置轻量本机回环 HTTP 服务（默认绑定 **`http://127.0.0.1:41740`**，仅监听本机防外网误暴露），支持 **CORS** 与可选 **`X-API-Key`** 鉴权。

无论 GP1247AI 终端当前通过 **Wi-Fi** 还是 **纯 USB 线** 连接，Studio 都会自动透明路由转发！

---

## 快速上手

| 方法 | 路径 | 鉴权 | 说明 |
| --- | --- | --- | --- |
| `GET` | `/v1/health` | 免鉴权 | 检查 Studio 运行状态与当前通道 (`usb` / `wifi` / `disconnected`) |
| `GET` | `/v1/openapi.json` | 免鉴权 | 机器可读 OpenAPI 3.0 规范（可直接导入 Postman / Apifox / AI Agent） |
| `GET` | `/v1/status` | 可选 Key | 获取设备全量实时状态 JSON（温湿度、雷达、B站、内存、当前页等） |
| `POST` | `/v1/command` | 可选 Key | 发送短指令控制切页、按键、主题、亮度 |
| `POST` | `/v1/notify` | 可选 Key | 推送自定义弹窗通知到 VFD（标题/正文/优先级/提示旋律） |
| `POST` | `/v1/cards/{slot}` | 可选 Key | 更新负一屏 `05/06` 自定义摘要卡（`slot = 0..3`） |
| `POST` | `/v1/buzzer/test` | 可选 Key | 试播内置蜂鸣器旋律（`0..5` 或 `chord`/`pomo`/`msg`/`ai`/`sit`/`level`） |

---

## 请求与响应示例

### 1. 健康检查
```bash
curl http://127.0.0.1:41740/v1/health
```
```json
{
  "ok": true,
  "studioVersion": "1.2.0",
  "transportMode": "usb",
  "connected": true,
  "host": "vfd.local"
}
```

### 2. 发送控制指令（`POST /v1/command`）
常用 `cmd`：
- `A:0` ~ `A:12`：切换页面（`0=时钟`, `2=声学`, `3=遥测`, `5=番茄`, `6=自检`, `8=负一屏`, `10=3D实验室`）
- `K:left` / `K:right` / `K:ok` / `K:double` / `K:longok`：虚拟拨轮
- `S:single` / `S:double` / `S:long`：虚拟 SW2 键
- `T:0` / `T:1`：切换 M3E / 莱茵皮肤
- `L:0` / `L:1`：切换英文 / 中文
- `B:1`：试播莱茵开机动画

```bash
curl -X POST http://127.0.0.1:41740/v1/command \
  -H "Content-Type: application/json" \
  -d '{"cmd":"A:0"}'
```

### 3. AI 任务完成推送高优弹窗（Python）
```python
import urllib.request, json

req = urllib.request.Request(
    "http://127.0.0.1:41740/v1/notify",
    data=json.dumps({
        "title": "训练已完成",
        "body": "Epoch 50 loss=0.042",
        "priority": 1,   # 0=普通横幅, 1=高优反白弹窗唤醒
        "melody": 1      # 0=消息, 1=AI完成, 2=番茄胜利, 3=久坐提醒
    }).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
print(urllib.request.urlopen(req).read().decode("utf-8"))
```

### 4. 动态更新负一屏摘要卡（`slot = 0..3`）
```bash
curl -X POST http://127.0.0.1:41740/v1/cards/0 \
  -H "Content-Type: application/json" \
  -d '{"title":"宿舍电费","value":"12.8 元","sub":"约 4.2 天"}'
```

> 若在 Studio「硬件调试 → 开放接口」中开启了 `X-API-Key` 鉴权，请在请求头中附带：
> `-H "X-API-Key: <你的Token>"`
