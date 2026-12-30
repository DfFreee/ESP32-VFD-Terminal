use base64::Engine;
use reqwest::multipart::{Form, Part};
use serde::Serialize;
use std::time::Duration;

/// Strict allow-list matching Studio's Vite proxy `SAFE_HOST_RE`:
/// localhost, 127.x, 10.x, 192.168.x, 172.16..31.x, or mDNS *.local (optional :port).
pub fn is_safe_vfd_host(raw: &str) -> bool {
    let s = raw.trim();
    if s.is_empty() || s.contains('/') || s.contains('@') || s.contains('?') || s.contains('#') {
        return false;
    }
    let (host, port_opt) = match s.rsplit_once(':') {
        Some((h, p)) => (h, Some(p)),
        None => (s, None),
    };
    if let Some(p) = port_opt {
        if p.is_empty() || !p.bytes().all(|b| b.is_ascii_digit()) {
            return false;
        }
        let Ok(n) = p.parse::<u16>() else {
            return false;
        };
        if n == 0 {
            return false;
        }
    }
    if host.eq_ignore_ascii_case("localhost") {
        return true;
    }
    if let Some(prefix) = host.strip_suffix(".local") {
        return !prefix.is_empty()
            && prefix
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'-');
    }
    let parts: Vec<&str> = host.split('.').collect();
    if parts.len() != 4 {
        return false;
    }
    let mut octs = [0u8; 4];
    for (i, part) in parts.iter().enumerate() {
        if part.is_empty() || !part.bytes().all(|b| b.is_ascii_digit()) {
            return false;
        }
        let Ok(v) = part.parse::<u8>() else {
            return false;
        };
        octs[i] = v;
    }
    match octs {
        [127, _, _, _] => true,
        [10, _, _, _] => true,
        [192, 168, _, _] => true,
        [172, b, _, _] if (16..=31).contains(&b) => true,
        _ => false,
    }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ProxyResponse {
    pub status: u16,
    pub ok: bool,
    pub body: String,
}

#[tauri::command]
pub async fn vfd_http_request(
    target: String,
    path: String,
    method: Option<String>,
    body: Option<String>,
    content_type: Option<String>,
) -> Result<ProxyResponse, String> {
    let clean_target = target
        .trim()
        .trim_start_matches("http://")
        .trim_start_matches("https://")
        .trim_end_matches('/');
    if !is_safe_vfd_host(clean_target) {
        return Err(format!("非法目标主机（仅允许内网 IP / localhost / .local）: {clean_target}"));
    }
    let clean_path = if path.starts_with('/') {
        path
    } else {
        format!("/{path}")
    };
    let url = format!("http://{clean_target}{clean_path}");
    let client = reqwest::Client::builder()
        .timeout(Duration::from_secs(10))
        .build()
        .map_err(|e| format!("HTTP 客户端初始化失败: {e}"))?;

    let verb = method.unwrap_or_else(|| "GET".to_string()).to_uppercase();
    let mut req = match verb.as_str() {
        "POST" => client.post(&url),
        "PUT" => client.put(&url),
        "DELETE" => client.delete(&url),
        _ => client.get(&url),
    };
    if let Some(ct) = content_type {
        req = req.header("Content-Type", ct);
    }
    if let Some(b) = body {
        req = req.body(b);
    }
    let res = req
        .send()
        .await
        .map_err(|e| format!("无法连接设备 {clean_target}: {e}"))?;
    let status = res.status().as_u16();
    let ok = res.status().is_success();
    let text = res.text().await.unwrap_or_default();
    Ok(ProxyResponse {
        status,
        ok,
        body: text,
    })
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ScreenFrameResponse {
    pub status: u16,
    pub ok: bool,
    pub seq: Option<u32>,
    pub gray_mode: bool,
    pub bytes_b64: String,
}

#[tauri::command]
pub async fn vfd_http_screen(
    target: String,
    seq: Option<u32>,
) -> Result<ScreenFrameResponse, String> {
    let clean_target = target
        .trim()
        .trim_start_matches("http://")
        .trim_start_matches("https://")
        .trim_end_matches('/');
    if !is_safe_vfd_host(clean_target) {
        return Err(format!("非法目标主机: {clean_target}"));
    }
    let url = match seq {
        Some(s) => format!("http://{clean_target}/api/screen?seq={s}"),
        None => format!("http://{clean_target}/api/screen"),
    };
    let client = reqwest::Client::builder()
        .timeout(Duration::from_secs(3))
        .build()
        .map_err(|e| format!("HTTP 客户端初始化失败: {e}"))?;
    let res = client
        .get(&url)
        .send()
        .await
        .map_err(|e| format!("无法获取屏幕帧 ({clean_target}): {e}"))?;
    let status = res.status().as_u16();
    if status == 204 {
        return Ok(ScreenFrameResponse {
            status: 204,
            ok: true,
            seq,
            gray_mode: true,
            bytes_b64: String::new(),
        });
    }
    let ok = res.status().is_success();
    let hdr_seq = res
        .headers()
        .get("x-frame-seq")
        .and_then(|v| v.to_str().ok())
        .and_then(|s| s.parse::<u32>().ok());
    let hdr_gray = res
        .headers()
        .get("x-gray-mode")
        .and_then(|v| v.to_str().ok())
        .map(|s| s.trim() == "1");
    let raw = res.bytes().await.unwrap_or_default();
    let gray_mode = hdr_gray.unwrap_or(raw.len() >= 4048);
    let bytes_b64 = base64::engine::general_purpose::STANDARD.encode(&raw);
    Ok(ScreenFrameResponse {
        status,
        ok,
        seq: hdr_seq,
        gray_mode,
        bytes_b64,
    })
}

#[tauri::command]
pub async fn vfd_upload_file(
    target: String,
    path: String,
    field_name: String,
    file_name: String,
    bytes_b64: String,
) -> Result<ProxyResponse, String> {
    let clean_target = target
        .trim()
        .trim_start_matches("http://")
        .trim_start_matches("https://")
        .trim_end_matches('/');
    if !is_safe_vfd_host(clean_target) {
        return Err(format!("非法目标主机: {clean_target}"));
    }
    let raw = base64::engine::general_purpose::STANDARD
        .decode(bytes_b64.as_bytes())
        .map_err(|e| format!("文件编码解析失败: {e}"))?;
    let clean_path = if path.starts_with('/') {
        path
    } else {
        format!("/{path}")
    };
    let url = format!("http://{clean_target}{clean_path}");
    let part = Part::bytes(raw).file_name(file_name);
    let form = Form::new().part(field_name, part);

    let client = reqwest::Client::builder()
        .timeout(Duration::from_secs(120))
        .build()
        .map_err(|e| format!("HTTP 客户端初始化失败: {e}"))?;
    let res = client
        .post(&url)
        .multipart(form)
        .send()
        .await
        .map_err(|e| format!("上传失败 ({clean_target}): {e}"))?;
    let status = res.status().as_u16();
    let ok = res.status().is_success();
    let text = res.text().await.unwrap_or_default();
    Ok(ProxyResponse {
        status,
        ok,
        body: text,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ssrf_allowlist_checks() {
        assert!(is_safe_vfd_host("192.168.137.63"));
        assert!(is_safe_vfd_host("192.168.4.1:80"));
        assert!(is_safe_vfd_host("10.0.0.12"));
        assert!(is_safe_vfd_host("172.16.5.4"));
        assert!(is_safe_vfd_host("172.31.255.1"));
        assert!(is_safe_vfd_host("127.0.0.1:8080"));
        assert!(is_safe_vfd_host("localhost"));
        assert!(is_safe_vfd_host("vfd.local"));
        assert!(is_safe_vfd_host("gp1247-01.local:80"));

        // Blocked targets
        assert!(!is_safe_vfd_host("8.8.8.8"));
        assert!(!is_safe_vfd_host("172.32.0.1"));
        assert!(!is_safe_vfd_host("evil.com"));
        assert!(!is_safe_vfd_host("192.168.1.1@evil.com"));
        assert!(!is_safe_vfd_host("192.168.1.1/api"));
        assert!(!is_safe_vfd_host("169.254.169.254"));
        assert!(!is_safe_vfd_host(""));
    }
}
