use reqwest::Client;
use serde::Serialize;
use std::collections::{HashMap, HashSet};
use std::net::{IpAddr, Ipv4Addr, ToSocketAddrs};
use std::process::{Command, Stdio};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::Semaphore;
use tokio::task::JoinSet;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

/// Espressif OUI prefixes (lowercase dash-separated) including this project's S3 board prefix `44-7b-30`.
const ESPRESSIF_OUIS: &[&str] = &[
    "44-7b-30", "24-0a-c4", "30-ae-a4", "34-85-18", "3c-61-05", "40-22-d8", "48-27-e2",
    "68-b6-b3", "70-04-1d", "7c-df-a1", "80-65-99", "84-cc-a8", "94-b9-7e", "98-cd-ac",
    "a0-76-4e", "b4-e6-2d", "c8-f0-9e", "cc-db-a7", "dc-54-75", "dc-da-0c", "e8-db-84",
    "ec-62-60", "ec-da-3b", "f4-12-fa", "fc-b4-67",
];

#[derive(Debug, Clone, Serialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub struct DiscoveredDevice {
    pub ip: String,
    pub host: String,
    pub source: String,
    pub rtt_ms: u64,
    pub ui_theme: Option<i64>,
    pub wifi_ssid: String,
    pub app_name: String,
    pub ap_mode: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ArpEntry {
    pub ip: Ipv4Addr,
    pub mac: String,
    pub is_espressif: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct Candidate {
    ip: Ipv4Addr,
    source: &'static str,
    priority: u8,
}

fn is_valid_lan_ipv4(ip: Ipv4Addr) -> bool {
    let o = ip.octets();
    // Filter unspecified, loopback, broadcast, multicast, link-local
    if o[0] == 0 || o[0] == 127 || o[0] >= 224 || o[3] == 0 || o[3] == 255 {
        return false;
    }
    if o[0] == 169 && o[1] == 254 {
        return false;
    }
    // Accept RFC1918 private LAN segments only
    o[0] == 10 || (o[0] == 192 && o[1] == 168) || (o[0] == 172 && (16..=31).contains(&o[1]))
}

pub fn is_espressif_mac(mac: &str) -> bool {
    let norm = mac.trim().to_lowercase().replace(':', "-");
    ESPRESSIF_OUIS.iter().any(|p| norm.starts_with(p))
}

/// Parses both English ("Interface:") and Chinese ("接口:") Windows `arp -a` output.
/// Returns `(entries, has_hotspot_gateway_192_168_137_1)`.
pub fn parse_arp_output(raw: &str) -> (Vec<ArpEntry>, bool) {
    let mut entries = Vec::new();
    let mut seen = HashSet::new();
    let mut has_hotspot_gw = false;

    for line in raw.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            continue;
        }
        if trimmed.contains("192.168.137.1") {
            has_hotspot_gw = true;
        }
        // Skip header lines ("Interface: ..." / "接口: ...")
        if trimmed.starts_with("Interface:")
            || trimmed.starts_with("接口:")
            || trimmed.contains("---")
        {
            continue;
        }
        let tokens: Vec<&str> = trimmed.split_whitespace().collect();
        if tokens.is_empty() {
            continue;
        }
        let Ok(ip) = tokens[0].parse::<Ipv4Addr>() else {
            continue;
        };
        if !is_valid_lan_ipv4(ip) {
            continue;
        }
        // Skip hotspot gateway itself
        if ip == Ipv4Addr::new(192, 168, 137, 1) {
            has_hotspot_gw = true;
            continue;
        }
        if !seen.insert(ip) {
            continue;
        }
        let mac = tokens
            .get(1)
            .filter(|t| t.contains('-') || t.contains(':'))
            .map(|t| t.to_lowercase().replace(':', "-"))
            .unwrap_or_default();
        if mac == "ff-ff-ff-ff-ff-ff" {
            continue;
        }
        let is_espressif = !mac.is_empty() && is_espressif_mac(&mac);
        entries.push(ArpEntry {
            ip,
            mac,
            is_espressif,
        });
    }

    // Prioritize Espressif MACs and Windows mobile hotspot 192.168.137.x
    entries.sort_by(|a, b| {
        let a_hs = a.ip.octets()[0] == 192 && a.ip.octets()[1] == 168 && a.ip.octets()[2] == 137;
        let b_hs = b.ip.octets()[0] == 192 && b.ip.octets()[1] == 168 && b.ip.octets()[2] == 137;
        b.is_espressif
            .cmp(&a.is_espressif)
            .then_with(|| b_hs.cmp(&a_hs))
            .then_with(|| a.ip.cmp(&b.ip))
    });

    (entries, has_hotspot_gw)
}

fn app_name_from_id(id: i64) -> &'static str {
    match id {
        0 => "时序终端",
        2 => "声学监测",
        3 => "主机遥测",
        4 => "复古视频",
        5 => "专注计时",
        6 => "系统自检",
        7 => "护屏洗屏",
        8 => "每日档案",
        9 => "讯息调度",
        10 => "3D实验室",
        11 => "音乐盒",
        12 => "拨轮游戏",
        _ => "GP1247AI",
    }
}

/// Validates that a `/api/status` JSON payload truly comes from a GP1247AI terminal.
pub fn parse_vfd_status_signature(
    ip: &str,
    source: &str,
    rtt_ms: u64,
    body: &str,
) -> Option<DiscoveredDevice> {
    let v: serde_json::Value = serde_json::from_str(body).ok()?;
    let ui_theme = v.get("uiTheme").and_then(|x| x.as_i64())?;
    let has_fp = v.get("heap").is_some() || v.get("wheelSwap").is_some() || v.get("ahtOk").is_some();
    if !has_fp {
        return None;
    }
    let ssid = v
        .get("ssid")
        .and_then(|x| x.as_str())
        .unwrap_or("")
        .to_string();
    let app_id = v.get("app").and_then(|x| x.as_i64()).unwrap_or(0);
    let ap_mode = v.get("ap").and_then(|x| x.as_bool()).unwrap_or(false) || ip == "192.168.4.1";
    Some(DiscoveredDevice {
        ip: ip.to_string(),
        host: if source == "mdns" {
            "vfd.local".to_string()
        } else {
            ip.to_string()
        },
        source: source.to_string(),
        rtt_ms,
        ui_theme: Some(ui_theme),
        wifi_ssid: ssid,
        app_name: app_name_from_id(app_id).to_string(),
        ap_mode,
    })
}

pub fn merge_and_sort_candidates(
    mdns_ips: &[Ipv4Addr],
    last_ip: Option<Ipv4Addr>,
    arp_entries: &[ArpEntry],
) -> Vec<(Ipv4Addr, &'static str)> {
    let mut map: HashMap<Ipv4Addr, Candidate> = HashMap::new();
    let mut insert = |ip: Ipv4Addr, source: &'static str, priority: u8| {
        if !is_valid_lan_ipv4(ip) {
            return;
        }
        match map.get(&ip) {
            Some(existing) if existing.priority <= priority => {}
            _ => {
                map.insert(ip, Candidate { ip, source, priority });
            }
        }
    };

    for &ip in mdns_ips {
        insert(ip, "mdns", 0);
    }
    if let Some(ip) = last_ip {
        insert(ip, "last", 1);
    }
    for e in arp_entries {
        let is_hs = e.ip.octets()[0] == 192 && e.ip.octets()[1] == 168 && e.ip.octets()[2] == 137;
        let pri = if e.is_espressif {
            2
        } else if is_hs {
            3
        } else {
            5
        };
        insert(e.ip, if e.is_espressif { "arp-esp" } else { "arp" }, pri);
    }
    insert(Ipv4Addr::new(192, 168, 4, 1), "ap", 4);

    let mut list: Vec<Candidate> = map.into_values().collect();
    list.sort_by(|a, b| a.priority.cmp(&b.priority).then_with(|| a.ip.cmp(&b.ip)));
    list.into_iter().map(|c| (c.ip, c.source)).collect()
}

fn read_arp_table() -> (Vec<ArpEntry>, bool) {
    let mut cmd = Command::new("arp");
    cmd.arg("-a")
        .stdout(Stdio::piped())
        .stderr(Stdio::null());
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    let Ok(out) = cmd.output() else {
        return (vec![], false);
    };
    let text = String::from_utf8_lossy(&out.stdout);
    parse_arp_output(&text)
}

async fn resolve_mdns_vfd() -> Vec<Ipv4Addr> {
    let res = tokio::time::timeout(
        Duration::from_millis(650),
        tokio::task::spawn_blocking(|| {
            let mut ips = Vec::new();
            if let Ok(addrs) = ("vfd.local", 80u16).to_socket_addrs() {
                for sa in addrs {
                    if let IpAddr::V4(v4) = sa.ip() {
                        if is_valid_lan_ipv4(v4) {
                            ips.push(v4);
                        }
                    }
                }
            }
            ips
        }),
    )
    .await;
    match res {
        Ok(Ok(v)) => v,
        _ => vec![],
    }
}

async fn probe_one(
    client: Client,
    ip: Ipv4Addr,
    source: &'static str,
    timeout_ms: u64,
) -> Option<DiscoveredDevice> {
    let ip_str = ip.to_string();
    let url = format!("http://{ip_str}/api/status");
    let start = Instant::now();
    let resp = client
        .get(&url)
        .timeout(Duration::from_millis(timeout_ms))
        .send()
        .await
        .ok()?;
    if !resp.status().is_success() {
        return None;
    }
    let body = resp.text().await.ok()?;
    let rtt_ms = start.elapsed().as_millis() as u64;
    parse_vfd_status_signature(&ip_str, source, rtt_ms, &body)
}

async fn run_probe_batch(
    client: &Client,
    targets: Vec<(Ipv4Addr, &'static str)>,
    concurrency: usize,
    timeout_ms: u64,
    stop_on_first: bool,
) -> Vec<DiscoveredDevice> {
    let sem = Arc::new(Semaphore::new(concurrency));
    let mut set = JoinSet::new();
    for (ip, src) in targets {
        let c = client.clone();
        let s = sem.clone();
        set.spawn(async move {
            let _permit = s.acquire_owned().await.ok()?;
            probe_one(c, ip, src, timeout_ms).await
        });
    }
    let mut found = Vec::new();
    while let Some(joined) = set.join_next().await {
        if let Ok(Some(dev)) = joined {
            found.push(dev);
            if stop_on_first {
                set.abort_all();
                break;
            }
        }
    }
    found.sort_by(|a, b| a.rtt_ms.cmp(&b.rtt_ms).then_with(|| a.ip.cmp(&b.ip)));
    found
}

const VIRTUAL_ADAPTER_RE_PARTS: &[&str] = &[
    "vmware", "virtualbox", "vbox", "hyper-v", "vethernet", "wsl", "docker", "tap", "tun",
    "tailscale", "zerotier", "radmin", "hamachi", "loopback", "bluetooth", "npcap", "tunnel",
    "virtual", "teredo", "isatap", "outline", "clash", "wireguard", "wintun", "meta",
];

pub fn is_virtual_adapter_name(name: &str) -> bool {
    let low = name.to_lowercase();
    VIRTUAL_ADAPTER_RE_PARTS.iter().any(|k| low.contains(k))
}

fn is_cgnat_or_special(ip: Ipv4Addr) -> bool {
    let o = ip.octets();
    // 100.64.0.0/10 (Tailscale / CGNAT), 127.x, 169.254.x, 224+
    (o[0] == 100 && (64..=127).contains(&o[1]))
        || o[0] == 127
        || (o[0] == 169 && o[1] == 254)
        || o[0] >= 224
        || o[0] == 0
}

/// Parses EN/ZH Windows `ipconfig` output to collect active physical private /24 prefixes
/// (excludes loopback, link-local, Tailscale/CGNAT 100.64-127.x, and virtual adapters).
pub fn parse_ipconfig_subnets(raw: &str) -> Vec<[u8; 3]> {
    let mut cur_virtual = false;
    let mut prefixes: Vec<[u8; 3]> = Vec::new();
    let mut seen: HashSet<[u8; 3]> = HashSet::new();

    for line in raw.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            continue;
        }
        // Adapter header lines start at column 0 and end with ':' (EN ':' or ZH '：')
        let is_header = !line.starts_with(' ')
            && !line.starts_with('\t')
            && (trimmed.ends_with(':') || trimmed.ends_with('：'));
        if is_header {
            let cur_adapter = trimmed.trim_end_matches(&[':', '：'][..]);
            cur_virtual = is_virtual_adapter_name(cur_adapter);
            continue;
        }
        if cur_virtual {
            continue;
        }
        // Match EN "IPv4 Address" or ZH "IPv4 地址"
        let low = trimmed.to_lowercase();
        if !low.contains("ipv4") {
            continue;
        }
        let Some((_, rhs)) = trimmed.split_once(':').or_else(|| trimmed.split_once('：')) else {
            continue;
        };
        let ip_tok = rhs
            .trim()
            .split(|c: char| !c.is_ascii_digit() && c != '.')
            .find(|s| !s.is_empty())
            .unwrap_or("");
        let Ok(ip) = ip_tok.parse::<Ipv4Addr>() else {
            continue;
        };
        if is_cgnat_or_special(ip) || !is_valid_lan_ipv4(ip) {
            continue;
        }
        let o = ip.octets();
        let pref = [o[0], o[1], o[2]];
        if seen.insert(pref) {
            prefixes.push(pref);
        }
    }

    // Prioritize Windows mobile hotspot 192.168.137.x, then 192.168.x, then 10.x / 172.16-31.x
    prefixes.sort_by_key(|p| {
        if *p == [192, 168, 137] {
            0u8
        } else if p[0] == 192 && p[1] == 168 {
            1u8
        } else if p[0] == 10 {
            2u8
        } else {
            3u8
        }
    });
    prefixes
}

fn read_active_physical_subnets() -> Vec<[u8; 3]> {
    let mut cmd = Command::new("ipconfig");
    cmd.stdout(Stdio::piped()).stderr(Stdio::null());
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    let Ok(out) = cmd.output() else {
        return vec![];
    };
    let text = String::from_utf8_lossy(&out.stdout);
    parse_ipconfig_subnets(&text)
}

#[tauri::command]
pub async fn discover_vfd_devices(last_ip: Option<String>) -> Result<Vec<DiscoveredDevice>, String> {
    let parsed_last = last_ip
        .as_deref()
        .map(|s| s.trim().split(':').next().unwrap_or("").trim())
        .and_then(|s| s.parse::<Ipv4Addr>().ok())
        .filter(|ip| is_valid_lan_ipv4(*ip));

    let client = Client::builder()
        .pool_max_idle_per_host(1)
        .build()
        .map_err(|e| format!("HTTP 客户端初始化失败: {e}"))?;

    // Run Tier 1 (mDNS), Tier 3 (ARP), and active physical subnet enumeration in parallel!
    let (mdns_ips, (arp_entries, has_hotspot_gw), mut subnets) = tokio::join!(
        resolve_mdns_vfd(),
        async {
            tokio::task::spawn_blocking(read_arp_table)
                .await
                .unwrap_or_default()
        },
        async {
            tokio::task::spawn_blocking(read_active_physical_subnets)
                .await
                .unwrap_or_default()
        }
    );

    // Tiers 1 + 2 + 3 concurrent probe (650ms per host)
    let candidates = merge_and_sort_candidates(&mdns_ips, parsed_last, &arp_entries);
    let mut found = run_probe_batch(&client, candidates, 24, 650, false).await;

    // Tier 4: concurrent sweep across ALL active physical private /24 subnets (hotspot + home routers!)
    // (64 concurrency / 350ms timeout; stops on first real GP1247AI match!)
    if found.is_empty() {
        if has_hotspot_gw && !subnets.contains(&[192, 168, 137]) {
            subnets.insert(0, [192, 168, 137]);
        }
        // Cap to top 3 physical /24 subnets so worst-case sweep stays ~1.5s
        subnets.truncate(3);
        let mut sweep = Vec::with_capacity(subnets.len() * 253);
        let mut seen_sweep: HashSet<Ipv4Addr> = HashSet::new();
        for pref in subnets {
            let src = if pref == [192, 168, 137] {
                "hotspot-scan"
            } else {
                "lan-scan"
            };
            for host_octet in 1..=254u8 {
                if pref == [192, 168, 137] && host_octet == 1 {
                    continue;
                }
                let ip = Ipv4Addr::new(pref[0], pref[1], pref[2], host_octet);
                if seen_sweep.insert(ip) {
                    sweep.push((ip, src));
                }
            }
        }
        if !sweep.is_empty() {
            found = run_probe_batch(&client, sweep, 64, 350, true).await;
        }
    }

    // Deduplicate by IP while keeping lowest RTT
    let mut dedup: HashMap<String, DiscoveredDevice> = HashMap::new();
    for d in found {
        match dedup.get(&d.ip) {
            Some(old) if old.rtt_ms <= d.rtt_ms => {}
            _ => {
                dedup.insert(d.ip.clone(), d);
            }
        }
    }
    let mut out: Vec<DiscoveredDevice> = dedup.into_values().collect();
    out.sort_by(|a, b| a.rtt_ms.cmp(&b.rtt_ms).then_with(|| a.ip.cmp(&b.ip)));
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_en_and_zh_arp_output_and_filters_invalid() {
        let sample = "\
Interface: 192.168.137.1 --- 0xc
  Internet Address      Physical Address      Type
  192.168.137.97        44-7b-30-f6-d5-98     dynamic
  192.168.137.255       ff-ff-ff-ff-ff-ff     static
  224.0.0.22            01-00-5e-00-00-16     static
  169.254.12.34         aa-bb-cc-dd-ee-ff     dynamic
接口: 192.168.1.10 --- 0x4
  Internet 地址         物理地址              类型
  192.168.1.25          11-22-33-44-55-66     动态
  8.8.8.8               de-ad-be-ef-00-01     dynamic
";
        let (entries, has_hs) = parse_arp_output(sample);
        assert!(has_hs);
        assert_eq!(entries.len(), 2);
        // Espressif MAC on hotspot must be sorted first!
        assert_eq!(entries[0].ip, Ipv4Addr::new(192, 168, 137, 97));
        assert!(entries[0].is_espressif);
        assert_eq!(entries[1].ip, Ipv4Addr::new(192, 168, 1, 25));
        assert!(!entries[1].is_espressif);
    }

    #[test]
    fn validates_gp1247ai_status_signature() {
        let ok_json = r#"{"app":0,"uiTheme":1,"wheelSwap":0,"heap":167600,"ssid":"MyHotspot","ap":false}"#;
        let dev = parse_vfd_status_signature("192.168.137.97", "arp-esp", 14, ok_json).unwrap();
        assert_eq!(dev.ip, "192.168.137.97");
        assert_eq!(dev.ui_theme, Some(1));
        assert_eq!(dev.wifi_ssid, "MyHotspot");
        assert_eq!(dev.app_name, "时序终端");
        assert!(!dev.ap_mode);

        // Reject unrelated devices returning generic JSON
        assert!(parse_vfd_status_signature("192.168.1.1", "arp", 5, r#"{"router":true}"#).is_none());
        assert!(parse_vfd_status_signature("192.168.1.1", "arp", 5, r#"{"uiTheme":1}"#).is_none());
    }

    #[test]
    fn merge_dedups_and_orders_candidates() {
        let mdns = [Ipv4Addr::new(192, 168, 137, 88)];
        let arp = [
            ArpEntry {
                ip: Ipv4Addr::new(192, 168, 137, 88),
                mac: "44-7b-30-f6-d5-98".into(),
                is_espressif: true,
            },
            ArpEntry {
                ip: Ipv4Addr::new(192, 168, 137, 42),
                mac: "11-22-33-44-55-66".into(),
                is_espressif: false,
            },
        ];
        let out = merge_and_sort_candidates(&mdns, Some(Ipv4Addr::new(192, 168, 137, 63)), &arp);
        assert_eq!(out[0], (Ipv4Addr::new(192, 168, 137, 88), "mdns"));
        assert_eq!(out[1], (Ipv4Addr::new(192, 168, 137, 63), "last"));
        assert_eq!(out[2], (Ipv4Addr::new(192, 168, 137, 42), "arp"));
        assert_eq!(out[3], (Ipv4Addr::new(192, 168, 4, 1), "ap"));
        assert_eq!(out.len(), 4);
    }

    #[test]
    fn parses_ipconfig_physical_private_subnets_and_skips_virtual() {
        let sample = "\
Ethernet adapter VMware Network Adapter VMnet8:

   IPv4 Address. . . . . . . . . . . : 192.168.41.1

Unknown adapter Tailscale:

   IPv4 Address. . . . . . . . . . . : 100.90.245.21

Ethernet adapter vEthernet (WSL):

   IPv4 Address. . . . . . . . . . . : 172.29.16.1

无线局域网适配器 WLAN:

   IPv4 地址 . . . . . . . . . . . . : 192.168.31.105(首选)

无线局域网适配器 本地连接* 10:

   IPv4 地址 . . . . . . . . . . . . : 192.168.137.1

以太网适配器 以太网:

   IPv4 地址 . . . . . . . . . . . . : 10.0.0.8
";
        let subs = parse_ipconfig_subnets(sample);
        assert_eq!(subs, vec![[192, 168, 137], [192, 168, 31], [10, 0, 0]]);
    }
}
