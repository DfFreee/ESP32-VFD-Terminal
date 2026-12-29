use flate2::read::ZlibDecoder;
use serde::Serialize;
use std::io::Read;
use std::sync::{Arc, Mutex};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use tauri::State;

pub const CLOUD_W: usize = 256;
pub const CLOUD_H: usize = 128;
pub const CLOUD_BYTES: usize = (CLOUD_W * CLOUD_H) / 4; // 8,192 B
const MAX_SAT_PNG_BYTES: usize = 2 * 1024 * 1024; // 2 MB cap (prevents HTTP/IDAT/zlib bombs)

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CloudSyncStatus {
    pub ok: bool,
    pub pushed_to_device: bool,
    pub active_sources: Vec<String>,
    pub updated_at_ms: u64,
    pub clear_pct: f32,
    pub thin_pct: f32,
    pub mid_pct: f32,
    pub thick_pct: f32,
    pub coverage_pct: f32,
    pub error: Option<String>,
}

impl Default for CloudSyncStatus {
    fn default() -> Self {
        Self {
            ok: false,
            pushed_to_device: false,
            active_sources: Vec::new(),
            updated_at_ms: 0,
            clear_pct: 0.0,
            thin_pct: 0.0,
            mid_pct: 0.0,
            thick_pct: 0.0,
            coverage_pct: 0.0,
            error: None,
        }
    }
}

pub struct CloudSyncState {
    pub last: Mutex<CloudSyncStatus>,
}

impl CloudSyncState {
    pub fn new() -> Self {
        Self {
            last: Mutex::new(CloudSyncStatus::default()),
        }
    }
}

#[derive(Clone, Copy)]
enum SatStyle {
    GrayIr,
    GibsBand13,
}

struct SatSource {
    name: &'static str,
    url: &'static str,
    style: SatStyle,
}

// 5 verified free, no-API-key geostationary IR10.8 / Band 13 sources covering 360° globe
const SAT_SOURCES: &[SatSource] = &[
    SatSource {
        name: "Himawari-9",
        url: "https://gibs.earthdata.nasa.gov/wms/epsg4326/best/wms.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.3.0&LAYERS=Himawari_AHI_Band13_Clean_Infrared&STYLES=&FORMAT=image/png&TRANSPARENT=TRUE&CRS=EPSG:4326&BBOX=-90,-180,90,180&WIDTH=256&HEIGHT=128",
        style: SatStyle::GibsBand13,
    },
    SatSource {
        name: "Meteosat-FES",
        url: "https://view.eumetsat.int/geoserver/ows?service=WMS&request=GetMap&layers=msg_fes:ir108&format=image/png&width=256&height=128&srs=EPSG:4326&bbox=-180,-90,180,90&transparent=true",
        style: SatStyle::GrayIr,
    },
    SatSource {
        name: "Meteosat-IODC",
        url: "https://view.eumetsat.int/geoserver/ows?service=WMS&request=GetMap&layers=msg_iodc:ir108&format=image/png&width=256&height=128&srs=EPSG:4326&bbox=-180,-90,180,90&transparent=true",
        style: SatStyle::GrayIr,
    },
    SatSource {
        name: "GOES-East",
        url: "https://gibs.earthdata.nasa.gov/wms/epsg4326/best/wms.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.3.0&LAYERS=GOES-East_ABI_Band13_Clean_Infrared&STYLES=&FORMAT=image/png&TRANSPARENT=TRUE&CRS=EPSG:4326&BBOX=-90,-180,90,180&WIDTH=256&HEIGHT=128",
        style: SatStyle::GibsBand13,
    },
    SatSource {
        name: "GOES-West",
        url: "https://gibs.earthdata.nasa.gov/wms/epsg4326/best/wms.cgi?SERVICE=WMS&REQUEST=GetMap&VERSION=1.3.0&LAYERS=GOES-West_ABI_Band13_Clean_Infrared&STYLES=&FORMAT=image/png&TRANSPARENT=TRUE&CRS=EPSG:4326&BBOX=-90,-180,90,180&WIDTH=256&HEIGHT=128",
        style: SatStyle::GibsBand13,
    },
];

pub struct DecodedPng {
    width: usize,
    height: usize,
    rgba: Vec<u8>,
}

fn paeth(a: u8, b: u8, c: u8) -> u8 {
    let ai = a as i32;
    let bi = b as i32;
    let ci = c as i32;
    let p = ai + bi - ci;
    let pa = (p - ai).abs();
    let pb = (p - bi).abs();
    let pc = (p - ci).abs();
    if pa <= pb && pa <= pc {
        a
    } else if pb <= pc {
        b
    } else {
        c
    }
}

/// Minimal zero-dependency 8-bit PNG decoder (uses already-linked flate2).
/// Supports color types 0 (Gray), 2 (RGB), 3 (Indexed+PLTE+tRNS), 4 (Gray+A), 6 (RGBA).
pub fn decode_png_rgba(bytes: &[u8]) -> Result<DecodedPng, String> {
    const SIG: [u8; 8] = [137, 80, 78, 71, 13, 10, 26, 10];
    if bytes.len() < 8 || bytes[..8] != SIG {
        return Err("not a PNG".into());
    }
    let mut pos = 8usize;
    let mut width = 0usize;
    let mut height = 0usize;
    let mut bit_depth = 0u8;
    let mut color_type = 0u8;
    let mut interlace = 0u8;
    let mut plte: Vec<u8> = Vec::new();
    let mut trns: Vec<u8> = Vec::new();
    let mut idat: Vec<u8> = Vec::new();

    while pos + 8 <= bytes.len() {
        let len = u32::from_be_bytes([bytes[pos], bytes[pos + 1], bytes[pos + 2], bytes[pos + 3]]) as usize;
        let ctype = &bytes[pos + 4..pos + 8];
        pos += 8;
        let chunk_end = pos
            .checked_add(len)
            .and_then(|v| v.checked_add(4))
            .ok_or_else(|| "PNG chunk length overflow".to_string())?;
        if chunk_end > bytes.len() {
            return Err("truncated PNG chunk".into());
        }
        let data = &bytes[pos..pos + len];
        pos = chunk_end;
        match ctype {
            b"IHDR" => {
                if data.len() < 13 {
                    return Err("bad IHDR".into());
                }
                width = u32::from_be_bytes([data[0], data[1], data[2], data[3]]) as usize;
                height = u32::from_be_bytes([data[4], data[5], data[6], data[7]]) as usize;
                bit_depth = data[8];
                color_type = data[9];
                interlace = data[12];
            }
            b"PLTE" => plte.extend_from_slice(data),
            b"tRNS" => trns.extend_from_slice(data),
            b"IDAT" => {
                if idat.len().checked_add(data.len()).map_or(true, |n| n > MAX_SAT_PNG_BYTES) {
                    return Err("PNG IDAT exceeds 2MB limit".into());
                }
                idat.extend_from_slice(data);
            }
            b"IEND" => break,
            _ => {}
        }
    }

    if width == 0 || height == 0 || width > 2048 || height > 1024 {
        return Err("invalid PNG dimensions".into());
    }
    if bit_depth != 8 || interlace != 0 {
        return Err(format!("unsupported PNG format depth={} interlace={}", bit_depth, interlace));
    }
    let bpp = match color_type {
        0 => 1usize,
        2 => 3,
        3 => 1,
        4 => 2,
        6 => 4,
        _ => return Err(format!("unsupported color_type={}", color_type)),
    };

    let row_bytes = width.checked_mul(bpp).ok_or_else(|| "PNG row overflow".to_string())?;
    let expected = height
        .checked_mul(row_bytes.checked_add(1).ok_or_else(|| "PNG stride overflow".to_string())?)
        .ok_or_else(|| "PNG buffer overflow".to_string())?;
    let mut raw = Vec::with_capacity(expected.min(MAX_SAT_PNG_BYTES));
    let mut dec = ZlibDecoder::new(&idat[..]).take((expected as u64).saturating_add(1));
    dec.read_to_end(&mut raw).map_err(|e| format!("zlib error: {}", e))?;
    if raw.len() != expected {
        return Err(format!("PNG scanline length mismatch: got {} expected {}", raw.len(), expected));
    }

    let mut recon = vec![0u8; height * row_bytes];
    for y in 0..height {
        let ftype = raw[y * (row_bytes + 1)];
        let src = &raw[y * (row_bytes + 1) + 1..(y + 1) * (row_bytes + 1)];
        let row_off = y * row_bytes;
        for i in 0..row_bytes {
            let a = if i >= bpp { recon[row_off + i - bpp] } else { 0 };
            let b = if y > 0 { recon[row_off - row_bytes + i] } else { 0 };
            let c = if y > 0 && i >= bpp { recon[row_off - row_bytes + i - bpp] } else { 0 };
            recon[row_off + i] = match ftype {
                0 => src[i],
                1 => src[i].wrapping_add(a),
                2 => src[i].wrapping_add(b),
                3 => src[i].wrapping_add((((a as u16) + (b as u16)) / 2) as u8),
                4 => src[i].wrapping_add(paeth(a, b, c)),
                _ => return Err(format!("bad PNG filter {}", ftype)),
            };
        }
    }

    let mut rgba = vec![0u8; width * height * 4];
    for y in 0..height {
        for x in 0..width {
            let di = (y * width + x) * 4;
            let si = y * row_bytes + x * bpp;
            match color_type {
                0 => {
                    let g = recon[si];
                    let a = if trns.len() >= 2 && g == trns[1] { 0 } else { 255 };
                    rgba[di..di + 4].copy_from_slice(&[g, g, g, a]);
                }
                2 => {
                    let r = recon[si];
                    let g = recon[si + 1];
                    let b = recon[si + 2];
                    rgba[di..di + 4].copy_from_slice(&[r, g, b, 255]);
                }
                3 => {
                    let idx = recon[si] as usize;
                    if idx * 3 + 2 < plte.len() {
                        let a = trns.get(idx).copied().unwrap_or(255);
                        rgba[di..di + 4].copy_from_slice(&[plte[idx * 3], plte[idx * 3 + 1], plte[idx * 3 + 2], a]);
                    }
                }
                4 => {
                    let g = recon[si];
                    let a = recon[si + 1];
                    rgba[di..di + 4].copy_from_slice(&[g, g, g, a]);
                }
                6 => {
                    rgba[di..di + 4].copy_from_slice(&recon[si..si + 4]);
                }
                _ => {}
            }
        }
    }

    Ok(DecodedPng { width, height, rgba })
}

fn cloud_density_from_pixel(r: u8, g: u8, b: u8, style: SatStyle) -> u8 {
    match style {
        SatStyle::GrayIr => ((r as u16 * 77 + g as u16 * 150 + b as u16 * 29) >> 8) as u8,
        SatStyle::GibsBand13 => {
            let mx = r.max(g).max(b);
            let mn = r.min(g).min(b);
            let chroma = mx - mn;
            // In NASA GIBS ABI/AHI Band 13 Clean IR palette, colored hues denote very cold high cloud tops
            if chroma > 22 {
                225u8.max(mx)
            } else {
                ((r as u16 + g as u16 + b as u16) / 3) as u8
            }
        }
    }
}

fn quantize_cloud_2b(density: u8) -> u8 {
    if density <= 105 {
        0 // clear sky
    } else if density <= 145 {
        1 // thin cloud
    } else if density <= 185 {
        2 // mid cloud
    } else {
        3 // thick/deep cloud
    }
}

pub fn pack_clouds_2b(grid_sum: &[u32], grid_cnt: &[u16]) -> ([u8; CLOUD_BYTES], [usize; 4], usize) {
    let mut packed = [0u8; CLOUD_BYTES];
    let mut hist = [0usize; 4];
    let mut covered = 0usize;
    for i in 0..(CLOUD_W * CLOUD_H) {
        let q = if grid_cnt[i] > 0 {
            covered += 1;
            let avg = (grid_sum[i] / grid_cnt[i] as u32).min(255) as u8;
            quantize_cloud_2b(avg)
        } else {
            0
        };
        hist[q as usize] += 1;
        packed[i >> 2] |= (q & 3) << ((i & 3) << 1);
    }
    (packed, hist, covered)
}

fn now_epoch_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

pub async fn fetch_and_mosaic_clouds() -> Result<([u8; CLOUD_BYTES], CloudSyncStatus), String> {
    let client = reqwest::Client::builder()
        .timeout(Duration::from_secs(9))
        .user_agent("GP1247AI-Studio/1.1")
        .build()
        .map_err(|e| format!("http client err: {}", e))?;

    let mut handles = Vec::new();
    for s in SAT_SOURCES {
        let cli = client.clone();
        let name = s.name;
        let url = s.url;
        let style = s.style;
        handles.push(tokio::spawn(async move {
            let resp = cli.get(url).send().await.ok()?;
            if !resp.status().is_success() {
                return None;
            }
            if let Some(cl) = resp.content_length() {
                if cl > MAX_SAT_PNG_BYTES as u64 {
                    return None;
                }
            }
            let bytes = resp.bytes().await.ok()?;
            if bytes.len() > MAX_SAT_PNG_BYTES {
                return None;
            }
            let png = decode_png_rgba(&bytes).ok()?;
            Some((name, style, png))
        }));
    }

    let mut grid_sum = vec![0u32; CLOUD_W * CLOUD_H];
    let mut grid_cnt = vec![0u16; CLOUD_W * CLOUD_H];
    let mut active_sources = Vec::new();

    for h in handles {
        if let Ok(Some((name, style, png))) = h.await {
            let mut used = 0usize;
            for y in 0..CLOUD_H {
                let sy = (y * png.height) / CLOUD_H;
                for x in 0..CLOUD_W {
                    let sx = (x * png.width) / CLOUD_W;
                    let pi = (sy * png.width + sx) * 4;
                    let a = png.rgba[pi + 3];
                    if a >= 128 {
                        let d = cloud_density_from_pixel(png.rgba[pi], png.rgba[pi + 1], png.rgba[pi + 2], style);
                        let di = y * CLOUD_W + x;
                        grid_sum[di] += d as u32;
                        grid_cnt[di] += 1;
                        used += 1;
                    }
                }
            }
            if used > 500 {
                active_sources.push(name.to_string());
            }
        }
    }

    if active_sources.is_empty() {
        return Err("no live satellite cloud source reachable".into());
    }

    let (packed, hist, covered) = pack_clouds_2b(&grid_sum, &grid_cnt);
    let total = (CLOUD_W * CLOUD_H) as f32;
    let status = CloudSyncStatus {
        ok: true,
        pushed_to_device: false,
        active_sources,
        updated_at_ms: now_epoch_ms(),
        clear_pct: (hist[0] as f32 * 1000.0 / total).round() / 10.0,
        thin_pct: (hist[1] as f32 * 1000.0 / total).round() / 10.0,
        mid_pct: (hist[2] as f32 * 1000.0 / total).round() / 10.0,
        thick_pct: (hist[3] as f32 * 1000.0 / total).round() / 10.0,
        coverage_pct: (covered as f32 * 1000.0 / total).round() / 10.0,
        error: None,
    };
    Ok((packed, status))
}

#[tauri::command]
pub async fn earth_clouds_sync(
    ip: Option<String>,
    state: State<'_, Arc<CloudSyncState>>,
) -> Result<CloudSyncStatus, String> {
    let res = fetch_and_mosaic_clouds().await;
    match res {
        Ok((packed, mut status)) => {
            if let Some(target_ip) = ip.as_deref().map(str::trim).filter(|s| !s.is_empty()) {
                if !crate::wifi_proxy::is_safe_vfd_host(target_ip) {
                    return Err(format!("非法设备地址: {}", target_ip));
                }
                let url = format!("http://{}/api/earth/clouds", target_ip);
                let client = reqwest::Client::builder()
                    .timeout(Duration::from_secs(6))
                    .build()
                    .map_err(|e| format!("push client err: {}", e))?;
                match client
                    .post(&url)
                    .header("Content-Type", "application/octet-stream")
                    .body(packed.to_vec())
                    .send()
                    .await
                {
                    Ok(resp) if resp.status().is_success() => {
                        status.pushed_to_device = true;
                    }
                    Ok(resp) => {
                        status.error = Some(format!("HTTP {}", resp.status().as_u16()));
                    }
                    Err(e) => {
                        status.error = Some(e.to_string());
                    }
                }
            }
            if let Ok(mut guard) = state.last.lock() {
                *guard = status.clone();
            }
            Ok(status)
        }
        Err(err) => {
            let st = CloudSyncStatus {
                ok: false,
                error: Some(err),
                ..CloudSyncStatus::default()
            };
            if let Ok(mut guard) = state.last.lock() {
                *guard = st.clone();
            }
            Ok(st)
        }
    }
}

#[tauri::command]
pub fn earth_clouds_status(state: State<'_, Arc<CloudSyncState>>) -> CloudSyncStatus {
    state.last.lock().map(|g| g.clone()).unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;
    use flate2::write::ZlibEncoder;
    use flate2::Compression;
    use std::io::Write;

    fn make_chunk(ctype: &[u8; 4], data: &[u8]) -> Vec<u8> {
        let mut v = Vec::with_capacity(12 + data.len());
        v.extend_from_slice(&(data.len() as u32).to_be_bytes());
        v.extend_from_slice(ctype);
        v.extend_from_slice(data);
        v.extend_from_slice(&[0, 0, 0, 0]); // CRC unchecked in minimal decoder
        v
    }

    #[test]
    fn test_decode_rgba_png_and_filters() {
        let mut ihdr = Vec::new();
        ihdr.extend_from_slice(&2u32.to_be_bytes());
        ihdr.extend_from_slice(&2u32.to_be_bytes());
        ihdr.extend_from_slice(&[8, 6, 0, 0, 0]);
        // Row 0: filter=0 None; px0=(10,20,30,255), px1=(200,210,220,255)
        // Row 1: filter=2 Up;   delta=(5,5,5,0), (0,0,0,0) -> (15,25,35,255), (200,210,220,255)
        let raw = vec![
            0, 10, 20, 30, 255, 200, 210, 220, 255,
            2, 5, 5, 5, 0, 0, 0, 0, 0,
        ];
        let mut enc = ZlibEncoder::new(Vec::new(), Compression::default());
        enc.write_all(&raw).unwrap();
        let idat = enc.finish().unwrap();

        let mut png = vec![137, 80, 78, 71, 13, 10, 26, 10];
        png.extend_from_slice(&make_chunk(b"IHDR", &ihdr));
        png.extend_from_slice(&make_chunk(b"IDAT", &idat));
        png.extend_from_slice(&make_chunk(b"IEND", &[]));

        let dec = decode_png_rgba(&png).unwrap();
        assert_eq!(dec.width, 2);
        assert_eq!(dec.height, 2);
        assert_eq!(&dec.rgba[0..4], &[10, 20, 30, 255]);
        assert_eq!(&dec.rgba[8..12], &[15, 25, 35, 255]);
    }

    #[test]
    fn test_pack_clouds_2b_parity() {
        let mut sum = vec![0u32; CLOUD_W * CLOUD_H];
        let mut cnt = vec![0u16; CLOUD_W * CLOUD_H];
        sum[0] = 40;  cnt[0] = 1; // q=0
        sum[1] = 125; cnt[1] = 1; // q=1
        sum[2] = 165; cnt[2] = 1; // q=2
        sum[3] = 220; cnt[3] = 1; // q=3
        let (packed, hist, covered) = pack_clouds_2b(&sum, &cnt);
        assert_eq!(packed.len(), 8192);
        assert_eq!(covered, 4);
        assert_eq!(hist[1], 1);
        assert_eq!(hist[2], 1);
        assert_eq!(hist[3], 1);
        // Exact bit layout matching firmware EarthHorizonRenderer::unpack2bRam
        assert_eq!(packed[0] & 3, 0);
        assert_eq!((packed[0] >> 2) & 3, 1);
        assert_eq!((packed[0] >> 4) & 3, 2);
        assert_eq!((packed[0] >> 6) & 3, 3);
    }

    #[test]
    fn test_gibs_band13_color_cloud_mapping() {
        // Warm gray clear surface -> low density
        assert!(cloud_density_from_pixel(60, 60, 60, SatStyle::GibsBand13) <= 105);
        // Cold green convective storm top -> high cloud density
        assert!(cloud_density_from_pixel(35, 206, 26, SatStyle::GibsBand13) >= 186);
        // Grayscale EUMETSAT IR bright cold cloud -> thick
        assert_eq!(quantize_cloud_2b(cloud_density_from_pixel(215, 215, 215, SatStyle::GrayIr)), 3);
    }

    #[test]
    fn test_rejects_zlib_bomb_and_size_mismatch() {
        // Claim 1x1 RGBA (expected = 5 bytes), pack 16 KB of zeros -> must fail cleanly without panic!
        let mut ihdr = Vec::new();
        ihdr.extend_from_slice(&1u32.to_be_bytes());
        ihdr.extend_from_slice(&1u32.to_be_bytes());
        ihdr.extend_from_slice(&[8, 6, 0, 0, 0]);
        let huge = vec![0u8; 16 * 1024];
        let mut enc = ZlibEncoder::new(Vec::new(), Compression::best());
        enc.write_all(&huge).unwrap();
        let idat = enc.finish().unwrap();
        let mut png = vec![137, 80, 78, 71, 13, 10, 26, 10];
        png.extend_from_slice(&make_chunk(b"IHDR", &ihdr));
        png.extend_from_slice(&make_chunk(b"IDAT", &idat));
        png.extend_from_slice(&make_chunk(b"IEND", &[]));
        assert!(decode_png_rgba(&png).is_err());
    }
}
