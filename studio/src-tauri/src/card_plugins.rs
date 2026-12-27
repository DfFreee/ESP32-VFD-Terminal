use chrono::{Local, NaiveDate};
use reqwest::Client;
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tauri::{AppHandle, Manager, State};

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

/// Resolves a dot-path like `data.balance` or `items.0.price` inside a serde_json::Value.
pub fn extract_json_path<'a>(root: &'a serde_json::Value, dot_path: &str) -> Option<&'a serde_json::Value> {
    let mut cur = root;
    for seg in dot_path.trim().split('.').filter(|s| !s.is_empty()) {
        if let Ok(idx) = seg.parse::<usize>() {
            cur = cur.get(idx)?;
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
            let (t, v, s) = read_pc_metric(&cfg.param1);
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
            let j: serde_json::Value = client.get(url).send().await.map_err(|e| format!("抓取失败: {e}"))?.json().await.map_err(|e| format!("响应非合法 JSON: {e}"))?;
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
}
