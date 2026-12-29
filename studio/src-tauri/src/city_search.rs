use flate2::read::GzDecoder;
use serde::{Deserialize, Serialize};
use std::io::Read;
use std::time::Duration;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CityItem {
    pub name: String,
    pub adm1: String,
    pub adm2: String,
    pub country: String,
    pub lat: f64,
    pub lon: f64,
    pub loc_id: String,
}

#[derive(Debug, Clone, Serialize)]
pub struct CitySearchResult {
    pub ok: bool,
    pub source: String,
    pub error: Option<String>,
    pub query_used: Option<String>,
    pub results: Vec<CityItem>,
}

/// Split Chinese compound queries such as:
/// - "山东省枣庄市市中区" -> (prov="山东省", adm="枣庄", loc="市中区")
/// - "枣庄市市中区"       -> (prov="",      adm="枣庄", loc="市中区")
/// - "杭州市西湖区"       -> (prov="",      adm="杭州", loc="西湖区")
/// - "北京"               -> (prov="",      adm="",     loc="北京")
pub fn split_cn_city_query(raw: &str) -> (String, String, String) {
    let mut s = raw.trim().replace('　', " ").replace(',', " ").replace('，', " ");
    // Collapse whitespace
    s = s.split_whitespace().collect::<Vec<_>>().join("");
    let mut prov = String::new();
    for suffix in ["省", "自治区", "特别行政区"] {
        if let Some(idx) = s.find(suffix) {
            let end = idx + suffix.len();
            if idx > 0 && end < s.len() {
                prov = s[..end].to_string();
                s = s[end..].to_string();
                break;
            }
        }
    }
    let mut adm = String::new();
    let mut loc = s.clone();
    if let Some(idx) = s.find('市') {
        let end = idx + '市'.len_utf8();
        if idx > 0 && end < s.len() {
            adm = s[..idx].to_string();
            loc = s[end..].to_string();
        }
    } else if let Some(idx) = s.find('盟') {
        let end = idx + '盟'.len_utf8();
        if idx > 0 && end < s.len() {
            adm = s[..idx].to_string();
            loc = s[end..].to_string();
        }
    } else if let Some(idx) = s.find("地区") {
        let end = idx + "地区".len();
        if idx > 0 && end < s.len() {
            adm = s[..idx].to_string();
            loc = s[end..].to_string();
        }
    }
    // Strip trailing "市" only when it's a pure city like "枣庄市" (no district suffix)
    if adm.is_empty() && loc.ends_with('市') && loc.chars().count() > 2 {
        loc = loc.trim_end_matches('市').to_string();
    }
    (prov, adm, loc)
}

const CHINA_CITIES_FALLBACK: &[(&str, &str, &str, f64, f64, &str)] = &[
    ("上海", "上海市", "上海", 31.2304, 121.4737, "101020100"),
    ("北京", "北京市", "北京", 39.9042, 116.4074, "101010100"),
    ("广州", "广东省", "广州", 23.1291, 113.2644, "101280101"),
    ("深圳", "广东省", "深圳", 22.5431, 114.0579, "101280601"),
    ("杭州", "浙江省", "杭州", 30.2741, 120.1551, "101210101"),
    ("西湖区", "浙江省", "杭州", 30.2593, 120.1302, "101210101"),
    ("南京", "江苏省", "南京", 32.0603, 118.7969, "101190101"),
    ("苏州", "江苏省", "苏州", 31.2989, 120.5853, "101190401"),
    ("成都", "四川省", "成都", 30.5728, 104.0668, "101270101"),
    ("重庆", "重庆市", "重庆", 29.5630, 106.5516, "101040100"),
    ("武汉", "湖北省", "武汉", 30.5928, 114.3055, "101200101"),
    ("西安", "陕西省", "西安", 34.3416, 108.9398, "101110101"),
    ("天津", "天津市", "天津", 39.3434, 117.3616, "101030100"),
    ("长沙", "湖南省", "长沙", 28.2282, 112.9388, "101250101"),
    ("郑州", "河南省", "郑州", 34.7466, 113.6253, "101180101"),
    ("青岛", "山东省", "青岛", 36.0671, 120.3826, "101120201"),
    ("济南", "山东省", "济南", 36.6512, 117.1201, "101120101"),
    ("市中区", "山东省", "济南", 36.6512, 117.1201, "101120102"),
    ("枣庄", "山东省", "枣庄", 34.8105, 117.3238, "101121401"),
    ("市中区", "山东省", "枣庄", 34.8632, 117.5562, "101121402"),
    ("薛城区", "山东省", "枣庄", 34.7985, 117.2623, "101121403"),
    ("滕州", "山东省", "枣庄", 35.1079, 117.1666, "101121405"),
    ("厦门", "福建省", "厦门", 24.4798, 118.0894, "101230201"),
    ("福州", "福建省", "福州", 26.0745, 119.2965, "101230101"),
    ("合肥", "安徽省", "合肥", 31.8206, 117.2272, "101220101"),
    ("宁波", "浙江省", "宁波", 29.8683, 121.5440, "101210401"),
    ("无锡", "江苏省", "无锡", 31.4912, 120.3119, "101190201"),
    ("沈阳", "辽宁省", "沈阳", 41.8057, 123.4315, "101070101"),
    ("大连", "辽宁省", "大连", 38.9140, 121.6147, "101070201"),
    ("哈尔滨", "黑龙江省", "哈尔滨", 45.8038, 126.5350, "101050101"),
    ("长春", "吉林省", "长春", 43.8171, 125.3235, "101060101"),
    ("昆明", "云南省", "昆明", 25.0389, 102.7183, "101290101"),
    ("贵阳", "贵州省", "贵阳", 26.6470, 106.6302, "101260101"),
    ("南宁", "广西", "南宁", 22.8170, 108.3665, "101300101"),
    ("海口", "海南省", "海口", 20.0440, 110.1983, "101310101"),
    ("三亚", "海南省", "三亚", 18.2528, 109.5119, "101310201"),
    ("兰州", "甘肃省", "兰州", 36.0611, 103.8343, "101160101"),
    ("太原", "山西省", "太原", 37.8706, 112.5489, "101100101"),
    ("石家庄", "河北省", "石家庄", 38.0428, 114.5149, "101090101"),
    ("南昌", "江西省", "南昌", 28.6820, 115.8579, "101240101"),
    ("珠海", "广东省", "珠海", 22.2710, 113.5767, "101280701"),
    ("东莞", "广东省", "东莞", 23.0207, 113.7518, "101281601"),
    ("佛山", "广东省", "佛山", 23.0215, 113.1214, "101280800"),
    ("乌鲁木齐", "新疆", "乌鲁木齐", 43.8256, 87.6168, "101130101"),
    ("拉萨", "西藏", "拉萨", 29.6500, 91.1000, "101140101"),
    ("呼和浩特", "内蒙古", "呼和浩特", 40.8424, 111.7490, "101080101"),
    ("烟台", "山东省", "烟台", 37.4638, 121.4479, "101120501"),
    ("潍坊", "山东省", "潍坊", 36.7067, 119.1619, "101120601"),
    ("临沂", "山东省", "临沂", 35.1047, 118.3564, "101120901"),
    ("济宁", "山东省", "济宁", 35.4149, 116.5871, "101120701"),
    ("香港", "香港", "香港", 22.3193, 114.1694, "101320101"),
    ("台北", "台湾", "台北", 25.0330, 121.5654, "101340101"),
];

pub fn search_offline_fallback(query: &str) -> Vec<CityItem> {
    let q = query.trim();
    if q.is_empty() {
        return vec![];
    }
    let (prov, adm, loc) = split_cn_city_query(q);
    let q_low = q.to_lowercase();
    let loc_short = loc
        .trim_end_matches('区')
        .trim_end_matches('县')
        .trim_end_matches('市')
        .to_string();

    let mut scored: Vec<(i32, CityItem)> = Vec::new();
    for (name, adm1, adm2, lat, lon, loc_id) in CHINA_CITIES_FALLBACK.iter() {
        let mut score = 0;
        if *loc_id == q_low {
            score = 100;
        } else if !adm.is_empty() && adm2.contains(&adm) && (*name == loc || name.contains(&loc) || (!loc_short.is_empty() && name.contains(&loc_short))) {
            score = 95;
        } else if *name == q || *name == loc {
            score = 90;
        } else if !loc.is_empty() && name.contains(&loc) {
            score = 70;
        } else if !adm.is_empty() && adm2.contains(&adm) {
            score = 50;
        } else if !loc_short.is_empty() && loc_short.chars().count() >= 2 && (name.contains(&loc_short) || adm2.contains(&loc_short)) {
            score = 45;
        } else if name.contains(q) || adm1.contains(q) || adm2.contains(q) {
            score = 30;
        }
        if score > 0 {
            if !prov.is_empty() && adm1.contains(prov.trim_end_matches('省')) {
                score += 10;
            }
            scored.push((
                score,
                CityItem {
                    name: (*name).to_string(),
                    adm1: (*adm1).to_string(),
                    adm2: (*adm2).to_string(),
                    country: "中国".to_string(),
                    lat: *lat,
                    lon: *lon,
                    loc_id: (*loc_id).to_string(),
                },
            ));
        }
    }
    scored.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| a.1.loc_id.cmp(&b.1.loc_id)));
    // #STUDIO-07: NEVER silently return unrelated Beijing/Shanghai/Guangzhou/Shenzhen when nothing matches!
    scored.into_iter().take(8).map(|(_, it)| it).collect()
}

fn pct_encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len() * 3);
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

const MAX_QWEATHER_BYTES: usize = 512 * 1024; // 512 KB cap (prevents gzip bombs)

pub fn decode_maybe_gzip_json(bytes: &[u8]) -> Result<serde_json::Value, String> {
    if bytes.len() > MAX_QWEATHER_BYTES {
        return Err("和风响应体超出 512KB 安全上限".to_string());
    }
    if bytes.starts_with(&[0x1f, 0x8b]) {
        let decoder = GzDecoder::new(bytes);
        let mut out_bytes = Vec::new();
        decoder
            .take((MAX_QWEATHER_BYTES as u64) + 1)
            .read_to_end(&mut out_bytes)
            .map_err(|e| format!("和风 Gzip 解压失败: {e}"))?;
        if out_bytes.len() > MAX_QWEATHER_BYTES {
            return Err("和风 Gzip 解压超出 512KB 安全上限".to_string());
        }
        let out = std::str::from_utf8(&out_bytes)
            .map_err(|e| format!("和风 Gzip UTF-8 解码失败: {e}"))?;
        serde_json::from_str(out).map_err(|e| format!("和风 JSON 解析失败: {e}"))
    } else {
        let txt = std::str::from_utf8(bytes)
            .map_err(|e| format!("和风响应 UTF-8 解码失败: {e}"))?;
        serde_json::from_str(txt).map_err(|e| format!("和风 JSON 解析失败: {e}"))
    }
}

async fn query_qweather(
    client: &reqwest::Client,
    clean_host: &str,
    key: &str,
    loc: &str,
    adm: Option<&str>,
) -> Result<Vec<CityItem>, String> {
    let mut url = format!(
        "https://{clean_host}/geo/v2/city/lookup?location={}&number=8&lang=zh",
        pct_encode(loc)
    );
    if let Some(a) = adm {
        if !a.is_empty() {
            url.push_str("&adm=");
            url.push_str(&pct_encode(a));
        }
    }
    let resp = client
        .get(&url)
        .header("X-QW-Api-Key", key)
        .send()
        .await
        .map_err(|e| format!("和风网络错误: {e}"))?;
    let status = resp.status();
    if !status.is_success() {
        return Err(format!("和风 HTTP {}", status.as_u16()));
    }
    if let Some(cl) = resp.content_length() {
        if cl > MAX_QWEATHER_BYTES as u64 {
            return Err("和风响应体超出 512KB 安全上限".to_string());
        }
    }
    let raw = resp.bytes().await.map_err(|e| format!("和风响应读取失败: {e}"))?;
    if raw.len() > MAX_QWEATHER_BYTES {
        return Err("和风响应体超出 512KB 安全上限".to_string());
    }
    let j: serde_json::Value = decode_maybe_gzip_json(&raw)?;
    let code = j.get("code").and_then(|v| v.as_str()).unwrap_or("");
    if code != "200" {
        return Err(format!("和风返回错误码 {code}"));
    }
    let arr = match j.get("location").and_then(|v| v.as_array()) {
        Some(a) => a,
        None => return Ok(vec![]),
    };
    Ok(arr
        .iter()
        .map(|it| CityItem {
            name: it.get("name").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            adm1: it.get("adm1").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            adm2: it.get("adm2").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            country: it.get("country").and_then(|v| v.as_str()).unwrap_or("中国").to_string(),
            lat: it.get("lat").and_then(|v| v.as_str()).and_then(|s| s.parse().ok()).unwrap_or(0.0),
            lon: it.get("lon").and_then(|v| v.as_str()).and_then(|s| s.parse().ok()).unwrap_or(0.0),
            loc_id: it.get("id").and_then(|v| v.as_str()).unwrap_or("").to_string(),
        })
        .collect())
}

async fn query_open_meteo(
    client: &reqwest::Client,
    name: &str,
) -> Result<Vec<CityItem>, String> {
    let url = format!(
        "https://geocoding-api.open-meteo.com/v1/search?name={}&count=10&language=zh&format=json",
        pct_encode(name)
    );
    let resp = client
        .get(&url)
        .header("Accept-Encoding", "identity")
        .send()
        .await
        .map_err(|e| format!("Open-Meteo 网络错误: {e}"))?;
    if !resp.status().is_success() {
        return Err(format!("Open-Meteo HTTP {}", resp.status().as_u16()));
    }
    let j: serde_json::Value = resp.json().await.map_err(|e| format!("Open-Meteo 解析失败: {e}"))?;
    let arr = match j.get("results").and_then(|v| v.as_array()) {
        Some(a) => a,
        None => return Ok(vec![]),
    };
    Ok(arr
        .iter()
        .map(|it| CityItem {
            name: it.get("name").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            adm1: it.get("admin1").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            adm2: it.get("admin2").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            country: it.get("country").and_then(|v| v.as_str()).unwrap_or("").to_string(),
            lat: it.get("latitude").and_then(|v| v.as_f64()).unwrap_or(0.0),
            lon: it.get("longitude").and_then(|v| v.as_f64()).unwrap_or(0.0),
            loc_id: String::new(),
        })
        .collect())
}

#[tauri::command]
pub async fn city_search(
    q: String,
    source: Option<i32>,
    qw_host: Option<String>,
    qw_key: Option<String>,
) -> Result<CitySearchResult, String> {
    let query = q.trim();
    if query.is_empty() {
        return Ok(CitySearchResult {
            ok: true,
            source: "empty".to_string(),
            error: None,
            query_used: None,
            results: vec![],
        });
    }

    let (prov, adm, loc) = split_cn_city_query(query);
    let client = reqwest::Client::builder()
        .timeout(Duration::from_millis(5500))
        .build()
        .ok();

    let host = qw_host.unwrap_or_default().trim().to_string();
    let key = qw_key.unwrap_or_default().trim().to_string();
    let _ = source;
    let mut last_err: Option<String> = None;

    // 1) QWeather GeoAPI when host + key are provided (compound query aware + identity encoding!)
    if let (Some(c), false, false) = (&client, host.is_empty(), key.is_empty()) {
        let clean_host = host
            .trim_start_matches("https://")
            .trim_start_matches("http://")
            .split('/')
            .next()
            .unwrap_or("")
            .trim();
        if !clean_host.is_empty() {
            let mut candidates: Vec<(String, Option<String>)> = Vec::new();
            if !adm.is_empty() && !loc.is_empty() {
                candidates.push((loc.clone(), Some(adm.clone())));
                let loc_short = loc.trim_end_matches('区').trim_end_matches('县').to_string();
                if loc_short != loc && loc_short.chars().count() >= 2 {
                    candidates.push((loc_short, Some(adm.clone())));
                }
            }
            candidates.push((query.to_string(), None));
            if !adm.is_empty() {
                candidates.push((adm.clone(), None));
            }
            for (c_loc, c_adm) in candidates {
                match query_qweather(c, clean_host, &key, &c_loc, c_adm.as_deref()).await {
                    Ok(res) if !res.is_empty() => {
                        let used = match c_adm {
                            Some(a) => format!("{a} / {c_loc}"),
                            None => c_loc,
                        };
                        return Ok(CitySearchResult {
                            ok: true,
                            source: "qweather".to_string(),
                            error: None,
                            query_used: Some(used),
                            results: res,
                        });
                    }
                    Ok(_) => {}
                    Err(e) => {
                        last_err = Some(e);
                        break; // Auth/network error: don't spam retries, fall back cleanly
                    }
                }
            }
        }
    }

    // 2) Open-Meteo Geocoding API (keyless, compound query aware!)
    if let Some(c) = &client {
        let mut names: Vec<String> = Vec::new();
        if !adm.is_empty() && !loc.is_empty() {
            names.push(loc.clone());
            names.push(adm.clone());
        } else {
            names.push(loc.clone());
        }
        if query != loc && !names.iter().any(|x| x == query) {
            names.push(query.to_string());
        }
        let prov_short = prov.trim_end_matches('省').trim_end_matches("自治区").to_string();
        for name in names {
            match query_open_meteo(c, &name).await {
                Ok(mut res) if !res.is_empty() => {
                    // Prioritize matching adm2 / prov when compound query was given
                    if !adm.is_empty() || !prov_short.is_empty() {
                        res.sort_by_key(|it| {
                            let adm_hit = !adm.is_empty() && (it.adm2.contains(&adm) || it.name.contains(&adm));
                            let prov_hit = !prov_short.is_empty() && it.adm1.contains(&prov_short);
                            (if adm_hit { 0 } else { 1 }, if prov_hit { 0 } else { 1 })
                        });
                    }
                    return Ok(CitySearchResult {
                        ok: true,
                        source: "open-meteo".to_string(),
                        error: last_err,
                        query_used: Some(name),
                        results: res.into_iter().take(8).collect(),
                    });
                }
                Ok(_) => {}
                Err(e) => {
                    if last_err.is_none() {
                        last_err = Some(e);
                    }
                }
            }
        }
    }

    // 3) Offline local dictionary (HONEST match — returns [] when truly not found!)
    let offline = search_offline_fallback(query);
    if !offline.is_empty() {
        return Ok(CitySearchResult {
            ok: true,
            source: "offline-fallback".to_string(),
            error: last_err,
            query_used: Some(query.to_string()),
            results: offline,
        });
    }
    Ok(CitySearchResult {
        ok: false,
        source: "not-found".to_string(),
        error: last_err.or_else(|| Some(format!("未找到「{query}」"))),
        query_used: Some(query.to_string()),
        results: vec![],
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn splits_compound_chinese_city_queries() {
        let (p1, a1, l1) = split_cn_city_query("枣庄市市中区");
        assert_eq!((p1.as_str(), a1.as_str(), l1.as_str()), ("", "枣庄", "市中区"));

        let (p2, a2, l2) = split_cn_city_query("山东省枣庄市市中区");
        assert_eq!((p2.as_str(), a2.as_str(), l2.as_str()), ("山东省", "枣庄", "市中区"));

        let (p3, a3, l3) = split_cn_city_query("杭州市西湖区");
        assert_eq!((p3.as_str(), a3.as_str(), l3.as_str()), ("", "杭州", "西湖区"));

        let (p4, a4, l4) = split_cn_city_query("北京");
        assert_eq!((p4.as_str(), a4.as_str(), l4.as_str()), ("", "", "北京"));

        // Leading "市" (e.g. "市中区") must NOT be cut into "中区"!
        let (p5, a5, l5) = split_cn_city_query("市中区");
        assert_eq!((p5.as_str(), a5.as_str(), l5.as_str()), ("", "", "市中区"));
    }

    #[test]
    fn rejects_gzip_bomb_over_512kb() {
        use flate2::write::GzEncoder;
        use flate2::Compression;
        use std::io::Write;
        let payload = vec![b' '; MAX_QWEATHER_BYTES + 1024];
        let mut enc = GzEncoder::new(Vec::new(), Compression::best());
        enc.write_all(&payload).unwrap();
        let gz = enc.finish().unwrap();
        assert!(gz.len() < 8192);
        assert!(decode_maybe_gzip_json(&gz).is_err());
    }

    #[test]
    fn offline_fallback_finds_zaozhuang_shizhong_and_never_fakes_shanghai() {
        let zz = search_offline_fallback("枣庄市市中区");
        assert!(!zz.is_empty());
        assert_eq!(zz[0].name, "市中区");
        assert_eq!(zz[0].adm2, "枣庄");
        assert_eq!(zz[0].loc_id, "101121402");

        let hz = search_offline_fallback("杭州市西湖区");
        assert!(!hz.is_empty());
        assert_eq!(hz[0].adm2, "杭州");

        let bj = search_offline_fallback("北京");
        assert!(!bj.is_empty());
        assert_eq!(bj[0].name, "北京");

        // Unmatched query must NOT silently return Shanghai/Beijing!
        let miss = search_offline_fallback("根本不存在的火星城XYZ");
        assert!(miss.is_empty());
    }

    #[test]
    fn decodes_real_gzip_qweather_response_and_plain_json() {
        use flate2::write::GzEncoder;
        use flate2::Compression;
        use std::io::Write;

        let sample = r#"{"code":"200","location":[{"name":"市中区","id":"101121402","adm2":"枣庄","adm1":"山东省","country":"中国","lat":"34.8632","lon":"117.5562"}]}"#;
        let mut enc = GzEncoder::new(Vec::new(), Compression::default());
        enc.write_all(sample.as_bytes()).expect("gzip write");
        let gz_bytes = enc.finish().expect("gzip finish");
        assert!(gz_bytes.starts_with(&[0x1f, 0x8b]));

        let parsed_gz = decode_maybe_gzip_json(&gz_bytes).expect("decode gzip json");
        assert_eq!(parsed_gz["code"], "200");
        assert_eq!(parsed_gz["location"][0]["id"], "101121402");
        assert_eq!(parsed_gz["location"][0]["adm2"], "枣庄");

        let parsed_plain = decode_maybe_gzip_json(sample.as_bytes()).expect("decode plain json");
        assert_eq!(parsed_plain["location"][0]["name"], "市中区");
    }
}
