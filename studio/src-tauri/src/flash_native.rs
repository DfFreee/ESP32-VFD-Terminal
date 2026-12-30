use crate::usb_native::UsbManager;
use serde::Serialize;
use std::fs::{self, File};
use std::io::{BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread;
use tauri::{AppHandle, Emitter, State};

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

#[derive(Debug, Clone, Serialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub struct BinInspectResult {
    pub valid: bool,
    pub kind: String, // "full" | "app" | "invalid"
    pub size_bytes: u64,
    pub sha16: String,
    pub boot_magic_ok: bool,
    pub part_magic_ok: bool,
    pub app_magic_ok: bool,
    pub flash_addr: String,
    pub note: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BundledFirmwareInfo {
    pub found: bool,
    pub name: String,
    pub path: String,
    pub size_bytes: u64,
    pub sha16: String,
    pub esptool_path: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct FlashProgressEvent {
    pub stage: String, // "idle" | "preparing" | "erasing" | "writing" | "done" | "error"
    pub percent: u32,
    pub message: String,
    pub log_line: Option<String>,
}

static FLASH_BUSY: AtomicBool = AtomicBool::new(false);

/// Minimal dependency-free SHA-256 returning uppercase 16-hex-char prefix (matches PowerShell SHA16).
pub fn sha256_prefix16(data: &[u8]) -> String {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    ];
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];
    let bit_len = (data.len() as u64) * 8;
    let mut msg = data.to_vec();
    msg.push(0x80);
    while (msg.len() % 64) != 56 {
        msg.push(0);
    }
    msg.extend_from_slice(&bit_len.to_be_bytes());

    let mut w = [0u32; 64];
    for chunk in msg.chunks_exact(64) {
        for i in 0..16 {
            w[i] = u32::from_be_bytes([chunk[i * 4], chunk[i * 4 + 1], chunk[i * 4 + 2], chunk[i * 4 + 3]]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = h;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let temp1 = hh.wrapping_add(s1).wrapping_add(ch).wrapping_add(K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let temp2 = s0.wrapping_add(maj);
            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(temp1);
            d = c;
            c = b;
            b = a;
            a = temp1.wrapping_add(temp2);
        }
        h[0] = h[0].wrapping_add(a);
        h[1] = h[1].wrapping_add(b);
        h[2] = h[2].wrapping_add(c);
        h[3] = h[3].wrapping_add(d);
        h[4] = h[4].wrapping_add(e);
        h[5] = h[5].wrapping_add(f);
        h[6] = h[6].wrapping_add(g);
        h[7] = h[7].wrapping_add(hh);
    }
    format!("{:08X}{:08X}", h[0], h[1])
}

/// Inspects ESP32-S3 firmware binary magics to classify `full` (0x0) vs `app` (0x10000) vs `invalid`.
pub fn inspect_bin_bytes(data: &[u8]) -> BinInspectResult {
    let size_bytes = data.len() as u64;
    let sha16 = sha256_prefix16(data);
    let boot_magic_ok = data.first() == Some(&0xE9);
    let part_magic_ok = data.len() > 0x8002 && data[0x8000] == 0xAA && data[0x8001] == 0x50;
    let app_magic_ok = data.len() > 0x10000 && data[0x10000] == 0xE9;

    if boot_magic_ok && part_magic_ok && app_magic_ok {
        BinInspectResult {
            valid: true,
            kind: "full".to_string(),
            size_bytes,
            sha16,
            boot_magic_ok,
            part_magic_ok,
            app_magic_ok,
            flash_addr: "0x0 (分段保 NVS)".to_string(),
            note: "已识别整片出厂合并镜像 full.bin（含引导/分区表/boot_app0/app0），默认物理跳过 NVS 保留配置".to_string(),
        }
    } else if boot_magic_ok && size_bytes >= 64 * 1024 && !part_magic_ok {
        BinInspectResult {
            valid: true,
            kind: "app".to_string(),
            size_bytes,
            sha16,
            boot_magic_ok,
            part_magic_ok,
            app_magic_ok: true,
            flash_addr: "0x10000 (仅应用)".to_string(),
            note: "已识别纯应用镜像 firmware.bin，仅刷写 app0 分区，100% 保留 NVS 与用户配置".to_string(),
        }
    } else {
        BinInspectResult {
            valid: false,
            kind: "invalid".to_string(),
            size_bytes,
            sha16,
            boot_magic_ok,
            part_magic_ok,
            app_magic_ok,
            flash_addr: "--".to_string(),
            note: "未检测到合法 ESP32-S3 镜像魔数（0xE9），已拦截烧录防变砖".to_string(),
        }
    }
}

/// Parses exact ESP32-S3 image length at `offset` (matches VFD_Flasher.cs `ParseEspImageLength`).
pub fn parse_esp_image_length(data: &[u8], offset: usize, max_len: usize) -> Option<usize> {
    if offset + 24 > data.len() || data[offset] != 0xE9 {
        return None;
    }
    let seg_count = data[offset + 1] as usize;
    if seg_count == 0 || seg_count > 16 {
        return None;
    }
    let mut pos = offset + 24;
    for _ in 0..seg_count {
        if pos + 8 > data.len() {
            return None;
        }
        let seg_len = u32::from_le_bytes([data[pos + 4], data[pos + 5], data[pos + 6], data[pos + 7]]) as usize;
        pos += 8;
        if pos + seg_len > data.len() {
            return None;
        }
        pos += seg_len;
    }
    // Pad to 16-byte boundary + 1 checksum byte (+ optional 32-byte SHA256 digest if hash_appended byte == 1)
    let hash_appended = data[offset + 23] == 1;
    let rem = (pos - offset) % 16;
    let pad = 16 - rem; // checksum sits in last byte of 16B block
    let mut end = pos + pad;
    if hash_appended {
        end += 32;
    }
    let total = end - offset;
    if total > max_len || offset + total > data.len() {
        return None;
    }
    Some(total)
}

/// Parses ESP32 partition table at `0x8000` to locate the NVS partition offset & size.
pub fn parse_nvs_region(data: &[u8]) -> Option<(usize, usize)> {
    if data.len() < 0x9000 {
        return None;
    }
    for i in 0..95 {
        let off = 0x8000 + i * 32;
        if off + 32 > data.len() {
            break;
        }
        if data[off] != 0xAA || data[off + 1] != 0x50 {
            break;
        }
        let ptype = data[off + 2];
        let psub = data[off + 3];
        if ptype == 0x01 && psub == 0x02 {
            let addr = u32::from_le_bytes([data[off + 4], data[off + 5], data[off + 6], data[off + 7]]) as usize;
            let size = u32::from_le_bytes([data[off + 8], data[off + 9], data[off + 10], data[off + 11]]) as usize;
            if addr >= 0x9000 && size > 0 {
                return Some((addr, size));
            }
        }
    }
    None
}

/// Exact NVS-preserving 4-segment slice spec matching `VFD_Flasher.cs`!
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SegmentSpec {
    pub address: u32,
    pub src_offset: usize,
    pub length: usize,
    pub label: &'static str,
    pub dio_flags: bool,
}

pub fn plan_full_bin_segments(data: &[u8]) -> Vec<SegmentSpec> {
    let nvs = parse_nvs_region(data);
    let boot_len = parse_esp_image_length(data, 0x0, 0x8000).unwrap_or(0x8000);
    let part_len = nvs.map(|(off, _)| off - 0x8000).unwrap_or(0x1000);
    let post_nvs = nvs.map(|(off, sz)| off + sz).unwrap_or(0xE000);

    let mut segs = vec![
        SegmentSpec {
            address: 0x0,
            src_offset: 0x0,
            length: boot_len,
            label: "bootloader",
            dio_flags: true,
        },
        SegmentSpec {
            address: 0x8000,
            src_offset: 0x8000,
            length: part_len,
            label: "partitions",
            dio_flags: false,
        },
    ];
    if post_nvs < 0x10000 && data.len() > 0x10000 {
        segs.push(SegmentSpec {
            address: post_nvs as u32,
            src_offset: post_nvs,
            length: 0x10000 - post_nvs,
            label: "boot_app0",
            dio_flags: false,
        });
        segs.push(SegmentSpec {
            address: 0x10000,
            src_offset: 0x10000,
            length: data.len() - 0x10000,
            label: "app0",
            dio_flags: false,
        });
    } else if data.len() > post_nvs {
        segs.push(SegmentSpec {
            address: post_nvs as u32,
            src_offset: post_nvs,
            length: data.len() - post_nvs,
            label: "app0",
            dio_flags: false,
        });
    }
    segs
}

/// Extracts a pure ESP32-S3 OTA App image from either a merged `full.bin` (slices from 0x10000)
/// or an already-standalone `app.bin` (`0xE9` magic, no partition table at 0x8000).
/// Never allows bootloader bytes to be sent to `/api/ota/upload`.
pub fn extract_ota_app_image(data: &[u8]) -> Result<(Vec<u8>, &'static str), String> {
    let info = inspect_bin_bytes(data);
    if !info.valid {
        return Err(info.note);
    }
    if info.kind == "full" {
        if data.len() <= 0x10000 + 64 * 1024 || data[0x10000] != 0xE9 {
            return Err("full.bin 中 0x10000 处缺少有效 App 镜像，已拦截无线 OTA".to_string());
        }
        return Ok((data[0x10000..].to_vec(), "sliced_from_full"));
    }
    Ok((data.to_vec(), "app_direct"))
}

pub(crate) fn resolve_flasher_dir() -> Option<PathBuf> {
    let mut cands = Vec::new();
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            cands.push(dir.join("resources").join("flasher"));
            cands.push(dir.join("flasher"));
            let mut cur = Some(dir);
            for _ in 0..4 {
                if let Some(p) = cur {
                    cands.push(p.join("firmware").join("release").join("bin"));
                    cur = p.parent();
                }
            }
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        cands.push(cwd.join("resources").join("flasher"));
        cands.push(cwd.join("firmware").join("release").join("bin"));
        if let Some(p) = cwd.parent() {
            cands.push(p.join("firmware").join("release").join("bin"));
        }
    }
    cands.into_iter().find(|p| p.join("esptool.exe").is_file())
}

#[tauri::command]
pub fn flash_list_bundled() -> BundledFirmwareInfo {
    let Some(dir) = resolve_flasher_dir() else {
        return BundledFirmwareInfo {
            found: false,
            name: String::new(),
            path: String::new(),
            size_bytes: 0,
            sha16: String::new(),
            esptool_path: String::new(),
        };
    };
    let esptool = dir.join("esptool.exe");
    let fw_name = "VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin";
    let fw_path = dir.join(fw_name);
    if !fw_path.is_file() {
        return BundledFirmwareInfo {
            found: false,
            name: String::new(),
            path: String::new(),
            size_bytes: 0,
            sha16: String::new(),
            esptool_path: esptool.to_string_lossy().to_string(),
        };
    }
    let data = fs::read(&fw_path).unwrap_or_default();
    let size_bytes = data.len() as u64;
    let sha16 = sha256_prefix16(&data);
    BundledFirmwareInfo {
        found: true,
        name: fw_name.to_string(),
        path: fw_path.to_string_lossy().to_string(),
        size_bytes,
        sha16,
        esptool_path: esptool.to_string_lossy().to_string(),
    }
}

#[tauri::command]
pub fn flash_inspect_bin(path: String) -> Result<BinInspectResult, String> {
    let mut f = File::open(&path).map_err(|e| format!("无法打开文件: {e}"))?;
    let mut data = Vec::new();
    f.read_to_end(&mut data).map_err(|e| format!("读取文件失败: {e}"))?;
    Ok(inspect_bin_bytes(&data))
}

#[tauri::command]
pub fn flash_inspect_bytes(bytes_b64: String) -> Result<BinInspectResult, String> {
    use base64::Engine;
    let data = base64::engine::general_purpose::STANDARD
        .decode(bytes_b64.as_bytes())
        .map_err(|e| format!("Base64 解码失败: {e}"))?;
    Ok(inspect_bin_bytes(&data))
}

#[tauri::command]
pub fn flash_start_usb_bytes(
    port: String,
    file_name: String,
    bytes_b64: String,
    mode: String,
    app: AppHandle,
    usb_mgr: State<'_, Arc<UsbManager>>,
) -> Result<(), String> {
    use base64::Engine;
    let data = base64::engine::general_purpose::STANDARD
        .decode(bytes_b64.as_bytes())
        .map_err(|e| format!("Base64 解码失败: {e}"))?;
    let safe_name = file_name
        .chars()
        .map(|c| if c.is_ascii_alphanumeric() || c == '.' || c == '-' || c == '_' { c } else { '_' })
        .collect::<String>();
    let tmp_path = std::env::temp_dir().join(format!("gp1247_upload_{safe_name}"));
    fs::write(&tmp_path, &data).map_err(|e| format!("写入临时镜像失败: {e}"))?;
    flash_start_usb(port, tmp_path.to_string_lossy().to_string(), mode, app, usb_mgr)
}

fn emit_prog(app: &AppHandle, stage: &str, percent: u32, message: &str, log_line: Option<String>) {
    let _ = app.emit(
        "vfd://flash-progress",
        FlashProgressEvent {
            stage: stage.to_string(),
            percent: percent.min(100),
            message: message.to_string(),
            log_line,
        },
    );
}

fn parse_pct_from_line(line: &str) -> Option<u32> {
    // Matches "( 42.3 %)" or "(42%)"
    let start = line.find('(')?;
    let rest = &line[start + 1..];
    let end = rest.find('%')?;
    let num_str = rest[..end].trim();
    num_str.parse::<f32>().ok().map(|v| v.round().clamp(0.0, 100.0) as u32)
}

fn run_esptool_stream(
    esptool: &Path,
    args: &[String],
    app: &AppHandle,
    stage: &str,
    p_start: u32,
    p_end: u32,
) -> Result<(), String> {
    let mut cmd = Command::new(esptool);
    cmd.args(args)
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);

    let mut child = cmd
        .spawn()
        .map_err(|e| format!("无法启动 esptool.exe: {e}"))?;

    if let Some(stdout) = child.stdout.take() {
        let app_c = app.clone();
        let st = stage.to_string();
        thread::spawn(move || {
            let reader = BufReader::new(stdout);
            for line in reader.lines().map_while(Result::ok) {
                let pct = parse_pct_from_line(&line)
                    .map(|p| p_start + ((p_end.saturating_sub(p_start)) * p) / 100)
                    .unwrap_or(p_start);
                emit_prog(&app_c, &st, pct, "正在烧录...", Some(line));
            }
        });
    }
    if let Some(stderr) = child.stderr.take() {
        let app_c = app.clone();
        let st = stage.to_string();
        thread::spawn(move || {
            let reader = BufReader::new(stderr);
            for line in reader.lines().map_while(Result::ok) {
                emit_prog(&app_c, &st, p_start, "正在烧录...", Some(line));
            }
        });
    }

    let status = child.wait().map_err(|e| format!("等待 esptool 失败: {e}"))?;
    if !status.success() {
        return Err(format!("esptool 退出异常 (code={:?})", status.code()));
    }
    Ok(())
}

#[tauri::command]
pub fn flash_start_usb(
    port: String,
    file_path: String,
    mode: String, // "keep_nvs" | "full_preserve_nvs" | "erase_all"
    app: AppHandle,
    usb_mgr: State<'_, Arc<UsbManager>>,
) -> Result<(), String> {
    if FLASH_BUSY.swap(true, Ordering::SeqCst) {
        return Err("当前已有烧录任务正在进行，请等待完成".to_string());
    }
    let Some(flasher_dir) = resolve_flasher_dir() else {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("未找到 esptool.exe，请检查 resources/flasher 目录".to_string());
    };
    let esptool = flasher_dir.join("esptool.exe");
    let data = match fs::read(&file_path) {
        Ok(d) => d,
        Err(e) => {
            FLASH_BUSY.store(false, Ordering::SeqCst);
            return Err(format!("无法读取固件文件: {e}"));
        }
    };
    let info = inspect_bin_bytes(&data);
    if !info.valid {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err(info.note);
    }
    let do_erase = mode == "erase_all";
    if do_erase && info.kind != "full" {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("纯应用镜像 firmware.bin 不含引导与分区表，禁止搭配整片擦除！".to_string());
    }

    // Automatically disconnect & release COM handle to prevent PermissionError(13)!
    usb_mgr.disconnect();
    emit_prog(&app, "preparing", 2, "已自动释放串口句柄，准备启动 esptool...", Some(format!("TARGET={port} MODE={mode} KIND={}", info.kind)));

    thread::spawn(move || {
        let res = (|| -> Result<(), String> {
            thread::sleep(std::time::Duration::from_millis(250));
            let base = vec![
                "--chip".to_string(),
                "esp32s3".to_string(),
                "--port".to_string(),
                port.clone(),
                "--baud".to_string(),
                "921600".to_string(),
            ];

            if do_erase {
                emit_prog(&app, "erasing", 4, "步骤 1/2：正在擦除整片 16MB Flash...", Some("=== erase-flash ===".into()));
                let mut args = base.clone();
                args.extend([
                    "--before".into(), "default-reset".into(),
                    "--after".into(), "no-reset".into(),
                    "erase-flash".into(),
                ]);
                run_esptool_stream(&esptool, &args, &app, "erasing", 4, 15)?;
            }

            if info.kind == "app" {
                emit_prog(&app, "writing", 15, "正在仅写入 app0 (0x10000)，100% 保留 NVS...", Some("=== write-flash 0x10000 firmware.bin ===".into()));
                let mut args = base.clone();
                args.extend([
                    "--before".into(), "default-reset".into(),
                    "--after".into(), "hard-reset".into(),
                    "write-flash".into(),
                    "-z".into(),
                    "--flash-mode".into(), "keep".into(),
                    "--flash-freq".into(), "keep".into(),
                    "--flash-size".into(), "keep".into(),
                    "0x10000".into(),
                    file_path.clone(),
                ]);
                run_esptool_stream(&esptool, &args, &app, "writing", 15, 99)?;
            } else {
                // Full merged binary: slice into exact 4 segments matching VFD_Flasher.cs (skips 0x9000..0xDFFF NVS!)
                let segs = plan_full_bin_segments(&data);
                let tmp_dir = std::env::temp_dir().join(format!("gp1247_flash_{}", std::process::id()));
                let _ = fs::remove_dir_all(&tmp_dir);
                fs::create_dir_all(&tmp_dir).map_err(|e| format!("创建临时目录失败: {e}"))?;

                let p_base = if do_erase { 15u32 } else { 5u32 };
                let spans: [(u32, u32); 4] = [
                    (p_base, p_base + 5),
                    (p_base + 5, p_base + 8),
                    (p_base + 8, p_base + 11),
                    (p_base + 11, 99),
                ];

                let mut seg_res: Result<(), String> = Ok(());
                for (idx, seg) in segs.iter().enumerate() {
                    let seg_path = tmp_dir.join(format!("seg{idx}_{}.bin", seg.label));
                    let mut sf = File::create(&seg_path).map_err(|e| e.to_string())?;
                    sf.write_all(&data[seg.src_offset..seg.src_offset + seg.length]).map_err(|e| e.to_string())?;
                    drop(sf);

                    let is_last = idx + 1 == segs.len();
                    let (ps, pe) = spans.get(idx).copied().unwrap_or((p_base, 99));
                    emit_prog(
                        &app,
                        "writing",
                        ps,
                        &format!("正在写入段 {}/{}：{} (0x{:X})...", idx + 1, segs.len(), seg.label, seg.address),
                        Some(format!("=== segment {} @ 0x{:X} ({} B) ===", seg.label, seg.address, seg.length)),
                    );

                    let mut args = base.clone();
                    args.extend([
                        "--before".into(), "default-reset".into(),
                        "--after".into(), if is_last { "hard-reset" } else { "no-reset" }.into(),
                        "write-flash".into(),
                        "-z".into(),
                    ]);
                    if seg.dio_flags {
                        args.extend([
                            "--flash-mode".into(), "dio".into(),
                            "--flash-freq".into(), "80m".into(),
                            "--flash-size".into(), "16MB".into(),
                        ]);
                    } else {
                        args.extend([
                            "--flash-mode".into(), "keep".into(),
                            "--flash-freq".into(), "keep".into(),
                            "--flash-size".into(), "keep".into(),
                        ]);
                    }
                    args.push(format!("0x{:X}", seg.address));
                    args.push(seg_path.to_string_lossy().to_string());

                    if let Err(e) = run_esptool_stream(&esptool, &args, &app, "writing", ps, pe) {
                        seg_res = Err(e);
                        break;
                    }
                }
                let _ = fs::remove_dir_all(&tmp_dir);
                seg_res?;
            }
            Ok(())
        })();

        FLASH_BUSY.store(false, Ordering::SeqCst);
        match res {
            Ok(()) => emit_prog(&app, "done", 100, "烧录成功并已硬件复位！", Some("FLASH_DONE_OK".into())),
            Err(e) => emit_prog(&app, "error", 0, &e, Some(format!("FLASH_ERR: {e}"))),
        }
    });

    Ok(())
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct LocalPluginBinInfo {
    pub name: String,
    pub path: String,
    pub size_bytes: u64,
    pub sha16: String,
    pub project_name: String,
    pub version: String,
    pub valid: bool,
}

fn resolve_ota_plugins_dir() -> PathBuf {
    if let Ok(exe) = std::env::current_exe() {
        if let Some(parent) = exe.parent() {
            let p = parent.join("plugins").join("ota_apps");
            if p.exists() {
                return p;
            }
            if parent.join("resources").exists() {
                let _ = fs::create_dir_all(&p);
                return p;
            }
        }
    }
    let dev = PathBuf::from("plugins").join("ota_apps");
    if dev.exists() {
        return dev;
    }
    PathBuf::from("..").join("firmware_plugins").join("life_gray4").join("release")
}

fn read_esp_app_desc(data: &[u8]) -> (String, String) {
    if data.len() < 0x70 || data[0] != 0xE9 {
        return (String::new(), String::new());
    }
    let magic = u32::from_le_bytes([data[0x20], data[0x21], data[0x22], data[0x23]]);
    if magic != 0xABCD_5432 {
        return (String::new(), String::new());
    }
    let cstr = |s: &[u8]| {
        let end = s.iter().position(|&b| b == 0).unwrap_or(s.len());
        String::from_utf8_lossy(&s[..end]).trim().to_string()
    };
    (cstr(&data[0x50..0x70]), cstr(&data[0x30..0x50]))
}

#[tauri::command]
pub fn plugin_list_local_bins() -> Vec<LocalPluginBinInfo> {
    let dir = resolve_ota_plugins_dir();
    let mut out = Vec::new();
    let Ok(rd) = fs::read_dir(&dir) else {
        return out;
    };
    for e in rd.flatten() {
        let p = e.path();
        if p.extension().and_then(|s| s.to_str()).map(|s| s.eq_ignore_ascii_case("bin")) != Some(true) {
            continue;
        }
        let Ok(data) = fs::read(&p) else { continue };
        let valid = data.len() > 256 && data.len() <= 0x400000 && data[0] == 0xE9;
        let (project_name, version) = read_esp_app_desc(&data);
        out.push(LocalPluginBinInfo {
            name: p.file_name().and_then(|s| s.to_str()).unwrap_or("").to_string(),
            path: p.to_string_lossy().to_string(),
            size_bytes: data.len() as u64,
            sha16: sha256_prefix16(&data),
            project_name,
            version,
            valid,
        });
    }
    out.sort_by(|a, b| a.name.cmp(&b.name));
    out
}

#[tauri::command]
pub fn plugin_flash_ota1_usb(
    port: String,
    path: String,
    app: AppHandle,
    usb: State<'_, Arc<UsbManager>>,
) -> Result<(), String> {
    if FLASH_BUSY.swap(true, Ordering::SeqCst) {
        return Err("正在烧录中，请等待当前任务完成".into());
    }
    let port = port.trim().to_string();
    let path_buf = PathBuf::from(path.trim());
    let meta_len = match fs::metadata(&path_buf) {
        Ok(m) => m.len(),
        Err(e) => {
            FLASH_BUSY.store(false, Ordering::SeqCst);
            return Err(format!("读取插件文件元数据失败: {e}"));
        }
    };
    if meta_len == 0 || meta_len > 0x400000 {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("非法插件镜像大小（必须大于 0 且不超过 4 MB）".into());
    }
    let data = match fs::read(&path_buf) {
        Ok(d) => d,
        Err(e) => {
            FLASH_BUSY.store(false, Ordering::SeqCst);
            return Err(format!("读取插件文件失败: {e}"));
        }
    };
    if data.is_empty() || data.len() > 0x400000 || data[0] != 0xE9 {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("非法插件镜像（必须以 0xE9 开头且不超过 4 MB）".into());
    }
    let Some(flasher_dir) = resolve_flasher_dir() else {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("未找到 esptool.exe，请检查 resources/flasher 目录".into());
    };
    let esptool = flasher_dir.join("esptool.exe");
    usb.disconnect();

    thread::spawn(move || {
        thread::sleep(std::time::Duration::from_millis(250));
        emit_prog(&app, "preparing", 4, "正在写入 ota_1 独立插件槽 (0x410000)，绝不动主固件与 NVS...", None);
        let args = vec![
            "--chip".into(), "esp32s3".into(),
            "--port".into(), port,
            "--baud".into(), "921600".into(),
            "--before".into(), "default-reset".into(),
            "--after".into(), "hard-reset".into(),
            "write-flash".into(), "-z".into(),
            "0x410000".into(),
            path_buf.to_string_lossy().to_string(),
        ];
        let res = run_esptool_stream(&esptool, &args, &app, "writing", 10, 98);
        FLASH_BUSY.store(false, Ordering::SeqCst);
        match res {
            Ok(()) => emit_prog(&app, "done", 100, "插件已写入 ota_1 (0x410000) 并重启回到主固件！", Some("PLUGIN_OTA1_OK".into())),
            Err(e) => emit_prog(&app, "error", 0, &e, Some(format!("PLUGIN_OTA1_ERR: {e}"))),
        }
    });
    Ok(())
}

/// Safety Layer 3: 1-second rescue — flashes ONLY 8 KB boot_app0.bin at 0xE000 to restore app0 boot!
#[tauri::command]
pub fn plugin_recover_boot_app0(
    port: String,
    app: AppHandle,
    usb: State<'_, Arc<UsbManager>>,
) -> Result<(), String> {
    if FLASH_BUSY.swap(true, Ordering::SeqCst) {
        return Err("正在烧录中，请等待当前任务完成".into());
    }
    let Some(flasher_dir) = resolve_flasher_dir() else {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err("未找到 esptool.exe，请检查 resources/flasher 目录".into());
    };
    let esptool = flasher_dir.join("esptool.exe");
    let full_path = flasher_dir.join("VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin");
    let mut boot_app0 = vec![0xFFu8; 0x2000];
    if let Ok(full) = fs::read(&full_path) {
        if full.len() >= 0x10000 {
            boot_app0.copy_from_slice(&full[0xE000..0x10000]);
        }
    }
    let tmp_path = std::env::temp_dir().join("gp1247_recover_boot_app0.bin");
    if let Err(e) = fs::write(&tmp_path, &boot_app0) {
        FLASH_BUSY.store(false, Ordering::SeqCst);
        return Err(format!("创建恢复文件失败: {e}"));
    }
    usb.disconnect();
    let port = port.trim().to_string();

    thread::spawn(move || {
        thread::sleep(std::time::Duration::from_millis(250));
        emit_prog(&app, "preparing", 10, "正在执行 1 秒救砖：仅写 8KB 0xE000 boot_app0.bin...", None);
        let args = vec![
            "--chip".into(), "esp32s3".into(),
            "--port".into(), port,
            "--baud".into(), "921600".into(),
            "--before".into(), "default-reset".into(),
            "--after".into(), "hard-reset".into(),
            "write-flash".into(),
            "0xE000".into(),
            tmp_path.to_string_lossy().to_string(),
        ];
        let res = run_esptool_stream(&esptool, &args, &app, "writing", 20, 98);
        let _ = fs::remove_file(&tmp_path);
        FLASH_BUSY.store(false, Ordering::SeqCst);
        match res {
            Ok(()) => emit_prog(&app, "done", 100, "已恢复主固件引导 (app0)，设备正在重启！", Some("RECOVER_APP0_OK".into())),
            Err(e) => emit_prog(&app, "error", 0, &e, Some(format!("RECOVER_APP0_ERR: {e}"))),
        }
    });
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sha256_prefix16_matches_standard_abc() {
        // SHA-256("abc") = ba7816bf8f01cfea...
        assert_eq!(sha256_prefix16(b"abc"), "BA7816BF8F01CFEA");
    }

    #[test]
    fn inspect_classifies_full_app_and_invalid() {
        let mut full = vec![0xFFu8; 0x12000];
        full[0] = 0xE9;
        full[0x8000] = 0xAA;
        full[0x8001] = 0x50;
        full[0x8002] = 0x01; // data
        full[0x8003] = 0x02; // nvs
        full[0x8004..0x8008].copy_from_slice(&0x9000u32.to_le_bytes());
        full[0x8008..0x800C].copy_from_slice(&0x5000u32.to_le_bytes());
        full[0x10000] = 0xE9;

        let res_full = inspect_bin_bytes(&full);
        assert!(res_full.valid);
        assert_eq!(res_full.kind, "full");
        let segs = plan_full_bin_segments(&full);
        assert_eq!(segs.len(), 4);
        // Verify NVS 0x9000..0xDFFF is strictly skipped!
        assert_eq!(segs[0].address, 0x0);
        assert!(segs[0].dio_flags);
        assert_eq!(segs[1].address, 0x8000);
        assert_eq!(segs[1].length, 0x1000);
        assert_eq!(segs[2].address, 0xE000);
        assert_eq!(segs[3].address, 0x10000);

        let mut app = vec![0x00u8; 70 * 1024];
        app[0] = 0xE9;
        let res_app = inspect_bin_bytes(&app);
        assert!(res_app.valid);
        assert_eq!(res_app.kind, "app");

        let bad = vec![0x12u8; 1024];
        let res_bad = inspect_bin_bytes(&bad);
        assert!(!res_bad.valid);
        assert_eq!(res_bad.kind, "invalid");
    }

    #[test]
    fn extract_ota_app_image_slices_full_passes_app_and_rejects_invalid() {
        // 1) Merged full.bin (0x10000 bootloader+part+nvs+boot_app0 + 70KB app0)
        let mut full = vec![0xAAu8; 0x10000 + 70 * 1024];
        full[0] = 0xE9;
        full[0x8000] = 0xAA;
        full[0x8001] = 0x50;
        full[0x8002] = 0x01;
        full[0x8003] = 0x02;
        full[0x8004..0x8008].copy_from_slice(&0x9000u32.to_le_bytes());
        full[0x8008..0x800C].copy_from_slice(&0x5000u32.to_le_bytes());
        full[0x10000] = 0xE9;
        full[0x10020..0x10024].copy_from_slice(&0xABCD5432u32.to_le_bytes());
        let (sliced, kind) = extract_ota_app_image(&full).expect("full.bin should slice cleanly");
        assert_eq!(kind, "sliced_from_full");
        assert_eq!(sliced.len(), 70 * 1024);
        assert_eq!(sliced[0], 0xE9);
        assert_eq!(&sliced[0x20..0x24], &0xABCD5432u32.to_le_bytes());

        // 2) Standalone app.bin
        let mut app = vec![0x00u8; 70 * 1024];
        app[0] = 0xE9;
        app[0x20..0x24].copy_from_slice(&0xABCD5432u32.to_le_bytes());
        let (direct, kind2) = extract_ota_app_image(&app).expect("app.bin should pass directly");
        assert_eq!(kind2, "app_direct");
        assert_eq!(direct.len(), 70 * 1024);

        // 3) Invalid / random bytes
        let junk = vec![0x55u8; 2048];
        assert!(extract_ota_app_image(&junk).is_err());

        // 4) Bootloader-only image with partition table but missing app at 0x10000
        let mut broken_full = vec![0xFFu8; 0x12000];
        broken_full[0] = 0xE9;
        broken_full[0x8000] = 0xAA;
        broken_full[0x8001] = 0x50;
        broken_full[0x10000] = 0x00;
        assert!(extract_ota_app_image(&broken_full).is_err());
    }
}
