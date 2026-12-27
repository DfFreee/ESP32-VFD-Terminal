# GP1247AI Studio 本地开放接口（Open API `/v1`）

GP1247AI Studio 桌面端内置了轻量本地 HTTP 接口（默认仅监听本机 **`http://127.0.0.1:41740`**，不暴露到外网），支持 CORS 与可选的 `X-API-Key` 密钥校验。

无论你的 VFD 终端当前通过 **Wi-Fi** 还是 **USB 线** 连接到电脑，Studio 都会自动帮你把请求转发到设备上，非常适合写脚本、联动 Home Assistant 或接入 AI 工具自动推送提醒。

---

## 接口列表

| 方法 | 路径 | 鉴权 | 作用 |
| --- | --- | --- | --- |
| `GET` | `/v1/health` | 无需 | 查看软件运行状态及当前连接方式（`usb` / `wifi` / `disconnected`） |
| `GET` | `/v1/openapi.json` | 无需 | 获取标准 OpenAPI 3.0 接口描述（可直接导入 Postman / Apifox 等工具） |
| `GET` | `/v1/status` | 可选 Key | 读取设备实时状态（室内温湿度、光照、雷达距离、当前页面等） |
| `POST` | `/v1/command` | 可选 Key | 发送遥控指令（切页、模拟按键、切换界面风格、播开机动画等） |
| `POST` | `/v1/notify` | 可选 Key | 向 VFD 推送自定义弹窗通知和提示音 |
| `POST` | `/v1/cards/{slot}` | 可选 Key | 更新信息面板中的自定义卡片内容（`slot` 为 `0` ~ `3`） |
| `POST` | `/v1/buzzer/test` | 可选 Key | 触发板载蜂鸣器播放指定提示旋律（`0` ~ `5`） |

---

## 调用示例

### 1. 检查连接状态
```bash
curl http://127.0.0.1:41740/v1/health
```
```json
{
  "ok": true,
  "studioVersion": "1.0.0",
  "transportMode": "usb",
  "connected": true,
  "host": "192.168.1.100"
}
```

### 2. 遥控切页或按键（`POST /v1/command`）
常用指令 `cmd`：
- `A:0` ~ `A:12`：直接切到指定功能页（`0=时钟`、`2=音乐与歌词`、`3=电脑性能`、`5=番茄钟`、`6=硬件自检`、`8=日常简报`、`10=3D 演示`）
- `K:left` / `K:right` / `K:ok` / `K:double` / `K:longok`：模拟三向拨轮操作
- `S:single` / `S:double` / `S:long`：模拟独立侧键操作
- `T:0` / `T:1`：切换简洁现代风格 / 高对比工业风格
- `L:0` / `L:1`：切换英文 / 中文界面
- `B:1`：播放开机动画

```bash
curl -X POST http://127.0.0.1:41740/v1/command \
  -H "Content-Type: application/json" \
  -d '{"cmd":"A:0"}'
```

### 3. 用 Python 推送一条高优先级弹窗通知
```python
import urllib.request, json

req = urllib.request.Request(
    "http://127.0.0.1:41740/v1/notify",
    data=json.dumps({
        "title": "任务已完成",
        "body": "模型训练结束，共耗时 12 分钟",
        "priority": 1,   # 0=普通通知, 1=高优先级反白弹窗
        "melody": 1      # 0=普通消息, 1=任务完成, 2=番茄结束, 3=久坐提醒
    }).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
print(urllib.request.urlopen(req).read().decode("utf-8"))
```

### 4. 更新自定义信息卡片（`slot = 0..3`）
```bash
curl -X POST http://127.0.0.1:41740/v1/cards/0 \
  -H "Content-Type: application/json" \
  -d '{"title":"房间电费","value":"12.8 元","sub":"预计可用 4 天"}'
```

> 如果你在 Studio「硬件调试 → 开放接口」中开启了 API Key 校验，调用时在请求头加上 `-H "X-API-Key: <你的密钥>"` 即可。
