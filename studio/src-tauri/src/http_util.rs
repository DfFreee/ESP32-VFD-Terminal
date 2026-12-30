use reqwest::Client;
use std::path::PathBuf;
use std::sync::OnceLock;
use std::time::Duration;

#[cfg(windows)]
pub const CREATE_NO_WINDOW: u32 = 0x0800_0000;

pub const STUDIO_USER_AGENT: &str = concat!("GP1247AI-Studio/", env!("CARGO_PKG_VERSION"));

/// Shared async HTTP client pool (no default timeout; callers set per-request `.timeout(...)`).
pub fn shared_http_client() -> &'static Client {
    static CLIENT: OnceLock<Client> = OnceLock::new();
    CLIENT.get_or_init(|| {
        Client::builder()
            .pool_max_idle_per_host(6)
            .user_agent(STUDIO_USER_AGENT)
            .connect_timeout(Duration::from_secs(6))
            .build()
            .unwrap_or_else(|_| Client::new())
    })
}

/// Normalize a raw host string (strip http(s):// prefix and trailing slashes).
pub fn normalize_vfd_host(raw: &str) -> String {
    raw.trim()
        .trim_start_matches("http://")
        .trim_start_matches("https://")
        .trim_end_matches('/')
        .to_string()
}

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

/// RFC 3986 percent-encoding for UTF-8 query parameter values.
pub fn pct_encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len() * 2);
    for b in s.as_bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(*b as char);
        } else {
            out.push('%');
            out.push_str(&format!("{b:02X}"));
        }
    }
    out
}

/// Shared AppData config directory fallback (`%LOCALAPPDATA%\GP1247AI_Studio`).
pub fn resolve_app_config_dir(fallback_subdir: &str) -> PathBuf {
    let base = std::env::var_os("LOCALAPPDATA")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."));
    base.join("GP1247AI_Studio").join(fallback_subdir)
}
