use serde::{Deserialize, Serialize};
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
    pub results: Vec<CityItem>,
}

const CHINA_CITIES_FALLBACK: &[(&str, &str, &str, f64, f64, &str)] = &[
    ("上海", "上海市", "上海", 31.2304, 121.4737, "101020100"),
    ("北京", "北京市", "北京", 39.9042, 116.4074, "101010100"),
    ("广州", "广东省", "广州", 23.1291, 113.2644, "101280101"),
    ("深圳", "广东省", "深圳", 22.5431, 114.0579, "101280601"),
    ("杭州", "浙江省", "杭州", 30.2741, 120.1551, "101210101"),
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
    ("香港", "香港", "香港", 22.3193, 114.1694, "101320101"),
    ("台北", "台湾", "台北", 25.0330, 121.5654, "101340101"),
];

pub fn search_offline_fallback(query: &str) -> Vec<CityItem> {
    let q = query.trim();
    let q_low = q.to_lowercase();
    let mut hits: Vec<CityItem> = CHINA_CITIES_FALLBACK
        .iter()
        .filter(|(name, adm1, adm2, _, _, loc_id)| {
            name.contains(q) || adm1.contains(q) || adm2.contains(q) || loc_id.contains(&q_low)
        })
        .take(8)
        .map(|(name, adm1, adm2, lat, lon, loc_id)| CityItem {
            name: (*name).to_string(),
            adm1: (*adm1).to_string(),
            adm2: (*adm2).to_string(),
            country: "中国".to_string(),
            lat: *lat,
            lon: *lon,
            loc_id: (*loc_id).to_string(),
        })
        .collect();
    if hits.is_empty() {
        hits = CHINA_CITIES_FALLBACK
            .iter()
            .take(6)
            .map(|(name, adm1, adm2, lat, lon, loc_id)| CityItem {
                name: (*name).to_string(),
                adm1: (*adm1).to_string(),
                adm2: (*adm2).to_string(),
                country: "中国".to_string(),
                lat: *lat,
                lon: *lon,
                loc_id: (*loc_id).to_string(),
            })
            .collect();
    }
    hits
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
            results: vec![],
        });
    }

    let client = reqwest::Client::builder()
        .timeout(Duration::from_millis(4500))
        .build()
        .ok();

    let host = qw_host.unwrap_or_default().trim().to_string();
    let key = qw_key.unwrap_or_default().trim().to_string();
    let _ = source;

    // 1) QWeather GeoAPI when host + key are provided
    if let (Some(c), false, false) = (&client, host.is_empty(), key.is_empty()) {
        let clean_host = host
            .trim_start_matches("https://")
            .trim_start_matches("http://")
            .split('/')
            .next()
            .unwrap_or("")
            .trim();
        if !clean_host.is_empty() {
            let url = format!(
                "https://{clean_host}/geo/v2/city/lookup?location={}&number=8&lang=zh",
                pct_encode(query)
            );
            if let Ok(resp) = c.get(&url).header("X-QW-Api-Key", &key).send().await {
                if resp.status().is_success() {
                    if let Ok(j) = resp.json::<serde_json::Value>().await {
                        if j.get("code").and_then(|v| v.as_str()) == Some("200") {
                            if let Some(arr) = j.get("location").and_then(|v| v.as_array()) {
                                let results: Vec<CityItem> = arr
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
                                    .collect();
                                return Ok(CitySearchResult {
                                    ok: true,
                                    source: "qweather".to_string(),
                                    results,
                                });
                            }
                        }
                    }
                }
            }
        }
    }

    // 2) Open-Meteo Geocoding API (keyless)
    if let Some(c) = &client {
        let url = format!(
            "https://geocoding-api.open-meteo.com/v1/search?name={}&count=8&language=zh&format=json",
            pct_encode(query)
        );
        if let Ok(resp) = c.get(&url).send().await {
            if resp.status().is_success() {
                if let Ok(j) = resp.json::<serde_json::Value>().await {
                    if let Some(arr) = j.get("results").and_then(|v| v.as_array()) {
                        if !arr.is_empty() {
                            let results: Vec<CityItem> = arr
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
                                .collect();
                            return Ok(CitySearchResult {
                                ok: true,
                                source: "open-meteo".to_string(),
                                results,
                            });
                        }
                    }
                }
            }
        }
    }

    // 3) Offline 42-city fallback
    Ok(CitySearchResult {
        ok: true,
        source: "offline-fallback".to_string(),
        results: search_offline_fallback(query),
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn offline_fallback_has_42_cities_and_finds_matches() {
        assert_eq!(CHINA_CITIES_FALLBACK.len(), 42);
        let hits = search_offline_fallback("上海");
        assert!(!hits.is_empty());
        assert_eq!(hits[0].name, "上海");
        assert_eq!(hits[0].loc_id, "101020100");
        let by_id = search_offline_fallback("101210101");
        assert_eq!(by_id[0].name, "杭州");
    }
}
