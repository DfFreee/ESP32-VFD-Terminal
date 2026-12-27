use chrono::Local;
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, VecDeque};
use std::fs;
use std::io::{BufRead, BufReader};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Instant;
use tauri::{AppHandle, Manager, State};

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

const SERVICE_KEYS: [&str; 4] = ["pcmon", "audio", "lyrics", "notify"];
const MAX_LOGS: usize = 60;

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CompanionDirInfo {
    pub dir: PathBuf,
    pub bundled: bool,
    pub missing: bool,
}

pub fn resolve_companion_dir_from(candidates: &[PathBuf]) -> CompanionDirInfo {
    for dir in candidates {
        if dir.join("services").is_dir() {
            let s = dir.to_string_lossy().to_lowercase();
            let bundled = s.contains("resources\\companion") || s.contains("resources/companion");
            return CompanionDirInfo {
                dir: dir.clone(),
                bundled,
                missing: false,
            };
        }
    }
    let fallback = candidates
        .last()
        .cloned()
        .unwrap_or_else(|| PathBuf::from("companion"));
    CompanionDirInfo {
        dir: fallback,
        bundled: false,
        missing: true,
    }
}

pub fn resolve_companion_dir() -> CompanionDirInfo {
    let mut cands: Vec<PathBuf> = Vec::new();
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            cands.push(dir.join("resources").join("companion"));
            cands.push(dir.join("companion"));
            let mut cur = Some(dir);
            for _ in 0..4 {
                if let Some(p) = cur {
                    cands.push(p.join("companion"));
                    cur = p.parent();
                } else {
                    break;
                }
            }
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        cands.push(cwd.join("resources").join("companion"));
        cands.push(cwd.join("companion"));
        if let Some(parent) = cwd.parent() {
            cands.push(parent.join("companion"));
        }
    }
    resolve_companion_dir_from(&cands)
}

pub fn find_python_bin() -> String {
    if let Ok(env_py) = std::env::var("VFD_PYTHON") {
        if !env_py.trim().is_empty() && Path::new(env_py.trim()).is_file() {
            return env_py.trim().to_string();
        }
    }
    let user = std::env::var("USERPROFILE").unwrap_or_default();
    let local = std::env::var("LOCALAPPDATA").unwrap_or_default();
    let mut cands: Vec<PathBuf> = Vec::new();
    if !user.is_empty() {
        cands.push(
            PathBuf::from(&user)
                .join(".dsh")
                .join("dsh-runtimes")
                .join("dsh-primary-runtime")
                .join("dependencies")
                .join("python")
                .join("python.exe"),
        );
    }
    if !local.is_empty() {
        cands.push(
            PathBuf::from(&local)
                .join("Programs")
                .join("Python")
                .join("Python312")
                .join("python.exe"),
        );
        cands.push(
            PathBuf::from(&local)
                .join("Programs")
                .join("Python")
                .join("Python311")
                .join("python.exe"),
        );
    }
    for c in cands {
        if c.is_file() {
            return c.to_string_lossy().to_string();
        }
    }
    "python".to_string()
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SensorsStatus {
    pub fresh: bool,
    pub lhm_real: bool,
    pub source: String,
    pub age_sec: Option<u64>,
    pub cpu_temp: Option<f64>,
    pub fan_rpm: Option<f64>,
    pub path: String,
}

/// #EXE-03 [修-11]: Strict LHM real-value check!
/// Non-admin `vfd_sensors.exe` writes `cpu_temp: 0.00, fan_rpm: null` every second —
/// previously file age <= 10s caused a false-positive "LibreHardwareMonitor 真值"!
pub fn classify_sensors_snapshot(age_sec: u64, cpu_temp: Option<f64>, fan_rpm: Option<f64>) -> (bool, bool, String) {
    let fresh = age_sec <= 10;
    let has_cpu = cpu_temp.map(|t| t > 1.0 && t.is_finite()).unwrap_or(false);
    let has_fan = fan_rpm.map(|f| f > 0.0 && f.is_finite()).unwrap_or(false);
    let lhm_real = fresh && (has_cpu || has_fan);
    let label = if lhm_real {
        "LibreHardwareMonitor 真值".to_string()
    } else if fresh {
        "仅 GPU 真值（CPU 温度未提权）".to_string()
    } else {
        "NVIDIA GPU / WMI（LHM 待提权）".to_string()
    };
    (fresh, lhm_real, label)
}

pub fn read_sensors_status() -> SensorsStatus {
    let local = std::env::var("LOCALAPPDATA").unwrap_or_default();
    let json_path = PathBuf::from(&local).join("VFD_Terminal").join("sensors.json");
    let path_str = json_path.to_string_lossy().to_string();
    let Ok(meta) = fs::metadata(&json_path) else {
        return SensorsStatus {
            fresh: false,
            lhm_real: false,
            source: "NVIDIA GPU / WMI（LHM 待提权）".to_string(),
            age_sec: None,
            cpu_temp: None,
            fan_rpm: None,
            path: path_str,
        };
    };
    let age_sec = meta
        .modified()
        .ok()
        .and_then(|m| m.elapsed().ok())
        .map(|d| d.as_secs())
        .unwrap_or(999);
    let mut cpu_temp = None;
    let mut fan_rpm = None;
    if let Ok(txt) = fs::read_to_string(&json_path) {
        if let Ok(val) = serde_json::from_str::<serde_json::Value>(&txt) {
            cpu_temp = val.get("cpu_temp").and_then(|v| v.as_f64());
            fan_rpm = val.get("fan_rpm").and_then(|v| v.as_f64());
        }
    }
    let (fresh, lhm_real, source) = classify_sensors_snapshot(age_sec, cpu_temp, fan_rpm);
    SensorsStatus {
        fresh,
        lhm_real,
        source,
        age_sec: Some(age_sec),
        cpu_temp,
        fan_rpm,
        path: path_str,
    }
}

pub fn detect_legacy_tray() -> bool {
    #[cfg(windows)]
    {
        let mut cmd = Command::new("tasklist");
        cmd.args(["/FI", "IMAGENAME eq VFD_Companion_Tray.exe", "/NH"])
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .creation_flags(CREATE_NO_WINDOW);
        if let Ok(out) = cmd.output() {
            let txt = String::from_utf8_lossy(&out.stdout).to_lowercase();
            return txt.contains("vfd_companion_tray.exe");
        }
    }
    false
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct PersistedState {
    host: String,
}

struct ServiceSlot {
    child: Option<Child>,
    pid: Option<u32>,
    started_at: Option<Instant>,
    last_line: String,
    logs: VecDeque<String>,
    exit_code: Option<i32>,
}

impl Default for ServiceSlot {
    fn default() -> Self {
        Self {
            child: None,
            pid: None,
            started_at: None,
            last_line: String::new(),
            logs: VecDeque::with_capacity(MAX_LOGS),
            exit_code: None,
        }
    }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ServiceStatusView {
    pub running: bool,
    pub pid: Option<u32>,
    pub uptime_sec: u64,
    pub last_line: String,
    pub exit_code: Option<i32>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CompanionStatusView {
    pub engine: String,
    pub companion_dir: String,
    pub bundled: bool,
    pub missing: bool,
    pub host: String,
    pub legacy_tray_running: bool,
    pub sensors: SensorsStatus,
    pub services: HashMap<String, ServiceStatusView>,
}

struct InnerState {
    target_host: String,
    services: HashMap<String, ServiceSlot>,
}

pub struct CompanionManager {
    dir_info: CompanionDirInfo,
    state_path: PathBuf,
    inner: Arc<Mutex<InnerState>>,
}

impl CompanionManager {
    pub fn load(app: &AppHandle) -> Self {
        let dir_info = resolve_companion_dir();
        let cfg_dir = app
            .path()
            .app_config_dir()
            .unwrap_or_else(|_| std::env::temp_dir().join("gp1247ai-studio"));
        let _ = fs::create_dir_all(&cfg_dir);
        let state_path = cfg_dir.join("companion_state.json");
        let saved_host = fs::read_to_string(&state_path)
            .ok()
            .and_then(|s| serde_json::from_str::<PersistedState>(&s).ok())
            .map(|p| p.host)
            .filter(|h| !h.trim().is_empty())
            .unwrap_or_else(|| "192.168.137.63".to_string());

        let mut services = HashMap::new();
        for k in SERVICE_KEYS {
            services.insert(k.to_string(), ServiceSlot::default());
        }
        Self {
            dir_info,
            state_path,
            inner: Arc::new(Mutex::new(InnerState {
                target_host: saved_host,
                services,
            })),
        }
    }

    fn push_log(inner: &Arc<Mutex<InnerState>>, key: &str, line: &str) {
        let trimmed = line.trim_end();
        if trimmed.is_empty() {
            return;
        }
        let ts = Local::now().format("%H:%M:%S");
        let entry = format!("[{ts}] {trimmed}");
        if let Ok(mut g) = inner.lock() {
            if let Some(slot) = g.services.get_mut(key) {
                slot.last_line = trimmed.chars().take(140).collect();
                slot.logs.push_back(entry);
                while slot.logs.len() > MAX_LOGS {
                    slot.logs.pop_front();
                }
            }
        }
    }

    fn persist_host(&self, host: &str) {
        let payload = PersistedState {
            host: host.to_string(),
        };
        if let Ok(s) = serde_json::to_string_pretty(&payload) {
            let _ = fs::write(&self.state_path, s);
        }
    }

    fn build_spec(&self, key: &str, host: &str) -> Option<(String, Vec<String>, PathBuf, PathBuf)> {
        let py = find_python_bin();
        let svc_dir = self.dir_info.dir.join("services");
        match key {
            "pcmon" => {
                let script = svc_dir.join("pc_monitor_sender.py");
                Some((
                    py,
                    vec![
                        "-u".into(),
                        script.to_string_lossy().to_string(),
                        "--host".into(),
                        host.into(),
                        "--fps".into(),
                        "20".into(),
                    ],
                    svc_dir,
                    script,
                ))
            }
            "audio" => {
                let exe = svc_dir.join("vfd_audio_sender.exe");
                Some((
                    exe.to_string_lossy().to_string(),
                    vec![
                        "--host".into(),
                        host.into(),
                        "--fps".into(),
                        "30".into(),
                        "--no-lyrics".into(),
                    ],
                    svc_dir,
                    exe,
                ))
            }
            "lyrics" => {
                let script = svc_dir.join("smtc_lyrics.py");
                Some((
                    py,
                    vec![
                        "-u".into(),
                        script.to_string_lossy().to_string(),
                        "--host".into(),
                        host.into(),
                    ],
                    svc_dir,
                    script,
                ))
            }
            "notify" => {
                let script = self.dir_info.dir.join("vfd_companion.py");
                let cfg = self.dir_info.dir.join("config.json");
                let mut args = vec!["-u".into(), script.to_string_lossy().to_string()];
                if cfg.is_file() {
                    args.push("--config".into());
                    args.push(cfg.to_string_lossy().to_string());
                }
                Some((py, args, self.dir_info.dir.clone(), script))
            }
            _ => None,
        }
    }

    fn try_opportunistic_sensors(&self) {
        if read_sensors_status().fresh {
            return;
        }
        let exe = self.dir_info.dir.join("services").join("vfd_sensors.exe");
        if !exe.is_file() {
            return;
        }
        let mut cmd = Command::new(&exe);
        if let Some(wd) = exe.parent() {
            cmd.current_dir(wd);
        }
        cmd.stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null());
        #[cfg(windows)]
        cmd.creation_flags(CREATE_NO_WINDOW);
        let _ = cmd.spawn();
        Self::push_log(
            &self.inner,
            "pcmon",
            "已尝试后台静默拉起 vfd_sensors.exe（无管理员权限时自动回退 NVIDIA 真值）",
        );
    }

    fn refresh_exited_locked(slot: &mut ServiceSlot) -> bool {
        if let Some(ref mut ch) = slot.child {
            match ch.try_wait() {
                Ok(Some(status)) => {
                    slot.exit_code = status.code();
                    slot.child = None;
                    slot.pid = None;
                    slot.started_at = None;
                    return false;
                }
                Ok(None) => return true,
                Err(_) => {
                    slot.child = None;
                    slot.pid = None;
                    slot.started_at = None;
                    return false;
                }
            }
        }
        false
    }

    pub fn start_one(&self, key: &str, host: &str) -> Result<Option<u32>, String> {
        {
            let mut g = self.inner.lock().map_err(|_| "伴侣状态锁异常".to_string())?;
            let slot = g
                .services
                .get_mut(key)
                .ok_or_else(|| format!("unknown_service:{key}"))?;
            if Self::refresh_exited_locked(slot) {
                return Ok(slot.pid);
            }
        }

        let Some((file, args, cwd, check_file)) = self.build_spec(key, host) else {
            return Err(format!("unknown_service:{key}"));
        };
        if !check_file.is_file() {
            let msg = format!("缺少服务文件: {}", check_file.display());
            Self::push_log(&self.inner, key, &msg);
            return Err(msg);
        }
        if key == "pcmon" {
            self.try_opportunistic_sensors();
        }

        let mut cmd = Command::new(&file);
        cmd.args(&args)
            .current_dir(&cwd)
            .env("PYTHONIOENCODING", "utf-8")
            .env("PYTHONUTF8", "1")
            .stdin(Stdio::null())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped());
        #[cfg(windows)]
        cmd.creation_flags(CREATE_NO_WINDOW);

        let mut child = cmd.spawn().map_err(|e| {
            let msg = format!("启动失败: {e}");
            Self::push_log(&self.inner, key, &msg);
            msg
        })?;
        let pid = child.id();

        if let Some(stdout) = child.stdout.take() {
            let inner = self.inner.clone();
            let k = key.to_string();
            thread::spawn(move || {
                let reader = BufReader::new(stdout);
                for line in reader.lines().map_while(Result::ok) {
                    Self::push_log(&inner, &k, &line);
                }
            });
        }
        if let Some(stderr) = child.stderr.take() {
            let inner = self.inner.clone();
            let k = key.to_string();
            thread::spawn(move || {
                let reader = BufReader::new(stderr);
                for line in reader.lines().map_while(Result::ok) {
                    Self::push_log(&inner, &k, &line);
                }
            });
        }

        {
            let mut g = self.inner.lock().map_err(|_| "伴侣状态锁异常".to_string())?;
            if let Some(slot) = g.services.get_mut(key) {
                slot.child = Some(child);
                slot.pid = Some(pid);
                slot.started_at = Some(Instant::now());
                slot.exit_code = None;
            }
        }
        Self::push_log(&self.inner, key, &format!("已启动 PID={pid} -> {host}"));
        Ok(Some(pid))
    }

    pub fn stop_one(&self, key: &str) {
        let (child_opt, pid_opt) = {
            let Ok(mut g) = self.inner.lock() else {
                return;
            };
            let Some(slot) = g.services.get_mut(key) else {
                return;
            };
            let ch = slot.child.take();
            let p = slot.pid.take();
            slot.started_at = None;
            (ch, p)
        };
        if let Some(pid) = pid_opt {
            #[cfg(windows)]
            {
                let mut tk = Command::new("taskkill");
                tk.args(["/PID", &pid.to_string(), "/T", "/F"])
                    .stdout(Stdio::null())
                    .stderr(Stdio::null())
                    .creation_flags(CREATE_NO_WINDOW);
                let _ = tk.status();
            }
            Self::push_log(&self.inner, key, &format!("已停止 PID={pid}"));
        }
        if let Some(mut ch) = child_opt {
            let _ = ch.kill();
            let _ = ch.wait();
        }
    }

    pub fn start(&self, service: &str, host: Option<&str>) -> serde_json::Value {
        let clean_host = {
            let mut g = self.inner.lock().unwrap();
            if let Some(h) = host {
                let c = h.trim().split(':').next().unwrap_or("").trim();
                if !c.is_empty() {
                    g.target_host = c.to_string();
                }
            }
            g.target_host.clone()
        };
        self.persist_host(&clean_host);

        let mut results = serde_json::Map::new();
        let targets: Vec<&str> = if service == "all" {
            SERVICE_KEYS.to_vec()
        } else {
            vec![service]
        };
        for k in targets {
            match self.start_one(k, &clean_host) {
                Ok(pid) => {
                    results.insert(
                        k.to_string(),
                        serde_json::json!({ "ok": true, "pid": pid }),
                    );
                }
                Err(e) => {
                    results.insert(
                        k.to_string(),
                        serde_json::json!({ "ok": false, "error": e }),
                    );
                }
            }
        }
        serde_json::json!({ "ok": true, "host": clean_host, "results": results })
    }

    pub fn stop(&self, service: &str) -> serde_json::Value {
        let targets: Vec<&str> = if service == "all" {
            SERVICE_KEYS.to_vec()
        } else {
            vec![service]
        };
        for k in targets {
            self.stop_one(k);
        }
        serde_json::json!({ "ok": true })
    }

    pub fn stop_all(&self) {
        for k in SERVICE_KEYS {
            self.stop_one(k);
        }
    }

    pub fn elevate_sensors(&self) -> Result<(), String> {
        let exe = self.dir_info.dir.join("services").join("vfd_sensors.exe");
        if !exe.is_file() {
            return Err("missing_vfd_sensors_exe".to_string());
        }
        #[cfg(windows)]
        {
            use std::ffi::OsStr;
            use std::os::windows::ffi::OsStrExt;
            use windows_sys::Win32::UI::Shell::ShellExecuteW;
            use windows_sys::Win32::UI::WindowsAndMessaging::SW_HIDE;

            // #EXE-03 [修-11]: Kill stale non-admin vfd_sensors.exe first to stop dual-process clobbering!
            let mut tk = Command::new("taskkill");
            tk.args(["/F", "/IM", "vfd_sensors.exe"])
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .creation_flags(CREATE_NO_WINDOW);
            let _ = tk.status();
            thread::sleep(std::time::Duration::from_millis(200));

            let verb: Vec<u16> = OsStr::new("runas").encode_wide().chain(Some(0)).collect();
            let file: Vec<u16> = exe.as_os_str().encode_wide().chain(Some(0)).collect();
            let dir: Vec<u16> = exe
                .parent()
                .map(|p| p.as_os_str().encode_wide().chain(Some(0)).collect())
                .unwrap_or_else(|| vec![0]);

            let ret = unsafe {
                ShellExecuteW(
                    std::ptr::null_mut(),
                    verb.as_ptr(),
                    file.as_ptr(),
                    std::ptr::null(),
                    dir.as_ptr(),
                    SW_HIDE,
                )
            };
            if (ret as isize) <= 32 {
                return Err(format!("UAC 提权请求被取消或失败 (code={})", ret as isize));
            }
            Self::push_log(
                &self.inner,
                "pcmon",
                "已先终止旧非管理员进程，并通过 UAC 提权启动 vfd_sensors.exe（解锁真实 CPU 温度与风扇）",
            );
            Ok(())
        }
        #[cfg(not(windows))]
        {
            Err("windows_only".to_string())
        }
    }

    /// Registers a one-time scheduled task so vfd_sensors.exe starts elevated on every logon without UAC prompts.
    pub fn register_sensors_task(&self) -> Result<(), String> {
        let exe = self.dir_info.dir.join("services").join("vfd_sensors.exe");
        if !exe.is_file() {
            return Err("missing_vfd_sensors_exe".to_string());
        }
        #[cfg(windows)]
        {
            use std::ffi::OsStr;
            use std::os::windows::ffi::OsStrExt;
            use windows_sys::Win32::UI::Shell::ShellExecuteW;
            use windows_sys::Win32::UI::WindowsAndMessaging::SW_HIDE;

            let tr = format!("\"{}\"", exe.to_string_lossy());
            let args = format!(
                "/Create /TN \"GP1247AI_VFD_Sensors\" /SC ONLOGON /RL HIGHEST /F /TR {tr}"
            );
            let verb: Vec<u16> = OsStr::new("runas").encode_wide().chain(Some(0)).collect();
            let file: Vec<u16> = OsStr::new("schtasks.exe").encode_wide().chain(Some(0)).collect();
            let params: Vec<u16> = OsStr::new(&args).encode_wide().chain(Some(0)).collect();

            let ret = unsafe {
                ShellExecuteW(
                    std::ptr::null_mut(),
                    verb.as_ptr(),
                    file.as_ptr(),
                    params.as_ptr(),
                    std::ptr::null(),
                    SW_HIDE,
                )
            };
            if (ret as isize) <= 32 {
                return Err(format!("注册开机任务被取消或失败 (code={})", ret as isize));
            }
            Self::push_log(
                &self.inner,
                "pcmon",
                "已请求注册开机免 UAC 传感器任务 GP1247AI_VFD_Sensors（确认一次后重启永免弹窗）",
            );
            Ok(())
        }
        #[cfg(not(windows))]
        {
            Err("windows_only".to_string())
        }
    }

    pub fn status(&self) -> CompanionStatusView {
        let legacy_tray_running = detect_legacy_tray();
        let mut svc_out = HashMap::new();
        let host = {
            let mut g = self.inner.lock().unwrap();
            for k in SERVICE_KEYS {
                if let Some(slot) = g.services.get_mut(k) {
                    let running = Self::refresh_exited_locked(slot);
                    let uptime_sec = if running {
                        slot.started_at.map(|t| t.elapsed().as_secs()).unwrap_or(0)
                    } else {
                        0
                    };
                    svc_out.insert(
                        k.to_string(),
                        ServiceStatusView {
                            running,
                            pid: if running { slot.pid } else { None },
                            uptime_sec,
                            last_line: slot.last_line.clone(),
                            exit_code: slot.exit_code,
                        },
                    );
                }
            }
            g.target_host.clone()
        };
        CompanionStatusView {
            engine: "integrated-native".to_string(),
            companion_dir: self.dir_info.dir.to_string_lossy().to_string(),
            bundled: self.dir_info.bundled,
            missing: self.dir_info.missing,
            host,
            legacy_tray_running,
            sensors: read_sensors_status(),
            services: svc_out,
        }
    }

    pub fn logs(&self, service: Option<&str>) -> Vec<String> {
        let Ok(g) = self.inner.lock() else {
            return vec![];
        };
        if let Some(k) = service {
            if let Some(slot) = g.services.get(k) {
                return slot.logs.iter().cloned().collect();
            }
        }
        vec![]
    }
}

#[tauri::command]
pub fn companion_status(mgr: State<'_, Arc<CompanionManager>>) -> CompanionStatusView {
    mgr.status()
}

#[tauri::command]
pub fn companion_start(
    service: Option<String>,
    host: Option<String>,
    mgr: State<'_, Arc<CompanionManager>>,
) -> serde_json::Value {
    mgr.start(service.as_deref().unwrap_or("all"), host.as_deref())
}

#[tauri::command]
pub fn companion_stop(
    service: Option<String>,
    mgr: State<'_, Arc<CompanionManager>>,
) -> serde_json::Value {
    mgr.stop(service.as_deref().unwrap_or("all"))
}

#[tauri::command]
pub fn companion_logs(
    service: String,
    mgr: State<'_, Arc<CompanionManager>>,
) -> Vec<String> {
    mgr.logs(Some(&service))
}

#[tauri::command]
pub fn companion_elevate_sensors(mgr: State<'_, Arc<CompanionManager>>) -> Result<(), String> {
    mgr.elevate_sensors()
}

#[tauri::command]
pub fn companion_register_sensors_task(mgr: State<'_, Arc<CompanionManager>>) -> Result<(), String> {
    mgr.register_sensors_task()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sensors_lhm_real_rejects_zero_cpu_temp_fake_positive() {
        // Fresh file written by non-admin process with cpu_temp=0.0, fan_rpm=null -> MUST NOT claim LHM real!
        let (fresh, lhm_real, lbl) = classify_sensors_snapshot(1, Some(0.0), None);
        assert!(fresh);
        assert!(!lhm_real);
        assert!(lbl.contains("未提权"));

        let (fresh2, lhm_real2, lbl2) = classify_sensors_snapshot(2, Some(52.5), None);
        assert!(fresh2);
        assert!(lhm_real2);
        assert!(lbl2.contains("真值"));

        let (fresh3, lhm_real3, _) = classify_sensors_snapshot(30, Some(52.5), Some(1200.0));
        assert!(!fresh3);
        assert!(!lhm_real3);
    }

    #[test]
    fn resolve_companion_dir_picks_first_existing_services_folder() {
        let tmp = std::env::temp_dir().join("gp1247ai_comp_resolve_test");
        let bundled = tmp.join("resources").join("companion");
        let _ = fs::remove_dir_all(&tmp);
        fs::create_dir_all(bundled.join("services")).unwrap();
        let res = resolve_companion_dir_from(&[bundled.clone(), tmp.join("fallback")]);
        assert!(!res.missing);
        assert!(res.bundled);
        assert_eq!(res.dir, bundled);
        let _ = fs::remove_dir_all(&tmp);
    }
}
