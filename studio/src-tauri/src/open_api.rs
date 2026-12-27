use crate::usb_native::UsbManager;
use crate::wifi_proxy::is_safe_vfd_host;
use chrono::Local;
use reqwest::Client;
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tauri::State;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::oneshot;

const MAX_CALL_LOGS: usize = 20;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct OpenApiConfig {
    pub enabled: bool,
    pub port: u16,
    pub require_key: bool,
    pub api_key: String,
}

impl Default for OpenApiConfig {
    fn default() -> Self {
        Self {
            enabled: true,
            port: 41740,
            require_key: false,
            api_key: String::new(),
        }
    }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct OpenApiLogEntry {
    pub time: String,
    pub method: String,
    pub path: String,
    pub status: u16,
    pub note: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct OpenApiStatusView {
    pub running: bool,
    pub enabled: bool,
    pub port: u16,
    pub bind_addr: String,
    pub require_key: bool,
    pub api_key: String,
    pub transport_mode: String,
    pub wifi_host: String,
    pub logs: Vec<OpenApiLogEntry>,
}

struct SharedState {
    cfg: OpenApiConfig,
    running: bool,
    transport_mode: String, // "usb" | "wifi" | "disconnected"
    wifi_host: String,
    logs: VecDeque<OpenApiLogEntry>,
    stop_tx: Option<oneshot::Sender<()>>,
}

pub struct OpenApiServer {
    shared: Arc<Mutex<SharedState>>,
    usb_mgr: Arc<UsbManager>,
}

impl OpenApiServer {
    pub fn new(usb_mgr: Arc<UsbManager>) -> Self {
        Self {
            shared: Arc::new(Mutex::new(SharedState {
                cfg: OpenApiConfig::default(),
                running: false,
                transport_mode: "disconnected".to_string(),
                wifi_host: "192.168.137.63".to_string(),
                logs: VecDeque::with_capacity(MAX_CALL_LOGS),
                stop_tx: None,
            })),
            usb_mgr,
        }
    }

    pub fn set_transport(&self, mode: &str, wifi_host: &str) {
        if let Ok(mut g) = self.shared.lock() {
            g.transport_mode = mode.to_string();
            let clean = wifi_host
                .trim()
                .trim_start_matches("http://")
                .trim_start_matches("https://")
                .trim_end_matches('/');
            if !clean.is_empty() {
                g.wifi_host = clean.to_string();
            }
        }
    }

    pub fn status(&self) -> OpenApiStatusView {
        let g = self.shared.lock().unwrap();
        OpenApiStatusView {
            running: g.running,
            enabled: g.cfg.enabled,
            port: g.cfg.port,
            bind_addr: format!("127.0.0.1:{}", g.cfg.port),
            require_key: g.cfg.require_key,
            api_key: g.cfg.api_key.clone(),
            transport_mode: g.transport_mode.clone(),
            wifi_host: g.wifi_host.clone(),
            logs: g.logs.iter().cloned().collect(),
        }
    }

    pub fn stop(&self) {
        let tx_opt = self.shared.lock().ok().and_then(|mut g| {
            g.running = false;
            g.stop_tx.take()
        });
        if let Some(tx) = tx_opt {
            let _ = tx.send(());
        }
    }

    pub fn start_with_runtime(&self, port: u16) -> Result<(), String> {
        self.stop();
        let addr = format!("127.0.0.1:{port}");
        let (stop_tx, mut stop_rx) = oneshot::channel::<()>();
        {
            let mut g = self.shared.lock().map_err(|_| "锁异常".to_string())?;
            g.cfg.enabled = true;
            g.cfg.port = port;
            g.stop_tx = Some(stop_tx);
            g.running = true;
        }
        let shared = self.shared.clone();
        let usb = self.usb_mgr.clone();

        tauri::async_runtime::spawn(async move {
            let listener = match TcpListener::bind(&addr).await {
                Ok(l) => l,
                Err(e) => {
                    if let Ok(mut g) = shared.lock() {
                        g.running = false;
                        push_log_locked(&mut g.logs, "SYS", "/v1", 500, &format!("绑定失败: {e}"));
                    }
                    return;
                }
            };
            loop {
                tokio::select! {
                    _ = &mut stop_rx => break,
                    accepted = listener.accept() => {
                        match accepted {
                            Ok((stream, _)) => {
                                let sh = shared.clone();
                                let um = usb.clone();
                                tauri::async_runtime::spawn(async move {
                                    let _ = handle_conn(stream, sh, um).await;
                                });
                            }
                            Err(_) => break,
                        }
                    }
                }
            }
            if let Ok(mut g) = shared.lock() {
                g.running = false;
            }
        });
        Ok(())
    }

    pub fn configure(&self, cfg: OpenApiConfig) -> Result<OpenApiStatusView, String> {
        let port = if cfg.port < 1024 { 41740 } else { cfg.port };
        let mut next = cfg;
        next.port = port;
        let should_start = next.enabled;
        if let Ok(mut g) = self.shared.lock() {
            g.cfg = next;
        }
        if should_start {
            self.start_with_runtime(port)?;
        } else {
            self.stop();
        }
        Ok(self.status())
    }
}

fn push_log_locked(logs: &mut VecDeque<OpenApiLogEntry>, method: &str, path: &str, status: u16, note: &str) {
    let ts = Local::now().format("%H:%M:%S").to_string();
    logs.push_front(OpenApiLogEntry {
        time: ts,
        method: method.to_string(),
        path: path.to_string(),
        status,
        note: note.chars().take(80).collect(),
    });
    while logs.len() > MAX_CALL_LOGS {
        logs.pop_back();
    }
}

pub fn check_api_key(require_key: bool, expected_key: &str, header_key: Option<&str>) -> bool {
    if !require_key || expected_key.is_empty() {
        return true;
    }
    header_key.map(|k| k.trim() == expected_key).unwrap_or(false)
}

pub fn build_openapi_spec(port: u16) -> serde_json::Value {
    serde_json::json!({
        "openapi": "3.0.3",
        "info": {
            "title": "GP1247AI Studio Local Open API",
            "version": "1.0.0",
            "description": "Local loopback API (127.0.0.1) to control GP1247AI VFD Terminal transparently over Wi-Fi or USB."
        },
        "servers": [{ "url": format!("http://127.0.0.1:{port}") }],
        "paths": {
            "/v1/health": { "get": { "summary": "Studio & active transport health" } },
            "/v1/status": { "get": { "summary": "Full real-time device status JSON" } },
            "/v1/command": {
                "post": {
                    "summary": "Send short control command (K:ok, A:0, T:1, L:1, B:1, W:1)",
                    "requestBody": { "required": true }
                }
            },
            "/v1/notify": {
                "post": {
                    "summary": "Push custom notification popup to VFD",
                    "requestBody": { "required": true }
                }
            },
            "/v1/cards/{slot}": {
                "post": {
                    "summary": "Update Briefing 05/06 custom card slot (0..3)"
                }
            },
            "/v1/buzzer/test": {
                "post": {
                    "summary": "Preview built-in buzzer melody (0..5 or chord/pomo/msg/ai/sit/level)"
                }
            }
        }
    })
}

async fn write_http_json(stream: &mut TcpStream, code: u16, reason: &str, body: &str) {
    let resp = format!(
        "HTTP/1.1 {code} {reason}\r\n\
         Content-Type: application/json; charset=utf-8\r\n\
         Access-Control-Allow-Origin: *\r\n\
         Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n\
         Access-Control-Allow-Headers: Content-Type, X-API-Key\r\n\
         Cache-Control: no-store\r\n\
         Content-Length: {}\r\n\
         Connection: close\r\n\r\n{}",
        body.len(),
        body
    );
    let _ = stream.write_all(resp.as_bytes()).await;
    let _ = stream.flush().await;
}

fn url_enc(s: &str) -> String {
    let mut out = String::with_capacity(s.len() * 2);
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

async fn forward_wifi_form(host: &str, path: &str, form_body: &str) -> Result<(u16, String), String> {
    if !is_safe_vfd_host(host) {
        return Err(format!("非法主机地址: {host}"));
    }
    let client = Client::builder()
        .timeout(Duration::from_secs(6))
        .build()
        .map_err(|e| e.to_string())?;
    let url = format!("http://{host}{path}");
    let res = client
        .post(&url)
        .header("Content-Type", "application/x-www-form-urlencoded")
        .body(form_body.to_string())
        .send()
        .await
        .map_err(|e| format!("Wi-Fi 请求失败: {e}"))?;
    let st = res.status().as_u16();
    let txt = res.text().await.unwrap_or_default();
    Ok((st, txt))
}

async fn handle_conn(
    mut stream: TcpStream,
    shared: Arc<Mutex<SharedState>>,
    usb: Arc<UsbManager>,
) -> Result<(), std::io::Error> {
    let mut buf = vec![0u8; 16384];
    let mut total = 0usize;
    // Read headers (and body if Content-Length fits)
    loop {
        let n = stream.read(&mut buf[total..]).await?;
        if n == 0 {
            break;
        }
        total += n;
        if let Some(pos) = buf[..total].windows(4).position(|w| w == b"\r\n\r\n") {
            let hdr_str = String::from_utf8_lossy(&buf[..pos]);
            let cl = hdr_str
                .lines()
                .find_map(|l| {
                    let (k, v) = l.split_once(':')?;
                    if k.eq_ignore_ascii_case("content-length") {
                        v.trim().parse::<usize>().ok()
                    } else {
                        None
                    }
                })
                .unwrap_or(0);
            if total >= pos + 4 + cl || total >= buf.len() {
                break;
            }
        }
        if total >= buf.len() {
            break;
        }
    }
    if total == 0 {
        return Ok(());
    }
    let Some(hdr_end) = buf[..total].windows(4).position(|w| w == b"\r\n\r\n") else {
        write_http_json(&mut stream, 400, "Bad Request", r#"{"ok":false,"err":"bad_http"}"#).await;
        return Ok(());
    };
    let hdr_str = String::from_utf8_lossy(&buf[..hdr_end]).to_string();
    let body_str = String::from_utf8_lossy(&buf[hdr_end + 4..total]).to_string();
    let mut lines = hdr_str.lines();
    let req_line = lines.next().unwrap_or("");
    let mut parts = req_line.split_whitespace();
    let method = parts.next().unwrap_or("GET").to_uppercase();
    let raw_path = parts.next().unwrap_or("/");
    let path = raw_path.split('?').next().unwrap_or("/");

    if method == "OPTIONS" {
        write_http_json(&mut stream, 204, "No Content", "").await;
        return Ok(());
    }

    let api_key_hdr = hdr_str.lines().find_map(|l| {
        let (k, v) = l.split_once(':')?;
        if k.eq_ignore_ascii_case("x-api-key") {
            Some(v.trim().to_string())
        } else {
            None
        }
    });

    let (require_key, expected_key, port, t_mode, wifi_host) = {
        let g = shared.lock().unwrap();
        (
            g.cfg.require_key,
            g.cfg.api_key.clone(),
            g.cfg.port,
            g.transport_mode.clone(),
            g.wifi_host.clone(),
        )
    };

    // /v1/health & /v1/openapi.json stay accessible without API key for easy onboarding
    let public_route = path == "/v1/health" || path == "/v1/openapi.json";
    if !public_route && !check_api_key(require_key, &expected_key, api_key_hdr.as_deref()) {
        if let Ok(mut g) = shared.lock() {
            push_log_locked(&mut g.logs, &method, path, 401, "missing/invalid X-API-Key");
        }
        write_http_json(&mut stream, 401, "Unauthorized", r#"{"ok":false,"err":"invalid_api_key"}"#).await;
        return Ok(());
    }

    let (code, reason, resp_body, note) = match (method.as_str(), path) {
        ("GET", "/v1/health") => {
            let connected = t_mode == "usb" || t_mode == "wifi";
            let j = serde_json::json!({
                "ok": true,
                "studioVersion": "1.0.0",
                "transportMode": t_mode,
                "connected": connected,
                "host": wifi_host
            });
            (200, "OK", j.to_string(), "ok".to_string())
        }
        ("GET", "/v1/openapi.json") => {
            (200, "OK", build_openapi_spec(port).to_string(), "spec".to_string())
        }
        ("GET", "/v1/status") => {
            if t_mode == "usb" {
                match usb.get_status().await {
                    Ok(s) => (200, "OK", s, "via usb".to_string()),
                    Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e}).to_string(), e),
                }
            } else if is_safe_vfd_host(&wifi_host) {
                match Client::builder().timeout(Duration::from_secs(4)).build() {
                    Ok(c) => match c.get(format!("http://{wifi_host}/api/status")).send().await {
                        Ok(r) if r.status().is_success() => {
                            let txt = r.text().await.unwrap_or_default();
                            (200, "OK", txt, "via wifi".to_string())
                        }
                        Ok(r) => (r.status().as_u16(), "Bad Gateway", r#"{"ok":false,"err":"device_http_err"}"#.to_string(), "http err".to_string()),
                        Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e.to_string()}).to_string(), "offline".to_string()),
                    },
                    Err(e) => (500, "Internal Server Error", serde_json::json!({"ok":false,"err":e.to_string()}).to_string(), "client err".to_string()),
                }
            } else {
                (503, "Service Unavailable", r#"{"ok":false,"err":"disconnected"}"#.to_string(), "disconnected".to_string())
            }
        }
        ("POST", "/v1/command") => {
            let v: serde_json::Value = serde_json::from_str(&body_str).unwrap_or_default();
            let cmd = v.get("cmd").and_then(|x| x.as_str()).unwrap_or("").trim().to_string();
            if cmd.is_empty() {
                (400, "Bad Request", r#"{"ok":false,"err":"missing_cmd"}"#.to_string(), "missing cmd".to_string())
            } else if t_mode == "usb" {
                match usb.send_cmd(&cmd) {
                    Ok(true) => (200, "OK", serde_json::json!({"ok":true,"via":"usb","cmd":cmd}).to_string(), cmd),
                    Ok(false) => (503, "Service Unavailable", r#"{"ok":false,"err":"usb_not_ready"}"#.to_string(), "usb not ready".to_string()),
                    Err(e) => (500, "Internal Server Error", serde_json::json!({"ok":false,"err":e}).to_string(), e),
                }
            } else {
                let form = if let Some(rest) = cmd.strip_prefix("A:") {
                    ("/api/control", format!("app={}", url_enc(rest)))
                } else if let Some(rest) = cmd.strip_prefix("T:") {
                    ("/api/control", format!("uiTheme={}", url_enc(rest)))
                } else if let Some(rest) = cmd.strip_prefix("L:") {
                    ("/api/control", format!("lang={}", url_enc(rest)))
                } else if let Some(rest) = cmd.strip_prefix("B:") {
                    if rest == "1" { ("/api/control", "bootIntro=1".into()) }
                    else { ("/api/settings", format!("manualB={}", url_enc(rest))) }
                } else if let Some(rest) = cmd.strip_prefix("K:") {
                    ("/api/input", format!("key={}", url_enc(rest)))
                } else if let Some(rest) = cmd.strip_prefix("S:") {
                    ("/api/input/sw2", format!("event={}", url_enc(rest)))
                } else {
                    ("/api/control", format!("cmd={}", url_enc(&cmd)))
                };
                match forward_wifi_form(&wifi_host, form.0, &form.1).await {
                    Ok((st, txt)) => (st, "OK", serde_json::json!({"ok": st < 300, "via": "wifi", "reply": txt}).to_string(), cmd),
                    Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e}).to_string(), e),
                }
            }
        }
        ("POST", "/v1/notify") => {
            let v: serde_json::Value = serde_json::from_str(&body_str).unwrap_or_default();
            let title = v.get("title").and_then(|x| x.as_str()).unwrap_or("");
            let body = v.get("body").and_then(|x| x.as_str()).unwrap_or("");
            let prio = v.get("priority").and_then(|x| x.as_i64()).unwrap_or(0);
            let melody = v.get("melody").and_then(|x| x.as_i64()).unwrap_or(0);
            let source = v.get("source").and_then(|x| x.as_str()).unwrap_or("OPENAPI");
            let form = format!(
                "source={}&title={}&body={}&priority={}&melody={}",
                url_enc(source), url_enc(title), url_enc(body), prio, melody
            );
            match forward_wifi_form(&wifi_host, "/api/notify", &form).await {
                Ok((st, txt)) => (st, "OK", txt, format!("title={title}")),
                Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":"notify_requires_wifi","detail":e}).to_string(), "wifi req".to_string()),
            }
        }
        ("POST", "/v1/buzzer/test") => {
            let v: serde_json::Value = serde_json::from_str(&body_str).unwrap_or_default();
            let kind = if let Some(s) = v.get("melody").and_then(|x| x.as_str()) {
                s.to_string()
            } else if let Some(n) = v.get("melody").and_then(|x| x.as_i64()) {
                n.to_string()
            } else if let Some(s) = v.get("kind").and_then(|x| x.as_str()) {
                s.to_string()
            } else {
                "5".to_string()
            };
            let form = format!("kind={}", url_enc(&kind));
            match forward_wifi_form(&wifi_host, "/api/buzzer/test", &form).await {
                Ok((st, txt)) => (st, "OK", txt, format!("melody={kind}")),
                Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e}).to_string(), e),
            }
        }
        ("POST", p) if p.starts_with("/v1/cards/") => {
            let slot_str = &p["/v1/cards/".len()..];
            match slot_str.parse::<u8>() {
                Ok(slot) if slot <= 3 => {
                    let v: serde_json::Value = serde_json::from_str(&body_str).unwrap_or_default();
                    let title = v.get("title").and_then(|x| x.as_str()).unwrap_or("");
                    let value = v.get("value").and_then(|x| x.as_str()).unwrap_or("");
                    let sub = v.get("sub").and_then(|x| x.as_str()).unwrap_or("");
                    if t_mode == "usb" {
                        let t_c = title.replace('|', " ");
                        let v_c = value.replace('|', " ");
                        let s_c = sub.replace('|', " ");
                        let kv = format!("card{slot}={}", url_enc(&format!("{t_c}|{v_c}|{s_c}")));
                        match usb.set_kv(&kv).await {
                            Ok(ack) => (200, "OK", serde_json::json!({"ok":true,"via":"usb","ack":ack}).to_string(), format!("slot {slot}")),
                            Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e}).to_string(), e),
                        }
                    } else {
                        let form = format!("slot={slot}&title={}&value={}&sub={}", url_enc(title), url_enc(value), url_enc(sub));
                        match forward_wifi_form(&wifi_host, &format!("/api/card/{slot}"), &form).await {
                            Ok((st, txt)) => (st, "OK", txt, format!("slot {slot}")),
                            Err(e) => (503, "Service Unavailable", serde_json::json!({"ok":false,"err":e}).to_string(), e),
                        }
                    }
                }
                _ => (400, "Bad Request", r#"{"ok":false,"err":"invalid_slot_0_3"}"#.to_string(), "bad slot".to_string()),
            }
        }
        _ => (404, "Not Found", r#"{"ok":false,"err":"not_found"}"#.to_string(), "404".to_string()),
    };

    if let Ok(mut g) = shared.lock() {
        push_log_locked(&mut g.logs, &method, path, code, &note);
    }
    write_http_json(&mut stream, code, reason, &resp_body).await;
    Ok(())
}

#[tauri::command]
pub fn open_api_status(srv: State<'_, Arc<OpenApiServer>>) -> OpenApiStatusView {
    srv.status()
}

#[tauri::command]
pub fn open_api_configure(
    config: OpenApiConfig,
    srv: State<'_, Arc<OpenApiServer>>,
) -> Result<OpenApiStatusView, String> {
    srv.configure(config)
}

#[tauri::command]
pub fn open_api_set_transport(
    mode: String,
    wifi_host: String,
    srv: State<'_, Arc<OpenApiServer>>,
) {
    srv.set_transport(&mode, &wifi_host);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn api_key_check_logic() {
        assert!(check_api_key(false, "secret", None));
        assert!(check_api_key(true, "", None));
        assert!(!check_api_key(true, "secret", None));
        assert!(!check_api_key(true, "secret", Some("wrong")));
        assert!(check_api_key(true, "secret", Some("secret")));
    }

    #[test]
    fn openapi_spec_exposes_all_v1_routes() {
        let spec = build_openapi_spec(41740);
        let paths = spec.get("paths").and_then(|v| v.as_object()).unwrap();
        for p in ["/v1/health", "/v1/status", "/v1/command", "/v1/notify", "/v1/cards/{slot}", "/v1/buzzer/test"] {
            assert!(paths.contains_key(p), "missing path {p}");
        }
    }
}
