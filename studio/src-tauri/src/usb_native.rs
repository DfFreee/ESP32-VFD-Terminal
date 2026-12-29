use base64::Engine;
use serde::Serialize;
use serialport::{SerialPort, SerialPortType};
use std::collections::VecDeque;
use std::io::{Read, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};
use tauri::ipc::{Channel, InvokeResponseBody};
use tauri::{AppHandle, Emitter, State};
use tokio::sync::oneshot;

pub const ESPRESSIF_VID: u16 = 0x303A;
pub const ESPRESSIF_S3_PID: u16 = 0x1001;

pub const BRIDGE_SYNC_0: u8 = 0xAA;
pub const BRIDGE_SYNC_1: u8 = 0x55;
pub const BRIDGE_MAX_PAYLOAD: usize = 5120;

// Exact opcodes from firmware/src/net/usb_bridge.h (#STUDIO-02 / #FW-33B)
pub const TYPE_PING: u8 = 0x01;
pub const TYPE_MIRROR_CTRL: u8 = 0x02;
pub const TYPE_CMD: u8 = 0x03;
pub const TYPE_GET_STATUS: u8 = 0x04;
pub const TYPE_SET_KV: u8 = 0x05;
pub const TYPE_CANVAS_FRAME: u8 = 0x06;
pub const TYPE_CANVAS_REL: u8 = 0x07;
pub const TYPE_GET_INPUT: u8 = 0x08;

pub const TYPE_VM_FRAME: u8 = 0x10;
pub const TYPE_PONG: u8 = 0x11;
pub const TYPE_STATUS_JSON: u8 = 0x12;
pub const TYPE_ACK: u8 = 0x13;
pub const TYPE_INPUT_JSON: u8 = 0x14;

/// CRC-8/MAXIM (poly 0x8C reflected, init 0x00) — matches firmware UsbBridge::crc8Maxim.
pub fn crc8_maxim(data: &[u8], init: u8) -> u8 {
    let mut crc = init;
    for &b in data {
        crc ^= b;
        for _ in 0..8 {
            crc = if (crc & 0x01) != 0 {
                (crc >> 1) ^ 0x8C
            } else {
                crc >> 1
            };
        }
    }
    crc
}

pub fn encode_packet(ptype: u8, payload: &[u8]) -> Vec<u8> {
    let len = payload.len();
    let mut out = Vec::with_capacity(6 + len);
    out.push(BRIDGE_SYNC_0);
    out.push(BRIDGE_SYNC_1);
    out.push(ptype);
    out.push((len & 0xFF) as u8);
    out.push(((len >> 8) & 0xFF) as u8);
    out.extend_from_slice(payload);
    let crc = crc8_maxim(&out[2..], 0x00);
    out.push(crc);
    out
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum DemuxItem {
    Packet { ptype: u8, payload: Vec<u8> },
    Log(String),
}

enum RxStage {
    Idle,
    Sync1,
    Type,
    LenL,
    LenH,
    Payload,
    Crc,
}

/// Pure byte-stream demuxer separating CRC8-verified UsbBridge binary frames
/// from interleaved UTF-8 text logs (handles arbitrary splits, sticky frames, bad CRC).
pub struct BridgeDemuxer {
    stage: RxStage,
    rx_type: u8,
    rx_len: usize,
    rx_payload: Vec<u8>,
    text_pending: Vec<u8>,
    text_buf: String,
}

impl Default for BridgeDemuxer {
    fn default() -> Self {
        Self::new()
    }
}

impl BridgeDemuxer {
    pub fn new() -> Self {
        Self {
            stage: RxStage::Idle,
            rx_type: 0,
            rx_len: 0,
            rx_payload: Vec::with_capacity(BRIDGE_MAX_PAYLOAD),
            text_pending: Vec::new(),
            text_buf: String::new(),
        }
    }

    fn flush_text(&mut self, out: &mut Vec<DemuxItem>) {
        if self.text_pending.is_empty() {
            return;
        }
        let s = String::from_utf8_lossy(&self.text_pending);
        self.text_buf.push_str(&s);
        self.text_pending.clear();
        while let Some(pos) = self.text_buf.find('\n') {
            let line: String = self.text_buf.drain(..=pos).collect();
            let trimmed = line.trim_end_matches(&['\r', '\n'][..]);
            if !trimmed.trim().is_empty() {
                out.push(DemuxItem::Log(trimmed.to_string()));
            }
        }
        if self.text_buf.len() > 2048 {
            let rest = std::mem::take(&mut self.text_buf);
            out.push(DemuxItem::Log(rest));
        }
    }

    pub fn push(&mut self, chunk: &[u8]) -> Vec<DemuxItem> {
        let mut out = Vec::new();
        for &b in chunk {
            match self.stage {
                RxStage::Idle => {
                    if b == BRIDGE_SYNC_0 {
                        self.stage = RxStage::Sync1;
                    } else {
                        self.text_pending.push(b);
                    }
                }
                RxStage::Sync1 => {
                    if b == BRIDGE_SYNC_1 {
                        self.flush_text(&mut out);
                        self.stage = RxStage::Type;
                    } else if b == BRIDGE_SYNC_0 {
                        self.text_pending.push(BRIDGE_SYNC_0);
                        self.stage = RxStage::Sync1;
                    } else {
                        self.text_pending.push(BRIDGE_SYNC_0);
                        self.text_pending.push(b);
                        self.stage = RxStage::Idle;
                    }
                }
                RxStage::Type => {
                    self.rx_type = b;
                    self.stage = RxStage::LenL;
                }
                RxStage::LenL => {
                    self.rx_len = b as usize;
                    self.stage = RxStage::LenH;
                }
                RxStage::LenH => {
                    self.rx_len |= (b as usize) << 8;
                    self.rx_payload.clear();
                    if self.rx_len > BRIDGE_MAX_PAYLOAD {
                        self.stage = RxStage::Idle;
                    } else if self.rx_len == 0 {
                        self.stage = RxStage::Crc;
                    } else {
                        self.stage = RxStage::Payload;
                    }
                }
                RxStage::Payload => {
                    self.rx_payload.push(b);
                    if self.rx_payload.len() >= self.rx_len {
                        self.stage = RxStage::Crc;
                    }
                }
                RxStage::Crc => {
                    let hdr = [
                        self.rx_type,
                        (self.rx_len & 0xFF) as u8,
                        ((self.rx_len >> 8) & 0xFF) as u8,
                    ];
                    let crc = crc8_maxim(&self.rx_payload, crc8_maxim(&hdr, 0x00));
                    if crc == b {
                        out.push(DemuxItem::Packet {
                            ptype: self.rx_type,
                            payload: self.rx_payload.clone(),
                        });
                    }
                    self.stage = RxStage::Idle;
                }
            }
        }
        self.flush_text(&mut out);
        out
    }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct UsbPortInfo {
    pub port_name: String,
    pub vid: Option<u16>,
    pub pid: Option<u16>,
    pub is_vfd: bool,
    pub product: String,
    pub manufacturer: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct UsbStatePayload {
    pub connected: bool,
    pub port_name: String,
    pub bridge_ready: bool,
    pub fw_version: String,
    pub detail: String,
}

struct PendingWaiters {
    pong: VecDeque<oneshot::Sender<String>>,
    status: VecDeque<oneshot::Sender<String>>,
    ack: VecDeque<oneshot::Sender<String>>,
    input: VecDeque<oneshot::Sender<String>>,
}

struct SessionHandle {
    writer: Arc<Mutex<Box<dyn SerialPort>>>,
    stop_flag: Arc<AtomicBool>,
    bridge_ready: Arc<AtomicBool>,
    waiters: Arc<Mutex<PendingWaiters>>,
    reader_thread: Option<JoinHandle<()>>,
}

pub struct UsbManager {
    session: Mutex<Option<SessionHandle>>,
}

impl Default for UsbManager {
    fn default() -> Self {
        Self::new()
    }
}

impl UsbManager {
    pub fn new() -> Self {
        Self {
            session: Mutex::new(None),
        }
    }

    pub fn list_ports() -> Vec<UsbPortInfo> {
        let mut out = Vec::new();
        if let Ok(ports) = serialport::available_ports() {
            for p in ports {
                let (vid, pid, product, manufacturer) = match p.port_type {
                    SerialPortType::UsbPort(u) => (
                        Some(u.vid),
                        Some(u.pid),
                        u.product.unwrap_or_default(),
                        u.manufacturer.unwrap_or_default(),
                    ),
                    _ => (None, None, String::new(), String::new()),
                };
                let is_vfd = vid == Some(ESPRESSIF_VID);
                out.push(UsbPortInfo {
                    port_name: p.port_name,
                    vid,
                    pid,
                    is_vfd,
                    product,
                    manufacturer,
                });
            }
        }
        out.sort_by(|a, b| {
            b.is_vfd
                .cmp(&a.is_vfd)
                .then_with(|| {
                    (b.pid == Some(ESPRESSIF_S3_PID)).cmp(&(a.pid == Some(ESPRESSIF_S3_PID)))
                })
                .then_with(|| a.port_name.cmp(&b.port_name))
        });
        out
    }

    fn write_packet(writer: &Arc<Mutex<Box<dyn SerialPort>>>, ptype: u8, payload: &[u8]) -> Result<(), String> {
        let pkt = encode_packet(ptype, payload);
        let mut guard = writer.lock().map_err(|_| "USB 写锁异常".to_string())?;
        guard.write_all(&pkt).map_err(|e| format!("USB 写入失败: {e}"))?;
        let _ = guard.flush();
        Ok(())
    }

    pub fn disconnect(&self) {
        let handle = self.session.lock().ok().and_then(|mut g| g.take());
        if let Some(mut h) = handle {
            if h.bridge_ready.load(Ordering::Relaxed) {
                let _ = Self::write_packet(&h.writer, TYPE_MIRROR_CTRL, &[0u8]);
                thread::sleep(Duration::from_millis(30));
            }
            h.stop_flag.store(true, Ordering::SeqCst);
            if let Some(th) = h.reader_thread.take() {
                let _ = th.join();
            }
            // Drop writer explicitly to release COM port handle immediately.
            drop(h.writer);
        }
    }

    pub fn connect(
        &self,
        port_name: Option<String>,
        app: AppHandle,
        frame_channel: Option<Channel<InvokeResponseBody>>,
    ) -> Result<UsbStatePayload, String> {
        self.disconnect();

        let target = match port_name.map(|s| s.trim().to_string()).filter(|s| !s.is_empty()) {
            Some(p) => p,
            None => {
                let ports = Self::list_ports();
                ports
                    .into_iter()
                    .find(|p| p.is_vfd)
                    .map(|p| p.port_name)
                    .ok_or_else(|| "未检测到 ESP32-S3 (VID:303A) 串口，请确认 USB 数据线已连接".to_string())?
            }
        };

        // Open at 115200 with DTR=false, RTS=false to NEVER reset the ESP32-S3!
        let mut port = serialport::new(&target, 115_200)
            .timeout(Duration::from_millis(20))
            .open()
            .map_err(|e| format!("无法打开串口 {target}: {e}"))?;
        let _ = port.write_data_terminal_ready(false);
        let _ = port.write_request_to_send(false);

        let mut reader_port = port
            .try_clone()
            .map_err(|e| format!("无法克隆串口读取句柄: {e}"))?;
        let writer = Arc::new(Mutex::new(port));
        let stop_flag = Arc::new(AtomicBool::new(false));
        let bridge_ready = Arc::new(AtomicBool::new(false));
        let fw_version = Arc::new(Mutex::new(String::new()));
        let waiters = Arc::new(Mutex::new(PendingWaiters {
            pong: VecDeque::new(),
            status: VecDeque::new(),
            ack: VecDeque::new(),
            input: VecDeque::new(),
        }));

        // Register pong waiter before sending initial PING
        let (pong_tx, pong_rx) = oneshot::channel::<String>();
        if let Ok(mut w) = waiters.lock() {
            w.pong.push_back(pong_tx);
        }

        let stop_bg = stop_flag.clone();
        let ready_bg = bridge_ready.clone();
        let fw_bg = fw_version.clone();
        let waiters_bg = waiters.clone();
        let writer_bg = writer.clone();
        let port_bg = target.clone();
        let app_bg = app.clone();

        let reader_thread = thread::Builder::new()
            .name("vfd-usb-rx".to_string())
            .spawn(move || {
                let mut demux = BridgeDemuxer::new();
                let mut buf = [0u8; 4096];
                let mut last_ping = Instant::now();
                let b64 = base64::engine::general_purpose::STANDARD;

                while !stop_bg.load(Ordering::Relaxed) {
                    if last_ping.elapsed() >= Duration::from_millis(1500) {
                        let _ = Self::write_packet(&writer_bg, TYPE_PING, &[]);
                        last_ping = Instant::now();
                    }
                    match reader_port.read(&mut buf) {
                        Ok(0) => {}
                        Ok(n) => {
                            for item in demux.push(&buf[..n]) {
                                match item {
                                    DemuxItem::Packet { ptype, payload } => {
                                        match ptype {
                                            TYPE_VM_FRAME => {
                                                if payload.len() >= 8 && &payload[0..2] == b"VM" {
                                                    if !ready_bg.swap(true, Ordering::Relaxed) {
                                                        let _ = app_bg.emit(
                                                            "vfd://usb-state",
                                                            UsbStatePayload {
                                                                connected: true,
                                                                port_name: port_bg.clone(),
                                                                bridge_ready: true,
                                                                fw_version: fw_bg.lock().map(|s| s.clone()).unwrap_or_default(),
                                                                detail: format!("USB 60FPS · {port_bg} 直连"),
                                                            },
                                                        );
                                                    }
                                                    if let Some(ref ch) = frame_channel {
                                                        let _ = ch.send(InvokeResponseBody::Raw(payload));
                                                    } else {
                                                        let _ = app_bg.emit("vfd://vm-frame-b64", b64.encode(&payload));
                                                    }
                                                }
                                            }
                                            TYPE_PONG => {
                                                let ver = String::from_utf8_lossy(&payload).to_string();
                                                if let Ok(mut f) = fw_bg.lock() {
                                                    *f = ver.clone();
                                                }
                                                let was_ready = ready_bg.swap(true, Ordering::Relaxed);
                                                if let Ok(mut w) = waiters_bg.lock() {
                                                    if let Some(tx) = w.pong.pop_front() {
                                                        let _ = tx.send(ver.clone());
                                                    }
                                                }
                                                if !was_ready {
                                                    let _ = app_bg.emit(
                                                        "vfd://usb-state",
                                                        UsbStatePayload {
                                                            connected: true,
                                                            port_name: port_bg.clone(),
                                                            bridge_ready: true,
                                                            fw_version: ver.clone(),
                                                            detail: format!("USB 60FPS · {port_bg} 直连 ({ver})"),
                                                        },
                                                    );
                                                }
                                            }
                                            TYPE_STATUS_JSON => {
                                                let json_str = String::from_utf8_lossy(&payload).to_string();
                                                let _ = app_bg.emit("vfd://status", &json_str);
                                                if let Ok(mut w) = waiters_bg.lock() {
                                                    if let Some(tx) = w.status.pop_front() {
                                                        let _ = tx.send(json_str);
                                                    }
                                                }
                                            }
                                            TYPE_INPUT_JSON => {
                                                let json_str = String::from_utf8_lossy(&payload).to_string();
                                                if let Ok(mut w) = waiters_bg.lock() {
                                                    if let Some(tx) = w.input.pop_front() {
                                                        let _ = tx.send(json_str);
                                                    }
                                                }
                                            }
                                            TYPE_ACK => {
                                                let ack = String::from_utf8_lossy(&payload).to_string();
                                                if let Ok(mut w) = waiters_bg.lock() {
                                                    if let Some(tx) = w.ack.pop_front() {
                                                        let _ = tx.send(ack);
                                                    }
                                                }
                                            }
                                            _ => {}
                                        }
                                    }
                                    DemuxItem::Log(line) => {
                                        let _ = app_bg.emit("vfd://log", line);
                                    }
                                }
                            }
                        }
                        Err(ref e) if e.kind() == std::io::ErrorKind::TimedOut => {}
                        Err(e) => {
                            let _ = app_bg.emit(
                                "vfd://usb-state",
                                UsbStatePayload {
                                    connected: false,
                                    port_name: port_bg.clone(),
                                    bridge_ready: false,
                                    fw_version: String::new(),
                                    detail: format!("USB 已断开: {e}"),
                                },
                            );
                            break;
                        }
                    }
                }
            })
            .map_err(|e| format!("无法启动 USB 接收线程: {e}"))?;

        // Kick off UsbBridge handshake immediately
        let _ = Self::write_packet(&writer, TYPE_PING, &[]);

        {
            let mut guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
            *guard = Some(SessionHandle {
                writer: writer.clone(),
                stop_flag,
                bridge_ready: bridge_ready.clone(),
                waiters,
                reader_thread: Some(reader_thread),
            });
        }

        // Wait up to 900ms for PONG handshake without blocking UI forever
        let mut fw_str = String::new();
        let deadline = Instant::now() + Duration::from_millis(900);
        let mut rx = pong_rx;
        while Instant::now() < deadline {
            match rx.try_recv() {
                Ok(ver) => {
                    fw_str = ver;
                    break;
                }
                Err(oneshot::error::TryRecvError::Closed) => break,
                Err(oneshot::error::TryRecvError::Empty) => {
                    thread::sleep(Duration::from_millis(15));
                }
            }
        }

        let ready = bridge_ready.load(Ordering::Relaxed);
        if ready {
            let _ = Self::write_packet(&writer, TYPE_MIRROR_CTRL, &[1u8]);
        }

        let detail = if ready {
            if fw_str.is_empty() {
                format!("USB 60FPS · {target} 直连")
            } else {
                format!("USB 60FPS · {target} 直连 ({fw_str})")
            }
        } else {
            format!("已打开 {target}（未收到 UsbBridge 握手，当前为串口日志模式）")
        };

        Ok(UsbStatePayload {
            connected: true,
            port_name: target,
            bridge_ready: ready,
            fw_version: fw_str,
            detail,
        })
    }

    pub fn send_cmd(&self, cmd: &str) -> Result<bool, String> {
        let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
        let Some(ref h) = *guard else {
            return Ok(false);
        };
        if h.bridge_ready.load(Ordering::Relaxed) {
            Self::write_packet(&h.writer, TYPE_CMD, cmd.as_bytes())?;
        } else {
            let mut w = h.writer.lock().map_err(|_| "USB 写锁异常".to_string())?;
            w.write_all(cmd.as_bytes()).map_err(|e| e.to_string())?;
            w.write_all(b"\r\n").map_err(|e| e.to_string())?;
            let _ = w.flush();
        }
        Ok(true)
    }

    pub fn write_raw_line(&self, line: &str) -> Result<bool, String> {
        let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
        let Some(ref h) = *guard else {
            return Ok(false);
        };
        let mut w = h.writer.lock().map_err(|_| "USB 写锁异常".to_string())?;
        w.write_all(line.as_bytes()).map_err(|e| e.to_string())?;
        w.write_all(b"\r\n").map_err(|e| e.to_string())?;
        let _ = w.flush();
        Ok(true)
    }

    pub fn set_mirror(&self, enabled: bool) -> Result<(), String> {
        let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
        let Some(ref h) = *guard else {
            return Err("USB 未连接".to_string());
        };
        Self::write_packet(&h.writer, TYPE_MIRROR_CTRL, &[u8::from(enabled)])
    }

    pub async fn get_status(&self) -> Result<String, String> {
        let (writer, rx) = {
            let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
            let Some(ref h) = *guard else {
                return Err("USB 未连接".to_string());
            };
            if !h.bridge_ready.load(Ordering::Relaxed) {
                return Err("UsbBridge 尚未就绪".to_string());
            }
            let (tx, rx) = oneshot::channel();
            h.waiters
                .lock()
                .map_err(|_| "USB 等待队列异常".to_string())?
                .status
                .push_back(tx);
            (h.writer.clone(), rx)
        };
        Self::write_packet(&writer, TYPE_GET_STATUS, &[])?;
        match tokio::time::timeout(Duration::from_secs(2), rx).await {
            Ok(Ok(json_str)) => Ok(json_str),
            Ok(Err(_)) => Err("USB 状态通道已关闭".to_string()),
            Err(_) => Err("USB 状态查询超时 (2s)".to_string()),
        }
    }

    pub async fn set_kv(&self, kv: &str) -> Result<String, String> {
        let (writer, rx) = {
            let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
            let Some(ref h) = *guard else {
                return Err("USB 未连接".to_string());
            };
            if !h.bridge_ready.load(Ordering::Relaxed) {
                return Err("UsbBridge 尚未就绪".to_string());
            }
            let (tx, rx) = oneshot::channel();
            h.waiters
                .lock()
                .map_err(|_| "USB 等待队列异常".to_string())?
                .ack
                .push_back(tx);
            (h.writer.clone(), rx)
        };
        Self::write_packet(&writer, TYPE_SET_KV, kv.as_bytes())?;
        match tokio::time::timeout(Duration::from_secs(2), rx).await {
            Ok(Ok(ack)) => Ok(ack),
            Ok(Err(_)) => Err("USB ACK 通道已关闭".to_string()),
            Err(_) => Err("USB SET_KV 应答超时 (2s)".to_string()),
        }
    }

    pub fn send_canvas_frame(&self, payload: &[u8]) -> Result<(), String> {
        if payload.len() != 4048 && payload.len() != 2024 {
            return Err("canvas frame must be 4048B or 2024B".to_string());
        }
        let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
        let Some(ref h) = *guard else {
            return Err("USB 未连接".to_string());
        };
        if !h.bridge_ready.load(Ordering::Relaxed) {
            return Err("UsbBridge 尚未就绪".to_string());
        }
        Self::write_packet(&h.writer, TYPE_CANVAS_FRAME, payload)
    }

    pub fn release_canvas(&self) -> Result<(), String> {
        let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
        let Some(ref h) = *guard else {
            return Err("USB 未连接".to_string());
        };
        if !h.bridge_ready.load(Ordering::Relaxed) {
            return Err("UsbBridge 尚未就绪".to_string());
        }
        Self::write_packet(&h.writer, TYPE_CANVAS_REL, &[])
    }

    pub async fn get_input_events(&self, since_seq: u32) -> Result<String, String> {
        let (writer, rx) = {
            let guard = self.session.lock().map_err(|_| "USB 会话锁异常".to_string())?;
            let Some(ref h) = *guard else {
                return Err("USB 未连接".to_string());
            };
            if !h.bridge_ready.load(Ordering::Relaxed) {
                return Err("UsbBridge 尚未就绪".to_string());
            }
            let (tx, rx) = oneshot::channel();
            h.waiters
                .lock()
                .map_err(|_| "USB 等待队列异常".to_string())?
                .input
                .push_back(tx);
            (h.writer.clone(), rx)
        };
        Self::write_packet(&writer, TYPE_GET_INPUT, &since_seq.to_le_bytes())?;
        match tokio::time::timeout(Duration::from_secs(2), rx).await {
            Ok(Ok(json_str)) => Ok(json_str),
            Ok(Err(_)) => Err("USB 输入通道已关闭".to_string()),
            Err(_) => Err("USB 输入轮询超时 (2s)".to_string()),
        }
    }
}

#[tauri::command]
pub fn usb_list_ports() -> Vec<UsbPortInfo> {
    UsbManager::list_ports()
}

#[tauri::command]
pub fn usb_connect(
    port_name: Option<String>,
    on_frame: Channel<InvokeResponseBody>,
    app: AppHandle,
    mgr: State<'_, Arc<UsbManager>>,
) -> Result<UsbStatePayload, String> {
    mgr.connect(port_name, app, Some(on_frame))
}

#[tauri::command]
pub fn usb_disconnect(mgr: State<'_, Arc<UsbManager>>) {
    mgr.disconnect();
}

#[tauri::command]
pub fn usb_send_cmd(cmd: String, mgr: State<'_, Arc<UsbManager>>) -> Result<bool, String> {
    mgr.send_cmd(&cmd)
}

#[tauri::command]
pub fn usb_write_raw(line: String, mgr: State<'_, Arc<UsbManager>>) -> Result<bool, String> {
    mgr.write_raw_line(&line)
}

#[tauri::command]
pub fn usb_set_mirror(enabled: bool, mgr: State<'_, Arc<UsbManager>>) -> Result<(), String> {
    mgr.set_mirror(enabled)
}

#[tauri::command]
pub async fn usb_get_status(mgr: State<'_, Arc<UsbManager>>) -> Result<String, String> {
    mgr.get_status().await
}

#[tauri::command]
pub async fn usb_set_kv(kv: String, mgr: State<'_, Arc<UsbManager>>) -> Result<String, String> {
    mgr.set_kv(&kv).await
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crc8_maxim_standard_vector() {
        // Standard CRC-8/MAXIM reflected (poly 0x8C, init 0x00) test vector: "123456789" -> 0xA1
        assert_eq!(crc8_maxim(b"123456789", 0x00), 0xA1);
        assert_eq!(crc8_maxim(b"", 0x00), 0x00);
    }

    #[test]
    fn demux_handles_split_sticky_logs_and_bad_crc() {
        let mut d = BridgeDemuxer::new();
        let pkt1 = encode_packet(TYPE_PONG, b"V4.0-FW33B");
        let pkt2 = encode_packet(TYPE_CMD, b"K:ok");
        let mut bad = encode_packet(TYPE_ACK, b"NOPE");
        let last = bad.len() - 1;
        bad[last] ^= 0x55;

        let mut stream = Vec::new();
        stream.extend_from_slice(b"boot ok\r\n");
        stream.extend_from_slice(&[0xAA, b'X']); // stray 0xAA byte inside text
        stream.extend_from_slice(b"next line\n");
        stream.extend_from_slice(&pkt1);
        stream.extend_from_slice(&bad);
        stream.extend_from_slice(&pkt2);

        // Feed byte-by-byte to stress chunk boundary splitting
        let mut items = Vec::new();
        for b in stream {
            items.extend(d.push(&[b]));
        }

        let packets: Vec<(u8, Vec<u8>)> = items
            .iter()
            .filter_map(|it| match it {
                DemuxItem::Packet { ptype, payload } => Some((*ptype, payload.clone())),
                _ => None,
            })
            .collect();
        let logs: Vec<String> = items
            .iter()
            .filter_map(|it| match it {
                DemuxItem::Log(s) => Some(s.clone()),
                _ => None,
            })
            .collect();

        assert_eq!(packets.len(), 2);
        assert_eq!(packets[0], (TYPE_PONG, b"V4.0-FW33B".to_vec()));
        assert_eq!(packets[1], (TYPE_CMD, b"K:ok".to_vec()));
        assert!(logs.iter().any(|l| l.contains("boot ok")));
        assert!(logs.iter().any(|l| l.contains("next line")));
    }
}
