use serde::{Deserialize, Serialize};
use std::fs;
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use tauri::{AppHandle, Manager, State};
use tauri_plugin_autostart::ManagerExt;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DesktopPrefs {
    pub minimize_to_tray: bool,
    pub autostart_enabled: bool,
    pub start_minimized: bool,
}

impl Default for DesktopPrefs {
    fn default() -> Self {
        Self {
            minimize_to_tray: true,
            autostart_enabled: false,
            start_minimized: true,
        }
    }
}

pub struct PrefsStore {
    path: PathBuf,
    prefs: Mutex<DesktopPrefs>,
}

impl PrefsStore {
    pub fn load(app: &AppHandle) -> Self {
        let dir = app
            .path()
            .app_config_dir()
            .unwrap_or_else(|_| std::env::temp_dir().join("gp1247ai-studio"));
        let _ = fs::create_dir_all(&dir);
        let path = dir.join("desktop_prefs.json");
        let mut prefs = fs::read_to_string(&path)
            .ok()
            .and_then(|s| serde_json::from_str::<DesktopPrefs>(&s).ok())
            .unwrap_or_default();
        if let Ok(en) = app.autolaunch().is_enabled() {
            prefs.autostart_enabled = en;
        }
        Self {
            path,
            prefs: Mutex::new(prefs),
        }
    }

    pub fn get(&self) -> DesktopPrefs {
        self.prefs.lock().map(|g| g.clone()).unwrap_or_default()
    }

    pub fn minimize_to_tray(&self) -> bool {
        self.prefs.lock().map(|g| g.minimize_to_tray).unwrap_or(true)
    }

    pub fn save(&self, prefs: &DesktopPrefs) {
        if let Ok(json) = serde_json::to_string_pretty(prefs) {
            let _ = fs::write(&self.path, json);
        }
    }

    pub fn set(&self, app: &AppHandle, next: DesktopPrefs) -> Result<DesktopPrefs, String> {
        let mut synced = next;
        if synced.autostart_enabled {
            app.autolaunch()
                .enable()
                .map_err(|e| format!("启用开机自启失败: {e}"))?;
        } else {
            let _ = app.autolaunch().disable();
        }
        if let Ok(en) = app.autolaunch().is_enabled() {
            synced.autostart_enabled = en;
        }
        self.save(&synced);
        if let Ok(mut g) = self.prefs.lock() {
            *g = synced.clone();
        }
        Ok(synced)
    }
}

#[tauri::command]
pub fn get_desktop_prefs(app: AppHandle, store: State<'_, Arc<PrefsStore>>) -> DesktopPrefs {
    let mut p = store.get();
    if let Ok(en) = app.autolaunch().is_enabled() {
        p.autostart_enabled = en;
    }
    p
}

#[tauri::command]
pub fn set_desktop_prefs(
    prefs: DesktopPrefs,
    app: AppHandle,
    store: State<'_, Arc<PrefsStore>>,
) -> Result<DesktopPrefs, String> {
    store.set(&app, prefs)
}
