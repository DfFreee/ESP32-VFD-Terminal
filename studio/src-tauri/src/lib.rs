pub mod app_prefs;
pub mod card_plugins;
pub mod city_search;
pub mod companion_mgr;
pub mod device_discovery;
pub mod earth_clouds;
pub mod flash_native;
pub mod open_api;
pub mod usb_native;
pub mod wifi_proxy;

use app_prefs::{get_desktop_prefs, set_desktop_prefs, PrefsStore};
use card_plugins::{
    card_plugins_list, card_plugins_run, card_plugins_save, list_card_plugins,
    open_card_plugins_dir, run_card_plugin_now, set_card_plugin_enabled, set_card_plugin_slot,
    CardPluginStore, LocalCardPluginManager,
};
use city_search::city_search;
use device_discovery::discover_vfd_devices;
use earth_clouds::{earth_clouds_status, earth_clouds_sync, CloudSyncState};
use flash_native::{
    flash_inspect_bin, flash_inspect_bytes, flash_list_bundled, flash_start_usb,
    flash_start_usb_bytes, plugin_flash_ota1_usb, plugin_list_local_bins, plugin_recover_boot_app0,
};
use open_api::{open_api_configure, open_api_set_transport, open_api_status, OpenApiServer};
use companion_mgr::{
    companion_elevate_sensors, companion_logs, companion_register_sensors_task, companion_start,
    companion_status, companion_stop, CompanionManager,
};
use std::sync::Arc;
use tauri::menu::{CheckMenuItem, Menu, MenuItem, PredefinedMenuItem};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Manager, WindowEvent};
use tauri_plugin_autostart::{MacosLauncher, ManagerExt};
use usb_native::{
    usb_connect, usb_disconnect, usb_get_status, usb_list_ports, usb_send_cmd, usb_set_kv,
    usb_set_mirror, usb_write_raw, UsbManager,
};
use wifi_proxy::{vfd_http_request, vfd_http_screen, vfd_upload_file, wifi_ota_upload_bundled, wifi_ota_upload_bytes};

fn show_main_window(app: &AppHandle) {
    if let Some(win) = app.get_webview_window("main") {
        let _ = win.show();
        let _ = win.unminimize();
        let _ = win.set_focus();
    }
}

fn clean_shutdown(app: &AppHandle) {
    if let Some(api) = app.try_state::<Arc<OpenApiServer>>() {
        api.stop();
    }
    if let Some(usb) = app.try_state::<Arc<UsbManager>>() {
        usb.disconnect();
    }
    if let Some(comp) = app.try_state::<Arc<CompanionManager>>() {
        comp.stop_all();
    }
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let start_minimized = std::env::args().any(|a| a == "--minimized");

    tauri::Builder::default()
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| {
            show_main_window(app);
        }))
        .plugin(tauri_plugin_autostart::init(
            MacosLauncher::LaunchAgent,
            Some(vec!["--minimized"]),
        ))
        .setup(move |app| {
            let handle = app.handle().clone();

            let usb_mgr = Arc::new(UsbManager::new());
            let comp_mgr = Arc::new(CompanionManager::load(&handle));
            let prefs_store = Arc::new(PrefsStore::load(&handle));
            let card_store = Arc::new(CardPluginStore::load(&handle));
            let local_plugins = Arc::new(LocalCardPluginManager::new());
            let cloud_state = Arc::new(CloudSyncState::new());
            let open_api_srv = Arc::new(OpenApiServer::new(usb_mgr.clone()));
            let _ = open_api_srv.start_with_runtime(41740);

            app.manage(usb_mgr);
            app.manage(comp_mgr.clone());
            app.manage(prefs_store.clone());
            app.manage(card_store);
            app.manage(local_plugins);
            app.manage(cloud_state);
            app.manage(open_api_srv);

            // Build native Windows system tray menu
            let open_item = MenuItem::with_id(&handle, "open", "打开 GP1247AI Studio", true, None::<&str>)?;
            let sep1 = PredefinedMenuItem::separator(&handle)?;
            let start_all_item = MenuItem::with_id(&handle, "start_all", "一键启动全部伴侣", true, None::<&str>)?;
            let stop_all_item = MenuItem::with_id(&handle, "stop_all", "停止全部伴侣", true, None::<&str>)?;
            let autostart_checked = handle.autolaunch().is_enabled().unwrap_or(false);
            let autostart_item = CheckMenuItem::with_id(
                &handle,
                "autostart",
                "开机自启动",
                true,
                autostart_checked,
                None::<&str>,
            )?;
            let sep2 = PredefinedMenuItem::separator(&handle)?;
            let quit_item = MenuItem::with_id(&handle, "quit", "彻底退出", true, None::<&str>)?;

            let menu = Menu::with_items(
                &handle,
                &[
                    &open_item,
                    &sep1,
                    &start_all_item,
                    &stop_all_item,
                    &autostart_item,
                    &sep2,
                    &quit_item,
                ],
            )?;

            let autostart_clone = autostart_item.clone();
            let comp_clone = comp_mgr.clone();
            let prefs_clone = prefs_store.clone();

            let mut tray_builder = TrayIconBuilder::with_id("main-tray")
                .menu(&menu)
                .tooltip("GP1247AI Studio · VFD 统一控制中心")
                .on_menu_event(move |app, event| match event.id().as_ref() {
                    "open" => show_main_window(app),
                    "start_all" => {
                        let _ = comp_clone.start("all", None);
                    }
                    "stop_all" => {
                        let _ = comp_clone.stop("all");
                    }
                    "autostart" => {
                        let currently = app.autolaunch().is_enabled().unwrap_or(false);
                        let mut p = prefs_clone.get();
                        p.autostart_enabled = !currently;
                        if let Ok(updated) = prefs_clone.set(app, p) {
                            let _ = autostart_clone.set_checked(updated.autostart_enabled);
                        }
                    }
                    "quit" => {
                        clean_shutdown(app);
                        app.exit(0);
                    }
                    _ => {}
                })
                .on_tray_icon_event(|tray, event| {
                    if let TrayIconEvent::Click {
                        button: MouseButton::Left,
                        button_state: MouseButtonState::Up,
                        ..
                    } = event
                    {
                        show_main_window(tray.app_handle());
                    }
                });

            if let Some(icon) = app.default_window_icon() {
                tray_builder = tray_builder.icon(icon.clone());
            }
            let _ = tray_builder.build(app)?;

            // Hide window on silent autostart launch
            if start_minimized {
                if let Some(win) = app.get_webview_window("main") {
                    let _ = win.hide();
                }
            }

            Ok(())
        })
        .on_window_event(|window, event| {
            if let WindowEvent::CloseRequested { api, .. } = event {
                let app = window.app_handle();
                let hide_to_tray = app
                    .try_state::<Arc<PrefsStore>>()
                    .map(|p| p.minimize_to_tray())
                    .unwrap_or(true);
                if hide_to_tray {
                    api.prevent_close();
                    let _ = window.hide();
                } else {
                    clean_shutdown(app);
                }
            }
        })
        .invoke_handler(tauri::generate_handler![
            usb_list_ports,
            usb_connect,
            usb_disconnect,
            usb_send_cmd,
            usb_write_raw,
            usb_set_mirror,
            usb_get_status,
            usb_set_kv,
            vfd_http_request,
            vfd_http_screen,
            vfd_upload_file,
            wifi_ota_upload_bundled,
            wifi_ota_upload_bytes,
            city_search,
            discover_vfd_devices,
            earth_clouds_sync,
            earth_clouds_status,
            flash_list_bundled,
            flash_inspect_bin,
            flash_inspect_bytes,
            flash_start_usb,
            flash_start_usb_bytes,
            plugin_list_local_bins,
            plugin_flash_ota1_usb,
            plugin_recover_boot_app0,
            open_api_status,
            open_api_configure,
            open_api_set_transport,
            companion_status,
            companion_start,
            companion_stop,
            companion_logs,
            companion_elevate_sensors,
            companion_register_sensors_task,
            card_plugins_list,
            card_plugins_save,
            card_plugins_run,
            list_card_plugins,
            set_card_plugin_enabled,
            set_card_plugin_slot,
            run_card_plugin_now,
            open_card_plugins_dir,
            get_desktop_prefs,
            set_desktop_prefs,
        ])
        .run(tauri::generate_context!())
        .expect("error while running GP1247AI Studio");
}
