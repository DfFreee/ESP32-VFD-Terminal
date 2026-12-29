use chrono::{Local, NaiveDate};
use reqwest::Client;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::Stdio;
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tauri::{AppHandle, Manager, State};
#[cfg(windows)]
use std::os::windows::process::CommandExt;

/// 6 built-in data source plugin templates for Briefing 05/06 summary slots (S1..S4).
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CardTemplateConfig {
    pub slot: u8,
    pub kind: String, // "manual" | "bilibili" | "github" | "countdown" | "json_url" | "pc_metric"
    pub title: String,
    pub value: String,
    pub sub: String,
    pub param1: String, // UID | owner/repo | YYYY-MM-DD | URL | metric key
    pub param2: String, // JSON dot-path (for json_url) | unit
    pub param3: String, // sub template (for json_url)
    pub interval_sec: u64,
    pub last_sync: String,
    pub last_ok: bool,
    pub last_msg: String,
}

impl CardTemplateConfig {
    pub fn default_slot(slot: u8) -> Self {
        Self {
            slot,
            kind: "manual".to_string(),
            title: String::new(),
            value: String::new(),
            sub: String::new(),
            param1: String::new(),
            param2: String::new(),
            param3: String::new(),
            interval_sec: 300,
            last_sync: String::new(),
            last_ok: false,
            last_msg: String::new(),
        }
    }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CardRenderResult {
    pub slot: u8,
    pub title: String,
    pub value: String,
    pub sub: String,
    pub ok: bool,
    pub message: String,
    pub synced_at: String,
}

pub struct CardPluginStore {
    path: PathBuf,
    items: Mutex<[CardTemplateConfig; 4]>,
}

impl CardPluginStore {
    pub fn load(app: &AppHandle) -> Self {
        let dir = app
            .path()
            .app_config_dir()
            .unwrap_or_else(|_| std::env::temp_dir().join("gp1247ai-studio"));
        let _ = fs::create_dir_all(&dir);
        let path = dir.join("card_templates.json");
        let defaults = [
            CardTemplateConfig::default_slot(0),
            CardTemplateConfig::default_slot(1),
            CardTemplateConfig::default_slot(2),
            CardTemplateConfig::default_slot(3),
        ];
        let items = fs::read_to_string(&path)
            .ok()
            .and_then(|s| serde_json::from_str::<Vec<CardTemplateConfig>>(&s).ok())
            .map(|v| {
                let mut arr = defaults.clone();
                for cfg in v {
                    let idx = cfg.slot as usize;
                    if idx < 4 {
                        arr[idx] = cfg;
                    }
                }
                arr
            })
            .unwrap_or(defaults);
        Self {
            path,
            items: Mutex::new(items),
        }
    }

    pub fn list(&self) -> Vec<CardTemplateConfig> {
        self.items.lock().map(|g| g.to_vec()).unwrap_or_default()
    }

    pub fn save_one(&self, cfg: CardTemplateConfig) -> Result<Vec<CardTemplateConfig>, String> {
        if cfg.slot > 3 {
            return Err("slot must be 0..3".to_string());
        }
        let snapshot = {
            let mut g = self.items.lock().map_err(|_| "锁异常".to_string())?;
            let idx = cfg.slot as usize;
            g[idx] = cfg;
            g.to_vec()
        };
        if let Ok(json) = serde_json::to_string_pretty(&snapshot) {
            let _ = fs::write(&self.path, json);
        }
        Ok(snapshot)
    }

    pub fn update_sync_status(&self, slot: u8, title: &str, value: &str, sub: &str, ok: bool, msg: &str, ts: &str) {
        if slot > 3 {
            return;
        }
        if let Ok(mut g) = self.items.lock() {
            let it = &mut g[slot as usize];
            if ok {
                it.title = title.to_string();
                it.value = value.to_string();
                it.sub = sub.to_string();
            }
            it.last_ok = ok;
            it.last_msg = msg.to_string();
            it.last_sync = ts.to_string();
            if let Ok(json) = serde_json::to_string_pretty(&g.to_vec()) {
                let _ = fs::write(&self.path, json);
            }
        }
    }
}

/// Resolves a dot-path like `data.balance`, `items.0.price`, or numeric object key `data.0`.
pub fn extract_json_path<'a>(root: &'a serde_json::Value, dot_path: &str) -> Option<&'a serde_json::Value> {
    let mut cur = root;
    for seg in dot_path.trim().split('.').filter(|s| !s.is_empty()) {
        if let Ok(idx) = seg.parse::<usize>() {
            cur = cur.get(idx).or_else(|| cur.get(seg))?;
        } else {
            cur = cur.get(seg)?;
        }
    }
    Some(cur)
}

/// Formats compact count (e.g. 12450 -> "1.25万" or "12450").
fn fmt_compact_cn(n: i64) -> String {
    if n.abs() >= 10000 {
        format!("{:.2}万", (n as f64) / 10000.0)
    } else {
        n.to_string()
    }
}

/// Pure offline countdown calculator (`YYYY-MM-DD` relative to `today`).
pub fn compute_countdown(event_title: &str, target_date_str: &str, today: NaiveDate) -> Result<(String, String, String), String> {
    let target = NaiveDate::parse_from_str(target_date_str.trim(), "%Y-%m-%d")
        .map_err(|_| "日期格式需为 YYYY-MM-DD".to_string())?;
    let diff = (target - today).num_days();
    let title = if event_title.trim().is_empty() {
        "倒数日".to_string()
    } else {
        event_title.trim().to_string()
    };
    let val = if diff > 0 {
        format!("{diff} 天")
    } else if diff == 0 {
        "就是今天".to_string()
    } else {
        format!("已过 {} 天", -diff)
    };
    Ok((title, val, target.format("%Y-%m-%d").to_string()))
}

fn read_pc_metric(metric_key: &str) -> (String, String, String) {
    let local = std::env::var("LOCALAPPDATA").unwrap_or_default();
    let json_path = PathBuf::from(&local).join("VFD_Terminal").join("sensors.json");
    let data = fs::read_to_string(&json_path)
        .ok()
        .and_then(|s| serde_json::from_str::<serde_json::Value>(&s).ok())
        .unwrap_or_default();

    match metric_key.trim() {
        "cpu_temp" => {
            let t = data.get("cpu_temp").and_then(|v| v.as_f64()).unwrap_or(0.0);
            if t > 1.0 {
                ("CPU 温度".into(), format!("{t:.1} C"), "实时监测".into())
            } else {
                ("CPU 温度".into(), "-- C".into(), "待管理员提权".into())
            }
        }
        "gpu_temp" => {
            let t = data.get("gpu_temp").and_then(|v| v.as_f64()).unwrap_or(0.0);
            ("GPU 温度".into(), if t > 1.0 { format!("{t:.1} C") } else { "-- C".into() }, "NVIDIA 真值".into())
        }
        "disk_c" => {
            #[cfg(windows)]
            {
                let out = std::process::Command::new("powershell")
                    .args(["-NoProfile", "-Command", "[math]::Round((Get-PSDrive C).Free/1GB,1)"])
                    .creation_flags(0x08000000)
                    .output()
                    .ok()
                    .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
                    .unwrap_or_default();
                let v = if out.is_empty() { "-- GB".into() } else { format!("{out} GB") };
                ("C 盘剩余".into(), v, "系统盘空间".into())
            }
            #[cfg(not(windows))]
            {
                ("C 盘剩余".into(), "-- GB".into(), "N/A".into())
            }
        }
        "disk_d" => {
            #[cfg(windows)]
            {
                let out = std::process::Command::new("powershell")
                    .args(["-NoProfile", "-Command", "[math]::Round((Get-PSDrive D).Free/1GB,1)"])
                    .creation_flags(0x08000000)
                    .output()
                    .ok()
                    .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
                    .unwrap_or_default();
                let v = if out.is_empty() { "-- GB".into() } else { format!("{out} GB") };
                ("D 盘剩余".into(), v, "数据盘空间".into())
            }
            #[cfg(not(windows))]
            {
                ("D 盘剩余".into(), "-- GB".into(), "N/A".into())
            }
        }
        _ => ("本机指标".into(), "--".into(), metric_key.to_string()),
    }
}

pub async fn evaluate_card_template(cfg: &CardTemplateConfig) -> Result<(String, String, String, String), String> {
    let client = Client::builder()
        .timeout(Duration::from_secs(6))
        .user_agent("GP1247AI-Studio/1.0")
        .build()
        .map_err(|e| e.to_string())?;

    match cfg.kind.as_str() {
        "manual" => Ok((cfg.title.clone(), cfg.value.clone(), cfg.sub.clone(), "手动内容".into())),
        "countdown" => {
            let today = Local::now().date_naive();
            let (t, v, s) = compute_countdown(&cfg.title, &cfg.param1, today)?;
            Ok((t, v, s, "离线计算".into()))
        }
        "pc_metric" => {
            let key = cfg.param1.clone();
            let (t, v, s) = tokio::task::spawn_blocking(move || read_pc_metric(&key))
                .await
                .unwrap_or_else(|_| ("本机指标".into(), "--".into(), "读取异常".into()));
            let title = if cfg.title.trim().is_empty() { t } else { cfg.title.trim().to_string() };
            Ok((title, v, s, "本机实时".into()))
        }
        "bilibili" => {
            let uid = cfg.param1.trim();
            if uid.is_empty() || !uid.bytes().all(|b| b.is_ascii_digit()) {
                return Err("请输入合法的纯数字 B 站 UID".into());
            }
            let url = format!("https://api.bilibili.com/x/relation/stat?vmid={uid}");
            let j: serde_json::Value = client.get(&url).send().await.map_err(|e| format!("B站请求失败: {e}"))?.json().await.map_err(|e| e.to_string())?;
            if j.get("code").and_then(|v| v.as_i64()) != Some(0) {
                return Err(format!("B站接口返回异常: {}", j.get("message").and_then(|v| v.as_str()).unwrap_or("err")));
            }
            let follower = j.pointer("/data/follower").and_then(|v| v.as_i64()).unwrap_or(0);
            let title = if cfg.title.trim().is_empty() { "B站粉丝".into() } else { cfg.title.trim().to_string() };
            Ok((title, fmt_compact_cn(follower), format!("UID {uid}"), "B站实时拉取成功".into()))
        }
        "github" => {
            let repo = cfg.param1.trim().trim_matches('/');
            if !repo.contains('/') {
                return Err("仓库格式需为 owner/repo".into());
            }
            let url = format!("https://api.github.com/repos/{repo}");
            let j: serde_json::Value = client.get(&url).send().await.map_err(|e| format!("GitHub请求失败: {e}"))?.json().await.map_err(|e| e.to_string())?;
            let stars = j.get("stargazers_count").and_then(|v| v.as_i64()).ok_or("未找到仓库或超出速率限制")?;
            let forks = j.get("forks_count").and_then(|v| v.as_i64()).unwrap_or(0);
            let title = if cfg.title.trim().is_empty() {
                repo.split('/').next_back().unwrap_or(repo).to_string()
            } else {
                cfg.title.trim().to_string()
            };
            Ok((title, format!("{stars} ★"), format!("Fork {forks}"), "GitHub 实时拉取成功".into()))
        }
        "json_url" => {
            let url = cfg.param1.trim();
            if !(url.starts_with("http://") || url.starts_with("https://")) {
                return Err("URL 必须以 http:// 或 https:// 开头".into());
            }
            let resp = client.get(url).send().await.map_err(|e| format!("抓取失败: {e}"))?;
            if let Some(cl) = resp.content_length() {
                if cl > 512 * 1024 {
                    return Err("响应体超出 512KB 安全上限".into());
                }
            }
            let raw = resp.bytes().await.map_err(|e| format!("读取响应失败: {e}"))?;
            if raw.len() > 512 * 1024 {
                return Err("响应体超出 512KB 安全上限".into());
            }
            let j: serde_json::Value = serde_json::from_slice(&raw).map_err(|e| format!("响应非合法 JSON: {e}"))?;
            let raw_val = if cfg.param2.trim().is_empty() {
                j.to_string()
            } else {
                let node = extract_json_path(&j, &cfg.param2).ok_or_else(|| format!("未找到 JSON 路径: {}", cfg.param2))?;
                match node {
                    serde_json::Value::String(s) => s.clone(),
                    other => other.to_string(),
                }
            };
            let title = if cfg.title.trim().is_empty() { "自定义数据".into() } else { cfg.title.trim().to_string() };
            let sub = if cfg.param3.trim().is_empty() { "JSON 自动同步".into() } else { cfg.param3.trim().to_string() };
            Ok((title, raw_val, sub, "JSON 抓取成功".into()))
        }
        other => Err(format!("未知模板类型: {other}")),
    }
}

#[tauri::command]
pub fn card_plugins_list(store: State<'_, Arc<CardPluginStore>>) -> Vec<CardTemplateConfig> {
    store.list()
}

#[tauri::command]
pub fn card_plugins_save(
    config: CardTemplateConfig,
    store: State<'_, Arc<CardPluginStore>>,
) -> Result<Vec<CardTemplateConfig>, String> {
    store.save_one(config)
}

#[tauri::command]
pub async fn card_plugins_run(
    config: CardTemplateConfig,
    store: State<'_, Arc<CardPluginStore>>,
) -> Result<CardRenderResult, String> {
    let ts = Local::now().format("%H:%M:%S").to_string();
    match evaluate_card_template(&config).await {
        Ok((title, value, sub, msg)) => {
            store.update_sync_status(config.slot, &title, &value, &sub, true, &msg, &ts);
            Ok(CardRenderResult {
                slot: config.slot,
                title,
                value,
                sub,
                ok: true,
                message: msg,
                synced_at: ts,
            })
        }
        Err(err) => {
            store.update_sync_status(config.slot, &config.title, &config.value, &config.sub, false, &err, &ts);
            Ok(CardRenderResult {
                slot: config.slot,
                title: config.title,
                value: config.value,
                sub: config.sub,
                ok: false,
                message: err,
                synced_at: ts,
            })
        }
    }
}

// ============================================================================
// #V12-A: Directory-based Local Card Plugins (plugins/cards/*.json)
//   - Supports declarative zero-code "http_json" (dot-path extract + {{var}} template)
//     and safe single-file "script" (node/python/py/powershell, no path traversal,
//     CREATE_NO_WINDOW + 8s timeout, parses last JSON line from stdout).
// ============================================================================

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
#[serde(rename_all = "camelCase")]
pub struct PluginTemplateFields {
    #[serde(default)]
    pub title: String,
    #[serde(default)]
    pub badge: String,
    #[serde(default)]
    pub value: String,
    #[serde(default)]
    pub sub: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LocalCardPluginManifest {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub description: String,
    #[serde(rename = "type")]
    pub plugin_type: String, // "http_json" | "script"
    #[serde(default)]
    pub enabled: bool,
    #[serde(default)]
    pub slot: u8, // 0..3 -> S1..S4
    #[serde(default = "default_interval_sec")]
    pub interval_sec: u64,
    // http_json fields
    #[serde(default)]
    pub url: String,
    #[serde(default)]
    pub headers: HashMap<String, String>,
    #[serde(default)]
    pub extract: HashMap<String, String>,
    #[serde(default)]
    pub template: PluginTemplateFields,
    // script fields
    #[serde(default)]
    pub command: String,
    #[serde(default)]
    pub script: String,
    #[serde(default)]
    pub args: Vec<String>,
}

fn default_interval_sec() -> u64 {
    300
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct LocalCardPluginView {
    pub manifest: LocalCardPluginManifest,
    pub file_name: String,
    pub last_run_at: String,
    pub last_ok: bool,
    pub last_msg: String,
    pub preview: Option<PluginTemplateFields>,
}

#[derive(Debug, Clone, Default)]
struct PluginRuntimeState {
    last_run_at: String,
    last_ok: bool,
    last_msg: String,
    preview: Option<PluginTemplateFields>,
}

pub struct LocalCardPluginManager {
    dir: PathBuf,
    states: Mutex<HashMap<String, PluginRuntimeState>>,
}

impl LocalCardPluginManager {
    pub fn resolve_dir() -> PathBuf {
        if let Ok(exe) = std::env::current_exe() {
            if let Some(parent) = exe.parent() {
                let p = parent.join("plugins").join("cards");
                if p.exists() {
                    return p;
                }
                // Create next to portable exe if running from portable folder
                if parent.join("resources").exists() {
                    let _ = fs::create_dir_all(&p);
                    return p;
                }
            }
        }
        let dev = PathBuf::from("plugins").join("cards");
        if dev.exists() {
            return dev;
        }
        let studio_dev = PathBuf::from("..").join("plugins").join("cards");
        if studio_dev.exists() {
            return studio_dev;
        }
        let _ = fs::create_dir_all(&dev);
        dev
    }

    pub fn new() -> Self {
        Self {
            dir: Self::resolve_dir(),
            states: Mutex::new(HashMap::new()),
        }
    }

    pub fn dir(&self) -> &Path {
        &self.dir
    }

    fn scan_files(&self) -> Vec<(PathBuf, String, LocalCardPluginManifest)> {
        let mut out = Vec::new();
        let Ok(rd) = fs::read_dir(&self.dir) else {
            return out;
        };
        for entry in rd.flatten() {
            let p = entry.path();
            if p.extension().and_then(|s| s.to_str()) != Some("json") {
                continue;
            }
            let Ok(text) = fs::read_to_string(&p) else {
                continue;
            };
            if let Ok(mut m) = serde_json::from_str::<LocalCardPluginManifest>(&text) {
                if m.slot > 3 {
                    m.slot = 0;
                }
                if m.interval_sec < 10 {
                    m.interval_sec = 10;
                }
                let fname = p
                    .file_name()
                    .and_then(|s| s.to_str())
                    .unwrap_or("")
                    .to_string();
                out.push((p, fname, m));
            }
        }
        out.sort_by(|a, b| a.2.slot.cmp(&b.2.slot).then_with(|| a.1.cmp(&b.1)));
        out
    }

    pub fn list(&self) -> Vec<LocalCardPluginView> {
        let files = self.scan_files();
        let st = self.states.lock().ok();
        files
            .into_iter()
            .map(|(_, file_name, manifest)| {
                let rs = st
                    .as_ref()
                    .and_then(|m| m.get(&manifest.id))
                    .cloned()
                    .unwrap_or_default();
                LocalCardPluginView {
                    manifest,
                    file_name,
                    last_run_at: rs.last_run_at,
                    last_ok: rs.last_ok,
                    last_msg: rs.last_msg,
                    preview: rs.preview,
                }
            })
            .collect()
    }

    fn update_manifest_file<F>(&self, id: &str, f: F) -> Result<Vec<LocalCardPluginView>, String>
    where
        F: FnOnce(&mut LocalCardPluginManifest),
    {
        for (path, _, mut m) in self.scan_files() {
            if m.id == id {
                f(&mut m);
                let json = serde_json::to_string_pretty(&m).map_err(|e| e.to_string())?;
                fs::write(&path, json).map_err(|e| e.to_string())?;
                return Ok(self.list());
            }
        }
        Err(format!("未找到插件: {id}"))
    }

    pub fn set_enabled(&self, id: &str, enabled: bool) -> Result<Vec<LocalCardPluginView>, String> {
        self.update_manifest_file(id, |m| m.enabled = enabled)
    }

    pub fn set_slot(&self, id: &str, slot: u8) -> Result<Vec<LocalCardPluginView>, String> {
        if slot > 3 {
            return Err("slot must be 0..3".to_string());
        }
        self.update_manifest_file(id, |m| m.slot = slot)
    }

    pub fn record_result(&self, id: &str, ok: bool, msg: String, preview: Option<PluginTemplateFields>) {
        if let Ok(mut g) = self.states.lock() {
            g.insert(
                id.to_string(),
                PluginRuntimeState {
                    last_run_at: Local::now().format("%H:%M:%S").to_string(),
                    last_ok: ok,
                    last_msg: msg,
                    preview,
                },
            );
        }
    }
}

pub fn render_plugin_template(tpl: &str, vars: &HashMap<String, String>) -> String {
    let mut out = tpl.to_string();
    for (k, v) in vars {
        out = out.replace(&format!("{{{{{k}}}}}"), v);
    }
    out
}

pub fn is_safe_plugin_script_name(script: &str) -> bool {
    let s = script.trim();
    if s.is_empty()
        || s == "."
        || s.contains('\0')
        || s.contains("..")
        || s.contains('/')
        || s.contains('\\')
        || s.contains(':')
    {
        return false;
    }
    true
}

pub fn is_allowed_script_cmd(cmd: &str) -> bool {
    matches!(cmd.trim().to_ascii_lowercase().as_str(), "node" | "python" | "py" | "powershell")
}

fn json_val_to_compact_string(v: Option<&serde_json::Value>) -> String {
    match v {
        Some(serde_json::Value::String(s)) => s.clone(),
        Some(serde_json::Value::Number(n)) => n.to_string(),
        Some(serde_json::Value::Bool(b)) => b.to_string(),
        _ => String::new(),
    }
}

pub fn parse_last_json_card(stdout: &str) -> Result<PluginTemplateFields, String> {
    let line = stdout
        .lines()
        .map(str::trim)
        .rev()
        .find(|l| l.starts_with('{') && l.ends_with('}'))
        .ok_or_else(|| "脚本输出末尾未找到合法 JSON 行".to_string())?;
    let v: serde_json::Value = serde_json::from_str(line).map_err(|e| format!("JSON 解析失败: {e}"))?;
    Ok(PluginTemplateFields {
        title: json_val_to_compact_string(v.get("title")),
        badge: json_val_to_compact_string(v.get("badge")),
        value: json_val_to_compact_string(v.get("value")),
        sub: json_val_to_compact_string(v.get("sub")),
    })
}

pub async fn run_local_plugin_manifest(
    m: &LocalCardPluginManifest,
    plugins_dir: &Path,
) -> Result<PluginTemplateFields, String> {
    match m.plugin_type.as_str() {
        "http_json" => {
            let url = m.url.trim();
            if !(url.starts_with("http://") || url.starts_with("https://")) {
                return Err("URL 必须以 http:// 或 https:// 开头".into());
            }
            let client = Client::builder()
                .timeout(Duration::from_secs(7))
                .user_agent("GP1247AI-Studio/1.2")
                .build()
                .map_err(|e| e.to_string())?;
            let mut req = client.get(url);
            for (k, v) in &m.headers {
                req = req.header(k.as_str(), v.as_str());
            }
            let resp = req.send().await.map_err(|e| format!("请求失败: {e}"))?;
            if let Some(cl) = resp.content_length() {
                if cl > 512 * 1024 {
                    return Err("响应体超出 512KB 安全上限".into());
                }
            }
            let raw = resp.bytes().await.map_err(|e| format!("读取响应失败: {e}"))?;
            if raw.len() > 512 * 1024 {
                return Err("响应体超出 512KB 安全上限".into());
            }
            let j: serde_json::Value = serde_json::from_slice(&raw).map_err(|e| format!("非合法 JSON 响应: {e}"))?;
            let mut vars = HashMap::new();
            for (var_name, path) in &m.extract {
                if let Some(node) = extract_json_path(&j, path) {
                    let s = match node {
                        serde_json::Value::String(s) => s.clone(),
                        other => other.to_string(),
                    };
                    vars.insert(var_name.clone(), s);
                }
            }
            Ok(PluginTemplateFields {
                title: render_plugin_template(&m.template.title, &vars),
                badge: render_plugin_template(&m.template.badge, &vars),
                value: render_plugin_template(&m.template.value, &vars),
                sub: render_plugin_template(&m.template.sub, &vars),
            })
        }
        "script" => {
            if !is_allowed_script_cmd(&m.command) {
                return Err(format!("命令不在白名单内: {}", m.command));
            }
            if !is_safe_plugin_script_name(&m.script) {
                return Err("脚本名非法（仅允许 plugins/cards/ 内单文件名，禁止路径穿越）".into());
            }
            let script_path = plugins_dir.join(m.script.trim());
            if !script_path.is_file() {
                return Err(format!("脚本不存在或非普通文件: {}", m.script));
            }
            let canon_dir = fs::canonicalize(plugins_dir)
                .map_err(|e| format!("无法解析插件目录路径: {e}"))?;
            let canon_script = fs::canonicalize(&script_path)
                .map_err(|e| format!("无法解析脚本路径: {e}"))?;
            if !canon_script.starts_with(&canon_dir) {
                return Err("检测到越界软链脚本，已拒绝执行".into());
            }
            let cmd_name = m.command.trim().to_string();
            let args = m.args.clone();
            let cwd = canon_dir;
            let script_abs = canon_script.to_string_lossy().to_string();
            let join = tokio::task::spawn_blocking(move || -> Result<String, String> {
                let mut cmd = std::process::Command::new(&cmd_name);
                if cmd_name.eq_ignore_ascii_case("powershell") {
                    cmd.args(["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", &script_abs]);
                } else {
                    cmd.arg(&script_abs);
                }
                for a in &args {
                    cmd.arg(a);
                }
                cmd.current_dir(&cwd)
                    .stdout(Stdio::piped())
                    .stderr(Stdio::piped());
                #[cfg(windows)]
                cmd.creation_flags(0x08000000); // CREATE_NO_WINDOW
                let mut child = cmd.spawn().map_err(|e| format!("启动脚本失败: {e}"))?;
                // Drain stdout/stderr concurrently with 64KB cap to prevent Windows 4KB pipe deadlocks
                let stdout_pipe = child.stdout.take();
                let stderr_pipe = child.stderr.take();
                let out_handle = std::thread::spawn(move || -> Vec<u8> {
                    let mut buf = Vec::new();
                    if let Some(p) = stdout_pipe {
                        let _ = p.take(64 * 1024).read_to_end(&mut buf);
                    }
                    buf
                });
                let err_handle = std::thread::spawn(move || -> Vec<u8> {
                    let mut buf = Vec::new();
                    if let Some(p) = stderr_pipe {
                        let _ = p.take(64 * 1024).read_to_end(&mut buf);
                    }
                    buf
                });
                let deadline = std::time::Instant::now() + Duration::from_secs(8);
                let status = loop {
                    match child.try_wait() {
                        Ok(Some(st)) => break st,
                        Ok(None) => {
                            if std::time::Instant::now() >= deadline {
                                let _ = child.kill();
                                let _ = child.wait();
                                let _ = out_handle.join();
                                let _ = err_handle.join();
                                return Err("脚本执行超时 (8s)".into());
                            }
                            std::thread::sleep(Duration::from_millis(40));
                        }
                        Err(e) => {
                            let _ = out_handle.join();
                            let _ = err_handle.join();
                            return Err(format!("脚本等待失败: {e}"));
                        }
                    }
                };
                let out_bytes = out_handle.join().unwrap_or_default();
                let err_bytes = err_handle.join().unwrap_or_default();
                if !status.success() {
                    let err_s = String::from_utf8_lossy(&err_bytes);
                    return Err(format!("脚本退出码异常: {}", err_s.trim()));
                }
                Ok(String::from_utf8_lossy(&out_bytes).to_string())
            });
            let stdout = join.await.map_err(|e| e.to_string())??;
            parse_last_json_card(&stdout)
        }
        other => Err(format!("不支持的插件类型: {other}")),
    }
}

#[tauri::command]
pub fn list_card_plugins(mgr: State<'_, Arc<LocalCardPluginManager>>) -> Vec<LocalCardPluginView> {
    mgr.list()
}

#[tauri::command]
pub fn set_card_plugin_enabled(
    id: String,
    enabled: bool,
    mgr: State<'_, Arc<LocalCardPluginManager>>,
) -> Result<Vec<LocalCardPluginView>, String> {
    mgr.set_enabled(&id, enabled)
}

#[tauri::command]
pub fn set_card_plugin_slot(
    id: String,
    slot: u8,
    mgr: State<'_, Arc<LocalCardPluginManager>>,
) -> Result<Vec<LocalCardPluginView>, String> {
    mgr.set_slot(&id, slot)
}

#[tauri::command]
pub async fn run_card_plugin_now(
    id: String,
    mgr: State<'_, Arc<LocalCardPluginManager>>,
) -> Result<LocalCardPluginView, String> {
    let manifest = mgr
        .scan_files()
        .into_iter()
        .find(|(_, _, m)| m.id == id)
        .map(|(_, _, m)| m)
        .ok_or_else(|| format!("未找到插件: {id}"))?;
    let dir = mgr.dir().to_path_buf();
    match run_local_plugin_manifest(&manifest, &dir).await {
        Ok(fields) => {
            mgr.record_result(&id, true, "执行成功".into(), Some(fields));
        }
        Err(err) => {
            mgr.record_result(&id, false, err, None);
        }
    }
    mgr.list()
        .into_iter()
        .find(|v| v.manifest.id == id)
        .ok_or_else(|| format!("插件状态读取失败: {id}"))
}

#[tauri::command]
pub fn open_card_plugins_dir(mgr: State<'_, Arc<LocalCardPluginManager>>) -> Result<String, String> {
    let dir = mgr.dir().to_path_buf();
    let _ = fs::create_dir_all(&dir);
    #[cfg(windows)]
    {
        let _ = std::process::Command::new("explorer")
            .arg(&dir)
            .spawn()
            .map_err(|e| e.to_string())?;
    }
    Ok(dir.to_string_lossy().to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn json_dot_path_extracts_nested_and_array() {
        let v: serde_json::Value = serde_json::from_str(r#"{"data":{"balance":12.8,"items":[{"name":"ok"}]}}"#).unwrap();
        assert_eq!(extract_json_path(&v, "data.balance").and_then(|x| x.as_f64()), Some(12.8));
        assert_eq!(extract_json_path(&v, "data.items.0.name").and_then(|x| x.as_str()), Some("ok"));
        assert!(extract_json_path(&v, "data.missing").is_none());
    }

    #[test]
    fn countdown_computes_future_today_and_past() {
        let today = NaiveDate::from_ymd_opt(2026, 12, 26).unwrap();
        let (t, v, s) = compute_countdown("新年", "2027-01-01", today).unwrap();
        assert_eq!(t, "新年");
        assert_eq!(v, "6 天");
        assert_eq!(s, "2027-01-01");
        let (_, v0, _) = compute_countdown("今天", "2026-12-26", today).unwrap();
        assert_eq!(v0, "就是今天");
        let (_, vp, _) = compute_countdown("过去", "2026-12-20", today).unwrap();
        assert_eq!(vp, "已过 6 天");
    }

    #[test]
    fn local_plugin_template_and_security_guards() {
        let mut vars = HashMap::new();
        vars.insert("stars".into(), "42".into());
        vars.insert("forks".into(), "7".into());
        assert_eq!(render_plugin_template("{{stars}} ★", &vars), "42 ★");
        assert_eq!(render_plugin_template("Fork {{forks}}", &vars), "Fork 7");

        assert!(is_safe_plugin_script_name("countdown_demo.mjs"));
        assert!(!is_safe_plugin_script_name("."));
        assert!(!is_safe_plugin_script_name("bad\0name.mjs"));
        assert!(!is_safe_plugin_script_name("../evil.mjs"));
        assert!(!is_safe_plugin_script_name("sub/script.py"));
        assert!(!is_safe_plugin_script_name("C:\\Windows\\system32\\cmd.exe"));
        assert!(is_allowed_script_cmd("node"));
        assert!(is_allowed_script_cmd("python"));
        assert!(!is_allowed_script_cmd("cmd"));

        let parsed = parse_last_json_card("debug line\n{\"title\":\"T\",\"badge\":12,\"value\":42,\"sub\":true}\n").unwrap();
        assert_eq!(parsed.title, "T");
        assert_eq!(parsed.badge, "12");
        assert_eq!(parsed.value, "42");
        assert_eq!(parsed.sub, "true");

        let obj_num_key: serde_json::Value = serde_json::from_str(r#"{"m":{"0":"zero"}}"#).unwrap();
        assert_eq!(extract_json_path(&obj_num_key, "m.0").and_then(|x| x.as_str()), Some("zero"));
    }
}
