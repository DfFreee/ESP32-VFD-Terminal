#include "net/web_portal_internal.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <sys/time.h>
#include "rom/miniz.h"

using namespace portal_internal;

static int extractJsonFloatArray(const String& body, const char* key, int startPos, float* outArr, int maxCount) {
    int p = body.indexOf(key, startPos);
    if (p < 0) return 0;
    p += strlen(key);
    const int len = static_cast<int>(body.length());
    while (p < len && body[p] != '[') p++;
    if (p >= len) return 0;
    p++; // skip '['
    int count = 0;
    while (p < len && count < maxCount) {
        while (p < len && (body[p] == ' ' || body[p] == ',' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) p++;
        if (p >= len || body[p] == ']') break;
        const char* start = body.c_str() + p;
        char* endPtr = nullptr;
        const float v = strtof(start, &endPtr);
        if (endPtr == start) {
            // P1-7: Preserve array index alignment on null/non-numeric tokens using NAN sentinel
            outArr[count++] = NAN;
            while (p < len && body[p] != ',' && body[p] != ']') p++;
            continue;
        }
        outArr[count++] = isfinite(v) ? v : NAN;
        p = static_cast<int>(endPtr - body.c_str());
    }
    return count;
}

static bool extractJsonFloat(const String& body, const char* key, int startPos, float& outVal) {
    int p = body.indexOf(key, startPos);
    if (p < 0) return false;
    p += strlen(key);
    while (p < static_cast<int>(body.length()) && (body[p] == ' ' || body[p] == ':' || body[p] == '\t')) p++;
    if (p >= static_cast<int>(body.length())) return false;
    const char* start = body.c_str() + p;
    char* endPtr = nullptr;
    const float v = strtof(start, &endPtr);
    if (endPtr == start || !isfinite(v)) return false;
    outVal = v;
    return true;
}

static bool readHttpBounded(HTTPClient& http, String& out, size_t maxBytes) {
    out = "";
    WiFiClient* stream = http.getStreamPtr();
    if (!stream) return false;
    out.reserve(maxBytes < 2048 ? maxBytes : 2048);
    uint8_t buf[256];
    const uint32_t startMs = millis();
    int remaining = http.getSize(); // -1 for chunked/unknown
    while (out.length() < maxBytes && (millis() - startMs) < 4500) {
        const size_t avail = static_cast<size_t>(stream->available());
        if (avail > 0) {
            size_t want = avail;
            if (want > sizeof(buf)) want = sizeof(buf);
            if (out.length() + want > maxBytes) want = maxBytes - out.length();
            const int got = stream->readBytes(buf, want);
            if (got > 0) {
                out.concat(reinterpret_cast<const char*>(buf), static_cast<unsigned int>(got));
                if (remaining > 0) {
                    remaining -= got;
                    if (remaining <= 0) break;
                }
            }
        } else if (!stream->connected()) {
            break;
        } else {
            delay(10);
        }
    }
    return out.length() > 0;
}

static String urlEncodeUtf8(const char* s) {
    String out;
    if (!s) return out;
    static const char HEXC[] = "0123456789ABCDEF";
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        const uint8_t c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += HEXC[(c >> 4) & 0x0F];
            out += HEXC[c & 0x0F];
        }
    }
    return out;
}

static uint8_t ymdToWeekday(int y, int m, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    const int w = (y + y / 4 - y / 100 + y / 400 + t[(m - 1) % 12] + d) % 7;
    return static_cast<uint8_t>((w < 0) ? (w + 7) : w); // 0=Sun..6=Sat
}

static bool extractFirstIsoDate(const String& body, int startPos, uint32_t& outYmd, uint8_t& outWk) {
    int p = body.indexOf("\"time\":", startPos);
    if (p < 0) return false;
    p = body.indexOf('"', p + 7);
    if (p < 0 || p + 11 >= static_cast<int>(body.length())) return false;
    // Expect "YYYY-MM-DD"
    const char* s = body.c_str() + p + 1;
    if (s[4] != '-' || s[7] != '-') return false;
    const int y = atoi(s);
    const int m = atoi(s + 5);
    const int d = atoi(s + 8);
    if (y < 2020 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    outYmd = static_cast<uint32_t>(y * 10000 + m * 100 + d);
    outWk = ymdToWeekday(y, m, d);
    return true;
}

namespace portal_internal {
bool readHttpBytesBounded(HTTPClient& http, uint8_t* dst, size_t maxBytes, size_t& outLen) {
    outLen = 0;
    if (!dst || maxBytes == 0) return false;
    WiFiClient* stream = http.getStreamPtr();
    if (!stream) return false;
    const uint32_t startMs = millis();
    int remaining = http.getSize(); // -1 for unknown/HTTP1.0 EOF
    while (outLen < maxBytes && (millis() - startMs) < 5000) {
        const size_t avail = static_cast<size_t>(stream->available());
        if (avail > 0) {
            size_t want = avail;
            if (want > 512) want = 512;
            if (outLen + want > maxBytes) want = maxBytes - outLen;
            const int got = stream->readBytes(dst + outLen, want);
            if (got > 0) {
                outLen += static_cast<size_t>(got);
                if (remaining > 0) {
                    remaining -= got;
                    if (remaining <= 0) break;
                }
            }
        } else if (!stream->connected()) {
            break;
        } else {
            delay(10);
        }
    }
    return outLen > 0;
}

// FW-11: QWeather sometimes sends RFC 1952 GZIP even with Accept-Encoding: identity.
// Decode with the ESP32-S3 ROM tinfl (no external library, 0 Flash bloat); plaintext passes through.
bool decodeHttpBody(const uint8_t* raw, size_t rawLen, String& outJson, size_t maxOut) {
    outJson = "";
    if (!raw || rawLen == 0) return false;
    if (rawLen >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) {
        // FW-13 P2: strict GZIP detection: magic alone commits to GZIP; short/bad CM rejected
        if (rawLen < 18 || raw[2] != 0x08) return false;
        size_t pos = 10; // fixed RFC 1952 header: ID1 ID2 CM FLG MTIME(4) XFL OS
        const uint8_t flg = raw[3];
        const size_t tail = 8; // CRC32 + ISIZE trailer
        if (rawLen < pos + tail + 1) return false;
        const size_t limit = rawLen - tail; // exclusive end of DEFLATE payload / header fields
        if (flg & 0x04u) { // FEXTRA
            if (pos + 2 > limit) return false;
            const uint16_t xlen = static_cast<uint16_t>(raw[pos] | (raw[pos + 1] << 8));
            pos += 2;
            if (pos + xlen > limit) return false;
            pos += xlen;
        }
        if (flg & 0x08u) { // FNAME (zero-terminated)
            while (pos < limit && raw[pos] != 0x00) pos++;
            if (pos >= limit) return false;
            pos++;
        }
        if (flg & 0x10u) { // FCOMMENT (zero-terminated)
            while (pos < limit && raw[pos] != 0x00) pos++;
            if (pos >= limit) return false;
            pos++;
        }
        if (flg & 0x02u) { // FHCRC (2 bytes)
            if (pos + 2 > limit) return false;
            pos += 2;
        }
        if (pos >= limit || maxOut == 0) return false;
        const size_t defLen = limit - pos;
        uint8_t* outBuf = static_cast<uint8_t*>(malloc(maxOut));
        if (!outBuf) return false;
        const size_t outLen = tinfl_decompress_mem_to_mem(
            outBuf, maxOut, raw + pos, defLen, 0);
        if (outLen == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || outLen == 0 || outLen > maxOut) {
            free(outBuf);
            return false;
        }
        outJson.reserve(static_cast<unsigned int>(outLen) + 1);
        outJson.concat(reinterpret_cast<const char*>(outBuf), static_cast<unsigned int>(outLen));
        free(outBuf); // release immediately after copying
        if (outJson.length() != outLen) return false; // FW-13 P2: verify decompressed length exactly
        return true;
    }
    if (rawLen > maxOut) return false;
    outJson.reserve(rawLen + 1);
    outJson.concat(reinterpret_cast<const char*>(raw), static_cast<unsigned int>(rawLen));
    return true;
}

// V3.8.31 #2: strict QWeather host sanitizer.
//   - only [A-Za-z0-9.-] is accepted (a port ':' is rejected, so the WebUI cannot
//     turn the weather fetch into an arbitrary intranet port scanner);
//   - a non-empty host must end with an official QWeather domain suffix
//     (case-insensitive), so the locally stored API key can never be shipped to
//     a third-party host.
bool endsWithIgnoreCase(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    const size_t ls = strlen(s);
    const size_t lf = strlen(suffix);
    if (lf == 0 || ls < lf) return false;
    for (size_t i = 0; i < lf; ++i) {
        char a = s[ls - lf + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}
} // namespace portal_internal

static uint8_t qweatherIconToWmo(int icon) {
    switch (icon) {
        case 100: case 150: return 0; // 晴
        case 102: case 152: return 1; // 少云
        case 101: case 103: case 151: case 153: return 2; // 多云
        case 104: return 3; // 阴
        case 309: return 51; // 毛毛雨/细雨
        case 313: return 66; // 冻雨
        case 305: case 314: return 61; // 小雨
        case 306: case 315: case 399: return 63; // 中雨
        case 307: case 316: return 65; // 大雨
        case 300: case 350: return 80; // 阵雨
        case 301: case 351: return 81; // 强阵雨
        case 310: case 311: case 312: case 317: case 318: return 82; // 暴雨/大暴雨/特大暴雨 -> 4雨点强暴雨图标
        case 302: case 303: return 95; // 雷阵雨
        case 304: return 96; // 雷阵雨伴冰雹
        case 400: case 408: return 71; // 小雪
        case 401: case 409: case 499: return 73; // 中雪
        case 402: case 403: case 410: return 75; // 大雪/暴雪
        case 404: case 405: case 406: return 68; // 雨夹雪 / 雨雪天气 / 阵雨夹雪
        case 407: case 456: case 457: return 85; // 阵雪
        default:
            if (icon >= 500 && icon <= 515) return 45; // 雾/霾/沙尘
            return 2;
    }
}

static bool qweatherIconIsNight(int icon, int fallbackHour) {
    if ((icon >= 150 && icon <= 153) || icon == 350 || icon == 351 || icon == 456 || icon == 457) return true;
    if (icon >= 100 && icon <= 103) return false;
    if (fallbackHour >= 0 && fallbackHour <= 23) return (fallbackHour < 6 || fallbackHour >= 19);
    return false;
}

static bool extractJsonStringRange(const String& body, const char* key, int startPos, int endPos, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    int p = body.indexOf(key, startPos);
    if (p < 0 || p >= endPos) return false;
    p += strlen(key);
    while (p < endPos && (body[p] == ' ' || body[p] == ':' || body[p] == '\t')) p++;
    if (p >= endPos || body[p] != '"') return false;
    p++;
    size_t n = 0;
    while (p < endPos && body[p] != '"') {
        if (body[p] == '\\' && (p + 1) < endPos) {
            p++;
        }
        if (n + 1 < outCap) outBuf[n++] = body[p];
        p++;
    }
    outBuf[n] = '\0';
    return true;
}

static bool extractJsonNumFlexRange(const String& body, const char* key, int startPos, int endPos, float& outVal) {
    int p = body.indexOf(key, startPos);
    if (p < 0 || p >= endPos) return false;
    p += strlen(key);
    while (p < endPos && (body[p] == ' ' || body[p] == ':' || body[p] == '\t' || body[p] == '"')) p++;
    if (p >= endPos) return false;
    const char* start = body.c_str() + p;
    char* endPtr = nullptr;
    const float v = strtof(start, &endPtr);
    if (endPtr == start || !isfinite(v)) return false;
    outVal = v;
    return true;
}

static bool hasNonAsciiUtf8(const char* s) {
    if (!s) return false;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        if (*p >= 0x80u) return true;
    }
    return false;
}

static bool endsWithUtf8(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    const size_t sl = strlen(s), xl = strlen(suffix);
    return (sl >= xl) && (memcmp(s + sl - xl, suffix, xl) == 0);
}

// V3.8.28: Split Chinese "XX市YY区/县" (e.g. "杭州市西湖区" / "北京市海淀区") into adm="XX市" + loc="YY区"
static bool splitCnCityDistrict(const char* input, char* outAdm, size_t admCap, char* outLoc, size_t locCap) {
    if (!input || !outAdm || !outLoc || admCap < 4 || locCap < 4) return false;
    outAdm[0] = '\0';
    outLoc[0] = '\0';
    static const char* const SHI = "市";
    static const char* const SHENG = "省";
    const size_t shiLen = strlen(SHI);
    const char* shi = strstr(input, SHI);
    if (!shi) return false;
    const char* admStart = input;
    const char* sheng = strstr(input, SHENG);
    if (sheng && sheng < shi) {
        admStart = sheng + strlen(SHENG);
    }
    const char* afterShi = shi + shiLen;
    while (*afterShi == ' ' || *afterShi == '\t') afterShi++;
    if (*afterShi == '\0') return false;
    const size_t admLen = static_cast<size_t>((shi + shiLen) - admStart);
    if (admLen <= shiLen || admLen >= admCap) return false;
    memcpy(outAdm, admStart, admLen);
    outAdm[admLen] = '\0';
    strncpy(outLoc, afterShi, locCap - 1);
    outLoc[locCap - 1] = '\0';
    return (outAdm[0] != '\0' && outLoc[0] != '\0');
}


// V3.8.31: Parse RFC 7231 / RFC 1123 HTTP "Date" header (e.g. "Sat, 12 Dec 2026 09:46:18 GMT")
// into UTC Unix epoch seconds without strptime/locale dependencies.
static bool parseHttpDateToUtc(const char* s, uint32_t& outEpoch) {
    if (!s || !s[0]) return false;
    const char* p = strchr(s, ',');
    p = p ? (p + 1) : s;
    while (*p == ' ' || *p == '\t') p++;
    int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
    char monStr[4]{};
    if (sscanf(p, "%d %3s %d %d:%d:%d", &day, monStr, &year, &hh, &mm, &ss) != 6) return false;
    if (year < 2024 || year > 2099 || day < 1 || day > 31 ||
        hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59) return false;
    static const char* const MONS[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    int mon = 0;
    for (int i = 0; i < 12; ++i) {
        if (strncasecmp(monStr, MONS[i], 3) == 0) { mon = i + 1; break; }
    }
    if (mon == 0) return false;
    const int64_t days = static_cast<int64_t>(civilToDays(year, mon, day));
    const int64_t ep = days * 86400LL + static_cast<int64_t>(hh) * 3600LL +
                       static_cast<int64_t>(mm) * 60LL + static_cast<int64_t>(ss);
    if (ep < 1704067200LL || ep > 4102444800LL) return false;
    outEpoch = static_cast<uint32_t>(ep);
    return true;
}

static int fetchQweatherJson(WiFiClientSecure& tls, const char* host, const char* key,
                             const String& path, String& outJson, char* qwCodeOut, size_t qwCodeCap,
                             uint32_t* outDateEpoch = nullptr, uint32_t* outDateRxMs = nullptr) {
    outJson = "";
    if (qwCodeOut && qwCodeCap > 0) qwCodeOut[0] = '\0';
    if (!host || !host[0] || !key || !key[0]) return -1;
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(5000);
    http.setReuse(false);
    const String url = String("https://") + host + path;
    if (!http.begin(tls, url)) return -2;
    if (outDateEpoch && outDateRxMs) {
        const char* hdrs[] = {"Date"};
        http.collectHeaders(hdrs, 1);
    }
    http.addHeader("X-QW-Api-Key", key);
    http.addHeader("Accept-Encoding", "identity");
    const int status = http.GET();
    if (status > 0 && outDateEpoch && outDateRxMs) {
        const uint32_t rxMs = millis();
        const String dHdr = http.header("Date");
        uint32_t ep = 0;
        if (dHdr.length() >= 20 && parseHttpDateToUtc(dHdr.c_str(), ep)) {
            *outDateEpoch = ep;
            *outDateRxMs = rxMs;
        }
    }
    if (status == 200) {
        static constexpr size_t RAW_CAP = 12288;
        uint8_t* raw = static_cast<uint8_t*>(malloc(RAW_CAP));
        size_t rawLen = 0;
        const bool okRead = raw && readHttpBytesBounded(http, raw, RAW_CAP, rawLen);
        http.end();
        tls.stop();
        const bool okInf = okRead && decodeHttpBody(raw, rawLen, outJson, 28672);
        if (raw) free(raw);
        if (!okInf) return -3;
        if (qwCodeOut && qwCodeCap > 0) {
            extractJsonStringRange(outJson, "\"code\"", 0, min<int>(outJson.length(), 120), qwCodeOut, qwCodeCap);
        }
        return 200;
    }
    http.end();
    tls.stop();
    return status;
}

static bool parseIsoYmdStr(const char* s, uint32_t& outYmd, uint8_t& outWk, int* outHour = nullptr) {
    if (!s || strlen(s) < 10 || s[4] != '-' || s[7] != '-') return false;
    const int y = atoi(s);
    const int m = atoi(s + 5);
    const int d = atoi(s + 8);
    if (y < 2020 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    outYmd = static_cast<uint32_t>(y * 10000 + m * 100 + d);
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int yy = y;
    if (m < 3) yy -= 1;
    const int w = (yy + yy / 4 - yy / 100 + yy / 400 + t[(m - 1) % 12] + d) % 7;
    outWk = static_cast<uint8_t>((w < 0) ? (w + 7) : w);
    if (outHour) {
        *outHour = (strlen(s) >= 13 && (s[10] == 'T' || s[10] == ' ')) ? atoi(s + 11) : -1;
    }
    return true;
}

static bool openMeteoGeocodeQuery(WiFiClient& client, const char* queryName, bool preferCn,
                                  float& outLat, float& outLon, float& outBestPop) {
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(5000);
    http.setReuse(false);
    const String geoUrl = String("http://geocoding-api.open-meteo.com/v1/search?count=6&language=zh&name=") + urlEncodeUtf8(queryName);
    if (!http.begin(client, geoUrl)) return false;
    const int code = http.GET();
    String body;
    const bool ok = (code == 200) && readHttpBounded(http, body, 8192);
    http.end();
    client.stop();
    if (!ok) return false;

    const int resIdx = body.indexOf("\"results\":[");
    if (resIdx < 0) return false;
    int pos = resIdx + 11;
    const int len = static_cast<int>(body.length());
    bool found = false;
    double bestScore = -1.0;
    outBestPop = 0.0f;

    while (pos < len) {
        const int objS = body.indexOf('{', pos);
        if (objS < 0) break;
        const int objE = body.indexOf('}', objS + 1);
        if (objE < 0) break;
        float gLat = 0.0f, gLon = 0.0f, pop = 0.0f;
        char cc[8]{};
        if (extractJsonNumFlexRange(body, "\"latitude\"", objS, objE, gLat) &&
            extractJsonNumFlexRange(body, "\"longitude\"", objS, objE, gLon) &&
            gLat >= -90.0f && gLat <= 90.0f && gLon >= -180.0f && gLon <= 180.0f) {
            extractJsonNumFlexRange(body, "\"population\"", objS, objE, pop);
            if (!isfinite(pop) || pop < 0.0f) pop = 0.0f;
            extractJsonStringRange(body, "\"country_code\"", objS, objE, cc, sizeof(cc));
            double sc = static_cast<double>(pop);
            if (preferCn && strcmp(cc, "CN") == 0) sc += 50000.0;
            if (!found || sc > bestScore) {
                bestScore = sc;
                outLat = gLat;
                outLon = gLon;
                outBestPop = pop;
                found = true;
            }
        }
        pos = objE + 1;
    }
    return found;
}

static bool openMeteoGeocodeBest(WiFiClient& client, const char* cityName, float& outLat, float& outLon) {
    const bool isCn = hasNonAsciiUtf8(cityName);
    float lat1 = 0.0f, lon1 = 0.0f, pop1 = 0.0f;
    const bool ok1 = openMeteoGeocodeQuery(client, cityName, isCn, lat1, lon1, pop1);
    // Fix Chinese city matching (e.g. bare city name hits tiny village pop=0, whereas "XX市" hits the real city!)
    if (isCn && (!ok1 || pop1 < 1000.0f) &&
        !endsWithUtf8(cityName, "市") && !endsWithUtf8(cityName, "区") && !endsWithUtf8(cityName, "县")) {
        char withShi[40]{};
        snprintf(withShi, sizeof(withShi), "%s市", cityName);
        float lat2 = 0.0f, lon2 = 0.0f, pop2 = 0.0f;
        if (openMeteoGeocodeQuery(client, withShi, true, lat2, lon2, pop2) && (!ok1 || pop2 > pop1)) {
            outLat = lat2;
            outLon = lon2;
            return true;
        }
    }
    if (ok1) {
        outLat = lat1;
        outLon = lon1;
        return true;
    }
    char admBuf[32]{}, locBuf[32]{};
    if (splitCnCityDistrict(cityName, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
        float gLat = 0.0f, gLon = 0.0f, gPop = 0.0f;
        if (openMeteoGeocodeQuery(client, locBuf, true, gLat, gLon, gPop) ||
            openMeteoGeocodeQuery(client, admBuf, true, gLat, gLon, gPop)) {
            outLat = gLat;
            outLon = gLon;
            return true;
        }
    }
    return false;
}

void WebPortal::weatherTaskEntry(void* arg) {
    auto* self = static_cast<WebPortal*>(arg);
    char cityCopy[32]{};
    float lat = 31.23f;
    float lon = 121.47f;
    uint8_t srcMode = 0;
    char qwHost[64]{};
    char qwKey[48]{};
    char qwLocId[16]{};
    uint32_t myGen = 0;
    bool needGeo = false;

    taskENTER_CRITICAL(&self->weatherMux_);
    strncpy(cityCopy, self->weatherTaskCity_, sizeof(cityCopy) - 1);
    cityCopy[sizeof(cityCopy) - 1] = '\0';
    lat = self->weatherTaskLat_;
    lon = self->weatherTaskLon_;
    srcMode = self->weatherTaskSource_;
    strncpy(qwHost, self->weatherTaskQwHost_, sizeof(qwHost) - 1);
    strncpy(qwKey, self->weatherTaskQwKey_, sizeof(qwKey) - 1);
    strncpy(qwLocId, self->weatherTaskQwLocId_, sizeof(qwLocId) - 1);
    myGen = self->weatherTaskGen_;
    needGeo = self->weatherTaskNeedGeo_;
    taskEXIT_CRITICAL(&self->weatherMux_);

    bool gotCoords = false;
    bool gotLocId = false;
    bool gotWx = false;
    float resTemp = 0.0f;
    uint8_t resHum = 0;
    uint8_t resCode = 0;
    bool resIsDay = true;
    float resWind = 0.0f;
    uint8_t resActiveSrc = 0;
    char resErr[48]{};
    bool gotCache = false;
    WeatherCacheBlob resCache{};
    memset(&resCache, 0, sizeof(resCache));
    bool gotDaily = false;
    WeatherDailyBlob resDaily{};
    memset(&resDaily, 0, sizeof(resDaily));
    uint32_t resHttpEpoch = 0;
    uint32_t resHttpRxMs = 0;

    // ========================================================================
    // ENGINE A: QWeather (和风天气 Primary: CMA Ground Stations + District Precision)
    // ========================================================================
    const bool tryQw = (srcMode == 0) && (qwHost[0] != '\0') && (qwKey[0] != '\0');
    if (tryQw) {
        WiFiClientSecure tls;
        tls.setInsecure();
        tls.setHandshakeTimeout(6);

        String body;
        char qwCode[12]{};

        // 1) Optional district geocode via QWeather GeoAPI v2 when city changed without explicit coords/id
        //    V3.8.28: auto-split "XX市YY区" -> location=YY区&adm=XX市 if direct query returns no match!
        if (needGeo && qwLocId[0] == '\0' && cityCopy[0] != '\0') {
            auto tryQwGeo = [&](const String& geoPath) -> bool {
                const int st = fetchQweatherJson(tls, qwHost, qwKey, geoPath, body, qwCode, sizeof(qwCode),
                                                 &resHttpEpoch, &resHttpRxMs);
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"location\":[");
                    const int objS = (arrS >= 0) ? body.indexOf('{', arrS) : -1;
                    const int objE = (objS >= 0) ? body.indexOf('}', objS) : -1;
                    if (objS >= 0 && objE > objS) {
                        float gLat = 0.0f, gLon = 0.0f;
                        char idBuf[16]{};
                        if (extractJsonNumFlexRange(body, "\"lat\"", objS, objE, gLat) &&
                            extractJsonNumFlexRange(body, "\"lon\"", objS, objE, gLon) &&
                            gLat >= -90.0f && gLat <= 90.0f && gLon >= -180.0f && gLon <= 180.0f) {
                            lat = gLat;
                            lon = gLon;
                            gotCoords = true;
                        }
                        if (extractJsonStringRange(body, "\"id\"", objS, objE, idBuf, sizeof(idBuf)) && idBuf[0]) {
                            strncpy(qwLocId, idBuf, sizeof(qwLocId) - 1);
                            qwLocId[sizeof(qwLocId) - 1] = '\0';
                            gotLocId = true;
                        }
                        return gotCoords || gotLocId;
                    }
                }
                return false;
            };
            const String geoPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(cityCopy) + "&number=1&lang=zh";
            if (!tryQwGeo(geoPath)) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(cityCopy, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    const String splitPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(locBuf) +
                                             "&adm=" + urlEncodeUtf8(admBuf) + "&number=1&lang=zh";
                    Serial.printf("[WX-QW] Geo split retry: loc=%s adm=%s\n", locBuf, admBuf);
                    tryQwGeo(splitPath);
                }
            }
        }

        // Build location query: prefer exact QWeather LocationID, else "lon,lat" (QWeather takes lon first!)
        char locParam[32]{};
        if (qwLocId[0] != '\0') {
            strncpy(locParam, qwLocId, sizeof(locParam) - 1);
        } else {
            snprintf(locParam, sizeof(locParam), "%.2f,%.2f", lon, lat);
        }

        // 2) Current live weather (/v7/weather/now)
        {
            const String nowPath = String("/v7/weather/now?location=") + locParam + "&lang=zh";
            const int st = fetchQweatherJson(tls, qwHost, qwKey, nowPath, body, qwCode, sizeof(qwCode),
                                             &resHttpEpoch, &resHttpRxMs);
            if (st == 200 && strcmp(qwCode, "200") == 0) {
                const int nS = body.indexOf("\"now\":{");
                const int nE = (nS >= 0) ? body.indexOf('}', nS) : -1;
                if (nS >= 0 && nE > nS) {
                    float tC = 0.0f, rh = 0.0f, iconF = 100.0f, windF = 0.0f;
                    char obsTime[32]{};
                    if (extractJsonNumFlexRange(body, "\"temp\"", nS, nE, tC) && tC >= -100.0f && tC <= 100.0f) {
                        extractJsonNumFlexRange(body, "\"humidity\"", nS, nE, rh);
                        extractJsonNumFlexRange(body, "\"icon\"", nS, nE, iconF);
                        extractJsonNumFlexRange(body, "\"windSpeed\"", nS, nE, windF);
                        extractJsonStringRange(body, "\"obsTime\"", nS, nE, obsTime, sizeof(obsTime));
                        uint32_t dummyYmd = 0; uint8_t dummyWk = 0; int obsHr = -1;
                        parseIsoYmdStr(obsTime, dummyYmd, dummyWk, &obsHr);
                        const int iconInt = static_cast<int>(lroundf(iconF));
                        resTemp = tC;
                        resHum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(rh)), 0, 100));
                        resCode = qweatherIconToWmo(iconInt);
                        resIsDay = !qweatherIconIsNight(iconInt, obsHr);
                        resWind = constrain(windF, 0.0f, 200.0f);
                        gotWx = true;
                        resActiveSrc = 2; // QWeather!
                        strncpy(resErr, "QW:OK", sizeof(resErr) - 1);
                        Serial.printf("[WX-QW] %s (%s) -> %.1fC %u%% icon=%d->WMO=%u day=%d wind=%.1fkm/h\n",
                                      cityCopy, locParam, resTemp, static_cast<unsigned>(resHum),
                                      iconInt, static_cast<unsigned>(resCode), resIsDay ? 1 : 0, resWind);
                    }
                }
            } else {
                if (st != 200) snprintf(resErr, sizeof(resErr), "QW:HTTP%d->OM", st);
                else snprintf(resErr, sizeof(resErr), "QW:%s->OM", qwCode[0] ? qwCode : "ERR");
                Serial.printf("[WX-QW] Now failed (%s), falling back to Open-Meteo\n", resErr);
            }
        }

        // 3) 7-Day Daily Forecast (/v7/weather/7d) — V3.8.28: auto-retry once after 150 ms if read fails or <2 days
        if (gotWx) {
            const String dPath = String("/v7/weather/7d?location=") + locParam + "&lang=zh";
            for (int attempt = 0; attempt < 2 && !gotDaily; ++attempt) {
                if (attempt > 0) delay(150);
                const int st = fetchQweatherJson(tls, qwHost, qwKey, dPath, body, qwCode, sizeof(qwCode),
                                                 &resHttpEpoch, &resHttpRxMs);
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"daily\":[");
                    if (arrS >= 0) {
                        int pos = arrS + 9;
                        const int len = static_cast<int>(body.length());
                        uint32_t ymd0 = 0;
                        uint8_t validD = 0;
                        while (pos < len && validD < 7) {
                            const int oS = body.indexOf('{', pos);
                            if (oS < 0) break;
                            const int oE = body.indexOf('}', oS + 1);
                            if (oE < 0) break;
                            char fxDate[20]{};
                            float tMax = 0.0f, tMin = 0.0f, iconDay = 100.0f;
                            uint32_t ymd = 0; uint8_t wk = 0;
                            if (extractJsonStringRange(body, "\"fxDate\"", oS, oE, fxDate, sizeof(fxDate)) &&
                                parseIsoYmdStr(fxDate, ymd, wk) &&
                                extractJsonNumFlexRange(body, "\"tempMax\"", oS, oE, tMax) &&
                                extractJsonNumFlexRange(body, "\"tempMin\"", oS, oE, tMin)) {
                                extractJsonNumFlexRange(body, "\"iconDay\"", oS, oE, iconDay);
                                if (validD == 0) ymd0 = ymd;
                                resDaily.days[validD].wmoCode = qweatherIconToWmo(static_cast<int>(lroundf(iconDay)));
                                resDaily.days[validD].tMax = static_cast<int8_t>(constrain(static_cast<int>(lroundf(tMax)), -80, 80));
                                resDaily.days[validD].tMin = static_cast<int8_t>(constrain(static_cast<int>(lroundf(tMin)), -80, 80));
                                if (resDaily.days[validD].tMax < resDaily.days[validD].tMin) {
                                    resDaily.days[validD].tMax = resDaily.days[validD].tMin;
                                }
                                resDaily.days[validD].weekday = wk;
                                validD++;
                            }
                            pos = oE + 1;
                        }
                        if (validD >= 2) {
                            resDaily.magic = WeatherDailyBlob::MAGIC;
                            resDaily.startYmd = ymd0;
                            resDaily.lat = lat;
                            resDaily.lon = lon;
                            resDaily.count = validD;
                            gotDaily = true;
                            Serial.printf("[WX-QW] Parsed %u-day daily (ymd=%lu, D0=%d..%dC, try=%d)\n",
                                          static_cast<unsigned>(validD), static_cast<unsigned long>(ymd0),
                                          static_cast<int>(resDaily.days[0].tMin), static_cast<int>(resDaily.days[0].tMax),
                                          attempt + 1);
                        }
                    }
                }
            }
        }

        // 4) 24-Hour Offline Cache (/v7/weather/24h)
        if (gotWx) {
            const String hPath = String("/v7/weather/24h?location=") + locParam + "&lang=zh";
            const int st = fetchQweatherJson(tls, qwHost, qwKey, hPath, body, qwCode, sizeof(qwCode),
                                             &resHttpEpoch, &resHttpRxMs);
            if (st == 200 && strcmp(qwCode, "200") == 0) {
                const int arrS = body.indexOf("\"hourly\":[");
                if (arrS >= 0) {
                    int pos = arrS + 10;
                    const int len = static_cast<int>(body.length());
                    uint8_t validH = 0;
                    while (pos < len && validH < 24) {
                        const int oS = body.indexOf('{', pos);
                        if (oS < 0) break;
                        const int oE = body.indexOf('}', oS + 1);
                        if (oE < 0) break;
                        char fxTime[28]{};
                        float ht = resTemp, hh = static_cast<float>(resHum), iconF = 100.0f, hw = resWind;
                        if (extractJsonNumFlexRange(body, "\"temp\"", oS, oE, ht)) {
                            extractJsonNumFlexRange(body, "\"humidity\"", oS, oE, hh);
                            extractJsonNumFlexRange(body, "\"icon\"", oS, oE, iconF);
                            extractJsonNumFlexRange(body, "\"windSpeed\"", oS, oE, hw);
                            extractJsonStringRange(body, "\"fxTime\"", oS, oE, fxTime, sizeof(fxTime));
                            uint32_t dYmd = 0; uint8_t dWk = 0; int fHr = -1;
                            parseIsoYmdStr(fxTime, dYmd, dWk, &fHr);
                            const int ic = static_cast<int>(lroundf(iconF));
                            resCache.slots[validH].tempC = static_cast<int8_t>(constrain(static_cast<int>(lroundf(ht)), -80, 80));
                            resCache.slots[validH].hum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hh)), 0, 100));
                            resCache.slots[validH].wmoCode = qweatherIconToWmo(ic);
                            resCache.slots[validH].windKmh = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hw)), 0, 200));
                            resCache.slots[validH].isDay = qweatherIconIsNight(ic, fHr) ? 0 : 1;
                            resCache.slots[validH].reserved = 0;
                            validH++;
                        }
                        pos = oE + 1;
                    }
                    if (validH >= 1) {
                        resCache.magic = WeatherCacheBlob::MAGIC;
                        const time_t nowSec = time(nullptr);
                        resCache.startEpochHour = (nowSec >= 1704067200) ? static_cast<uint32_t>(nowSec / 3600) : 0;
                        resCache.lat = lat;
                        resCache.lon = lon;
                        resCache.count = validH;
                        gotCache = true;
                    }
                }
            }
        }
        tls.stop();
    } // WiFiClientSecure destroyed & TLS RAM released BEFORE Open-Meteo fallback!

    // ========================================================================
    // ENGINE B: Precision Open-Meteo (Auto-Fallback or Keyless Primary)
    // ========================================================================
    if (!gotWx || !gotDaily) {
        WiFiClient client;
        HTTPClient http;
        http.useHTTP10(true);
        http.setTimeout(5000);
        http.setReuse(false);

        if (needGeo && !gotCoords && cityCopy[0] != '\0') {
            float gLat = 0.0f, gLon = 0.0f;
            if (openMeteoGeocodeBest(client, cityCopy, gLat, gLon)) {
                lat = gLat;
                lon = gLon;
                gotCoords = true;
            }
        }

        char wxUrl[384];
        if (gotWx && !gotDaily) {
            // V3.8.28: Lightweight 7-day-only Open-Meteo backfill when QWeather live weather succeeded
            // but /v7/weather/7d failed (e.g. transient TLS drop) -> never leave 7D forecast empty!
            snprintf(wxUrl, sizeof(wxUrl),
                     "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                     "&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=7&timezone=auto",
                     lat, lon);
        } else {
            snprintf(wxUrl, sizeof(wxUrl),
                     "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                     "&current=temperature_2m,relative_humidity_2m,weather_code,is_day,wind_speed_10m"
                     "&hourly=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,is_day&forecast_hours=24"
                     "&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=7&timezone=auto",
                     lat, lon);
        }
        if (http.begin(client, wxUrl)) {
            const char* hdrs[] = {"Date"};
            http.collectHeaders(hdrs, 1);
            const int omSt = http.GET();
            if (omSt > 0) {
                const uint32_t rxMs = millis();
                const String dHdr = http.header("Date");
                uint32_t ep = 0;
                if (dHdr.length() >= 20 && parseHttpDateToUtc(dHdr.c_str(), ep)) {
                    resHttpEpoch = ep;
                    resHttpRxMs = rxMs;
                }
            }
            if (omSt == 200) {
                String body;
                if (readHttpBounded(http, body, 12288)) {
                    if (!gotWx) {
                        const int curIdx = body.indexOf("\"current\":{");
                        if (curIdx >= 0) {
                            float tC = 0.0f, rh = 0.0f, wmo = 0.0f, isDayF = 1.0f, windF = 0.0f;
                            if (extractJsonFloat(body, "\"temperature_2m\":", curIdx, tC) && tC >= -100.0f && tC <= 100.0f) {
                                if (!extractJsonFloat(body, "\"relative_humidity_2m\":", curIdx, rh)) rh = 0.0f;
                                if (!extractJsonFloat(body, "\"weather_code\":", curIdx, wmo)) wmo = 0.0f;
                                if (!extractJsonFloat(body, "\"is_day\":", curIdx, isDayF)) isDayF = 1.0f;
                                if (!extractJsonFloat(body, "\"wind_speed_10m\":", curIdx, windF)) windF = 0.0f;
                                resTemp = tC;
                                resHum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(rh)), 0, 100));
                                resCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(wmo)), 0, 99));
                                resIsDay = (isDayF >= 0.5f);
                                resWind = constrain(windF, 0.0f, 200.0f);
                                gotWx = true;
                                resActiveSrc = 1; // Open-Meteo
                                if (resErr[0] == '\0') strncpy(resErr, "OM:OK", sizeof(resErr) - 1);
                                Serial.printf("[WX-OM] %s (%.4f,%.4f) -> %.1fC %u%% WMO=%u day=%d wind=%.1fkm/h\n",
                                              cityCopy, lat, lon, resTemp,
                                              static_cast<unsigned>(resHum),
                                              static_cast<unsigned>(resCode),
                                              resIsDay ? 1 : 0, resWind);
                            }
                        }
                    }
                    if (!gotCache) {
                        const int hrIdx = body.indexOf("\"hourly\":{");
                        if (hrIdx >= 0) {
                            float hTemp[24], hHum[24], hWmo[24], hWind[24], hDay[24];
                            const int nT = extractJsonFloatArray(body, "\"temperature_2m\":", hrIdx, hTemp, 24);
                            const int nH = extractJsonFloatArray(body, "\"relative_humidity_2m\":", hrIdx, hHum, 24);
                            const int nC = extractJsonFloatArray(body, "\"weather_code\":", hrIdx, hWmo, 24);
                            const int nW = extractJsonFloatArray(body, "\"wind_speed_10m\":", hrIdx, hWind, 24);
                            const int nD = extractJsonFloatArray(body, "\"is_day\":", hrIdx, hDay, 24);
                            const int n = (nT < nC) ? nT : nC;
                            if (n >= 1) {
                                resCache.magic = WeatherCacheBlob::MAGIC;
                                const time_t nowSec = time(nullptr);
                                resCache.startEpochHour = (nowSec >= 1704067200) ? static_cast<uint32_t>(nowSec / 3600) : 0;
                                resCache.lat = lat;
                                resCache.lon = lon;
                                resCache.count = static_cast<uint8_t>(n > 24 ? 24 : n);
                                for (int i = 0; i < resCache.count; ++i) {
                                    const float ht = isfinite(hTemp[i]) ? hTemp[i] : resTemp;
                                    const float hh = (i < nH && isfinite(hHum[i])) ? hHum[i] : static_cast<float>(resHum);
                                    const float hc = isfinite(hWmo[i]) ? hWmo[i] : static_cast<float>(resCode);
                                    const float hw = (i < nW && isfinite(hWind[i])) ? hWind[i] : resWind;
                                    resCache.slots[i].tempC = static_cast<int8_t>(constrain(static_cast<int>(lroundf(ht)), -80, 80));
                                    resCache.slots[i].hum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hh)), 0, 100));
                                    resCache.slots[i].wmoCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hc)), 0, 99));
                                    resCache.slots[i].windKmh = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hw)), 0, 200));
                                    resCache.slots[i].isDay = (i < nD && isfinite(hDay[i])) ? static_cast<uint8_t>(hDay[i] >= 0.5f ? 1 : 0) : static_cast<uint8_t>(resIsDay ? 1 : 0);
                                    resCache.slots[i].reserved = 0;
                                }
                                gotCache = true;
                            }
                        }
                    }
                    if (!gotDaily) {
                        const int dailyIdx = body.indexOf("\"daily\":{");
                        if (dailyIdx >= 0) {
                            float dWmo[7], dMax[7], dMin[7];
                            const int nC = extractJsonFloatArray(body, "\"weather_code\":", dailyIdx, dWmo, 7);
                            const int nHi = extractJsonFloatArray(body, "\"temperature_2m_max\":", dailyIdx, dMax, 7);
                            const int nLo = extractJsonFloatArray(body, "\"temperature_2m_min\":", dailyIdx, dMin, 7);
                            int nD = nHi;
                            if (nLo < nD) nD = nLo;
                            if (nC < nD) nD = nC;
                            if (nD >= 1) {
                                uint32_t ymd0 = 0;
                                uint8_t wk0 = 0;
                                if (!extractFirstIsoDate(body, dailyIdx, ymd0, wk0)) {
                                    const time_t nowSec = time(nullptr);
                                    struct tm lt{};
                                    localtime_r(&nowSec, &lt);
                                    if ((lt.tm_year + 1900) >= 2024) {
                                        ymd0 = static_cast<uint32_t>((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
                                        wk0 = static_cast<uint8_t>(lt.tm_wday % 7);
                                    }
                                }
                                resDaily.magic = WeatherDailyBlob::MAGIC;
                                resDaily.startYmd = ymd0;
                                resDaily.lat = lat;
                                resDaily.lon = lon;
                                uint8_t validD = 0;
                                for (int i = 0; i < nD && i < 7; ++i) {
                                    if (!isfinite(dMax[i]) || !isfinite(dMin[i]) || !isfinite(dWmo[i])) break;
                                    resDaily.days[validD].wmoCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(dWmo[i])), 0, 99));
                                    resDaily.days[validD].tMax = static_cast<int8_t>(constrain(static_cast<int>(lroundf(dMax[i])), -80, 80));
                                    resDaily.days[validD].tMin = static_cast<int8_t>(constrain(static_cast<int>(lroundf(dMin[i])), -80, 80));
                                    if (resDaily.days[validD].tMax < resDaily.days[validD].tMin) {
                                        resDaily.days[validD].tMax = resDaily.days[validD].tMin;
                                    }
                                    resDaily.days[validD].weekday = static_cast<uint8_t>((wk0 + i) % 7);
                                    validD++;
                                }
                                resDaily.count = validD;
                                gotDaily = (validD >= 2);
                                if (gotDaily) {
                                    Serial.printf("[WX-OM] Parsed %u-day daily backfill (ymd=%lu)\n",
                                                  static_cast<unsigned>(validD), static_cast<unsigned long>(ymd0));
                                }
                            }
                        }
                    }
                }
            }
            http.end();
            client.stop();
        }
    }

    const bool gotHttpDate = (resHttpEpoch >= 1704067200UL);
    taskENTER_CRITICAL(&self->weatherMux_);
    if (gotCoords || gotLocId || gotWx || gotDaily || resErr[0] != '\0' || gotHttpDate) {
        self->stagedWx_.ready = true;
        self->stagedWx_.gen = myGen;
        self->stagedWx_.hasCoords = gotCoords;
        self->stagedWx_.lat = lat;
        self->stagedWx_.lon = lon;
        self->stagedWx_.hasLocId = gotLocId;
        strncpy(self->stagedWx_.locId, qwLocId, sizeof(self->stagedWx_.locId) - 1);
        self->stagedWx_.locId[sizeof(self->stagedWx_.locId) - 1] = '\0';
        self->stagedWx_.hasWx = gotWx;
        self->stagedWx_.tempC = resTemp;
        self->stagedWx_.hum = resHum;
        self->stagedWx_.code = resCode;
        self->stagedWx_.isDay = resIsDay;
        self->stagedWx_.windKmh = resWind;
        self->stagedWx_.activeSrc = resActiveSrc;
        strncpy(self->stagedWx_.lastErr, resErr, sizeof(self->stagedWx_.lastErr) - 1);
        self->stagedWx_.lastErr[sizeof(self->stagedWx_.lastErr) - 1] = '\0';
        self->stagedWx_.hasCache = gotCache;
        if (gotCache) self->stagedWx_.cache = resCache;
        self->stagedWx_.hasDaily = gotDaily;
        if (gotDaily) self->stagedWx_.daily = resDaily;
        self->stagedWx_.hasHttpDate = gotHttpDate;
        self->stagedWx_.httpDateEpoch = resHttpEpoch;
        self->stagedWx_.httpDateRxMs = resHttpRxMs;
    }
    self->weatherFetching_ = false;
    taskEXIT_CRITICAL(&self->weatherMux_);
    vTaskDelete(nullptr);
}

void WebPortal::invalidateAndRefreshWeather(bool needGeo) {
    snap_.dailyWxCount = 0;
    snap_.hasWeatherMinMax = false;
    wxDailyLoaded_ = false;
    wxCacheLoaded_ = false;
    snap_.weatherLastErr[0] = '\0';
    taskENTER_CRITICAL(&weatherMux_);
    weatherGen_++;
    stagedWx_.ready = false;
    taskEXIT_CRITICAL(&weatherMux_);
    if (snap_.wifiConnected || WiFi.status() == WL_CONNECTED) {
        triggerWeatherFetch(needGeo);
    }
}

void WebPortal::triggerWeatherFetch(bool geocodeCity) {
    if (!snap_.wifiConnected) return;
    if (weatherFetching_) {
        // Queue a follow-up fetch so city/key changes during an in-flight request are never dropped!
        weatherPendingFetch_ = true;
        if (geocodeCity) weatherPendingGeo_ = true;
        return;
    }
    taskENTER_CRITICAL(&weatherMux_);
    strncpy(weatherTaskCity_, cfg_.weatherCity, sizeof(weatherTaskCity_) - 1);
    weatherTaskCity_[sizeof(weatherTaskCity_) - 1] = '\0';
    weatherTaskLat_ = isfinite(cfg_.weatherLat) ? cfg_.weatherLat : 31.23f;
    weatherTaskLon_ = isfinite(cfg_.weatherLon) ? cfg_.weatherLon : 121.47f;
    weatherTaskSource_ = cfg_.weatherSource;
    strncpy(weatherTaskQwHost_, cfg_.qweatherHost, sizeof(weatherTaskQwHost_) - 1);
    weatherTaskQwHost_[sizeof(weatherTaskQwHost_) - 1] = '\0';
    strncpy(weatherTaskQwKey_, cfg_.qweatherKey, sizeof(weatherTaskQwKey_) - 1);
    weatherTaskQwKey_[sizeof(weatherTaskQwKey_) - 1] = '\0';
    strncpy(weatherTaskQwLocId_, cfg_.qweatherLocId, sizeof(weatherTaskQwLocId_) - 1);
    weatherTaskQwLocId_[sizeof(weatherTaskQwLocId_) - 1] = '\0';
    weatherTaskGen_ = weatherGen_;
    weatherTaskNeedGeo_ = geocodeCity;
    weatherFetching_ = true;
    taskEXIT_CRITICAL(&weatherMux_);

    weatherPendingFetch_ = false;
    weatherPendingGeo_ = false;
    lastWeatherMs_ = millis();
    // 14 KB stack accommodates mbedTLS handshake for QWeather HTTPS safely on Core 0
    if (xTaskCreatePinnedToCore(weatherTaskEntry, "wx_http", 14336, this, 1, nullptr, 0) != pdPASS) {
        weatherFetching_ = false;
    }
}


void WebPortal::applyOfflineWeatherCache(uint32_t nowMs) {
    if (!wxCacheLoaded_ || wxCache_.magic != WeatherCacheBlob::MAGIC || wxCache_.count == 0) return;
    // P1-2: Never serve stale NVS cache from a different city!
    if (fabsf(wxCache_.lat - cfg_.weatherLat) > 0.15f || fabsf(wxCache_.lon - cfg_.weatherLon) > 0.15f) return;
    // Use 24h NVS forecast whenever offline (PC shut down at night!) OR before first live fetch succeeds
    if (snap_.wifiConnected && wxLiveEver_) return;
    if (lastWxCacheTickMs_ != 0 && (nowMs - lastWxCacheTickMs_) < 60000UL && snap_.weatherOk) return;
    lastWxCacheTickMs_ = nowMs;

    int idx = 0;
    const time_t nowSec = time(nullptr);
    if (nowSec >= 1704067200 && wxCache_.startEpochHour > 0) {
        const uint32_t curHr = static_cast<uint32_t>(nowSec / 3600);
        if (curHr >= wxCache_.startEpochHour) {
            const uint32_t diff = curHr - wxCache_.startEpochHour;
            idx = (diff < wxCache_.count) ? static_cast<int>(diff) : static_cast<int>(wxCache_.count - 1);
        }
    }
    const WeatherForecastSlot& sl = wxCache_.slots[idx];
    snap_.weatherTempC = static_cast<float>(sl.tempC);
    snap_.weatherHum = sl.hum;
    snap_.weatherCode = sl.wmoCode;
    snap_.weatherWindKmh = static_cast<float>(sl.windKmh);
    snap_.weatherIsDay = (sl.isDay != 0);
    snap_.weatherOk = true;
    snap_.weatherFromCache = true;
    snap_.weatherActiveSrc = 3; // Offline NVS 24h cache
    int8_t lo = sl.tempC, hi = sl.tempC;
    for (uint8_t i = 0; i < wxCache_.count; ++i) {
        if (wxCache_.slots[i].tempC < lo) lo = wxCache_.slots[i].tempC;
        if (wxCache_.slots[i].tempC > hi) hi = wxCache_.slots[i].tempC;
    }
    snap_.weatherTempMinC = static_cast<float>(lo);
    snap_.weatherTempMaxC = static_cast<float>(hi);
    snap_.hasWeatherMinMax = true;
}

void WebPortal::applyDailyWeatherToSnap() {
    if (!wxDailyLoaded_ || wxDaily_.magic != WeatherDailyBlob::MAGIC || wxDaily_.count == 0) return;
    // P1-2: Reject cached 7-day forecast if city coordinates changed!
    if (fabsf(wxDaily_.lat - cfg_.weatherLat) > 0.15f || fabsf(wxDaily_.lon - cfg_.weatherLon) > 0.15f) {
        snap_.dailyWxCount = 0;
        return;
    }
    // P1-3: Shift offline 7-day slice across midnight so days[0] is always truly Today!
    int dayOff = 0;
    if (snap_.year >= 2024 && wxDaily_.startYmd >= 20240101UL) {
        const int sy = static_cast<int>(wxDaily_.startYmd / 10000UL);
        const int sm = static_cast<int>((wxDaily_.startYmd / 100UL) % 100UL);
        const int sd = static_cast<int>(wxDaily_.startYmd % 100UL);
        dayOff = static_cast<int>(civilToDays(snap_.year, snap_.month, snap_.day) - civilToDays(sy, sm, sd));
    }
    if (dayOff < 0 || dayOff >= static_cast<int>(wxDaily_.count)) {
        snap_.dailyWxCount = 0;
        return;
    }
    const uint8_t avail = static_cast<uint8_t>(wxDaily_.count - static_cast<uint8_t>(dayOff));
    const uint8_t n = (avail > 7) ? 7 : avail;
    snap_.dailyWxCount = n;
    for (uint8_t i = 0; i < n; ++i) {
        snap_.dailyWx[i] = wxDaily_.days[dayOff + i];
    }
    lastDailyDay_ = snap_.day;
    snap_.weatherTempMinC = static_cast<float>(wxDaily_.days[dayOff].tMin);
    snap_.weatherTempMaxC = static_cast<float>(wxDaily_.days[dayOff].tMax);
    snap_.hasWeatherMinMax = true;
}

void WebPortal::applyStagedWeather(uint32_t nowMs) {
    StagedWeather local{};
    taskENTER_CRITICAL(&weatherMux_);
    if (stagedWx_.ready) {
        local = stagedWx_;
        stagedWx_.ready = false;
    }
    const uint32_t curGen = weatherGen_;
    taskEXIT_CRITICAL(&weatherMux_);

    if (local.ready && local.gen == curGen) {
        // V3.8.31: HTTPS/HTTP "Date" header fallback time sync (TCP 443/80).
        // Native UDP 123 SNTP always takes precedence whenever it succeeds; if hotspot/firewall
        // blocks UDP 123, this keeps RX8025T disciplined automatically at boot and every 2 hours.
        if (local.hasHttpDate && local.httpDateEpoch >= 1704067200UL) {
            const uint32_t ageMs = nowMs - local.httpDateRxMs;
            const bool sntpFresh = (lastSntpRealMs_ != 0U) && ((nowMs - lastSntpRealMs_) < NTP_RESYNC_INTERVAL_MS);
            const bool httpDue = (lastHttpTimeMs_ == 0U) || ((nowMs - lastHttpTimeMs_) >= NTP_RESYNC_INTERVAL_MS);
            if (!sntpFresh && httpDue && ageMs < 30000UL) {
                // Server Date header is floor(t_srv); mean true time at rxMs is Date + ~0.55s.
                // Round to nearest integer second when resetting RX8025T prescaler.
                const uint32_t ep = local.httpDateEpoch + (ageMs + 1050UL) / 1000UL;
                struct timeval tv{};
                tv.tv_sec = static_cast<time_t>(ep);
                tv.tv_usec = 0;
                settimeofday(&tv, nullptr);
                struct tm lt{};
                const time_t nowT = static_cast<time_t>(ep);
                localtime_r(&nowT, &lt);
                if ((lt.tm_year + 1900) >= 2024) {
                    snap_.year    = static_cast<uint16_t>(lt.tm_year + 1900);
                    snap_.month   = static_cast<uint8_t>(lt.tm_mon + 1);
                    snap_.day     = static_cast<uint8_t>(lt.tm_mday);
                    snap_.weekday = static_cast<uint8_t>(lt.tm_wday);
                    snap_.hour    = static_cast<uint8_t>(lt.tm_hour);
                    snap_.minute  = static_cast<uint8_t>(lt.tm_min);
                    snap_.second  = static_cast<uint8_t>(lt.tm_sec);
                    snap_.ntpSynced = true;
                    lastHttpTimeMs_ = nowMs;
                    lastNtpSuccessMs_ = nowMs;
                    if (cbs_.onNtpTime) cbs_.onNtpTime(lt);
                    Serial.printf("[NTP-HTTP] Synced via Date header (age=%lums) -> %04d-%02d-%02d %02d:%02d:%02d\n",
                                  static_cast<unsigned long>(ageMs),
                                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                                  lt.tm_hour, lt.tm_min, lt.tm_sec);
                }
            }
        }
        bool cfgDirty = false;
        if (local.hasCoords) {
            cfg_.weatherLat = local.lat;
            cfg_.weatherLon = local.lon;
            cfgDirty = true;
        }
        if (local.hasLocId && local.locId[0] != '\0' &&
            strncmp(cfg_.qweatherLocId, local.locId, sizeof(cfg_.qweatherLocId)) != 0) {
            strncpy(cfg_.qweatherLocId, local.locId, sizeof(cfg_.qweatherLocId) - 1);
            cfg_.qweatherLocId[sizeof(cfg_.qweatherLocId) - 1] = '\0';
            cfgDirty = true;
        }
        if (cfgDirty && cbs_.saveSettings) cbs_.saveSettings();
        if (local.lastErr[0] != '\0') {
            strncpy(snap_.weatherLastErr, local.lastErr, sizeof(snap_.weatherLastErr) - 1);
            snap_.weatherLastErr[sizeof(snap_.weatherLastErr) - 1] = '\0';
        }
        if (local.hasWx) {
            snap_.weatherTempC = local.tempC;
            snap_.weatherHum = local.hum;
            snap_.weatherCode = local.code;
            snap_.weatherIsDay = local.isDay;
            snap_.weatherWindKmh = local.windKmh;
            snap_.weatherOk = true;
            snap_.weatherFromCache = false;
            snap_.weatherActiveSrc = local.activeSrc;
            wxLiveEver_ = true;
            lastWeatherMs_ = nowMs;
        }
        if (local.hasCache && local.cache.count > 0) {
            if (local.cache.startEpochHour == 0) {
                const time_t nowSec = time(nullptr);
                if (nowSec >= 1704067200) local.cache.startEpochHour = static_cast<uint32_t>(nowSec / 3600);
            }
            const bool changed = (!wxCacheLoaded_) || (memcmp(&wxCache_, &local.cache, sizeof(WeatherCacheBlob)) != 0);
            wxCache_ = local.cache;
            wxCacheLoaded_ = true;
            // Compute 24h Hi/Lo for Minus-One Screen Weather Detail Card
            int8_t lo = wxCache_.slots[0].tempC, hi = wxCache_.slots[0].tempC;
            for (uint8_t i = 1; i < wxCache_.count; ++i) {
                if (wxCache_.slots[i].tempC < lo) lo = wxCache_.slots[i].tempC;
                if (wxCache_.slots[i].tempC > hi) hi = wxCache_.slots[i].tempC;
            }
            snap_.weatherTempMinC = static_cast<float>(lo);
            snap_.weatherTempMaxC = static_cast<float>(hi);
            snap_.hasWeatherMinMax = true;
            if (changed && cbs_.saveWeatherCache) {
                cbs_.saveWeatherCache(wxCache_);
                Serial.printf("[WX] Saved 24h offline forecast to NVS (%u hrs)\n",
                              static_cast<unsigned>(wxCache_.count));
            }
        }
        if (local.hasDaily && local.daily.count > 0) {
            const bool dChanged = (!wxDailyLoaded_) || (memcmp(&wxDaily_, &local.daily, sizeof(WeatherDailyBlob)) != 0);
            wxDaily_ = local.daily;
            wxDailyLoaded_ = true;
            applyDailyWeatherToSnap();
            if (dChanged && cbs_.saveWeatherDaily) {
                cbs_.saveWeatherDaily(wxDaily_);
                Serial.printf("[WX] Saved 7-day forecast to NVS (%u days)\n",
                              static_cast<unsigned>(wxDaily_.count));
            }
        }
    }
    if (!weatherFetching_ && weatherPendingFetch_ && snap_.wifiConnected) {
        const bool geo = weatherPendingGeo_;
        weatherPendingFetch_ = false;
        weatherPendingGeo_ = false;
        triggerWeatherFetch(geo);
    }
}

void WebPortal::handleWeather() {
    bool cityChanged = false;
    bool engineChanged = false;
    const float oldLat = cfg_.weatherLat;
    const float oldLon = cfg_.weatherLon;

    if (server_.hasArg("wxSrc")) {
        const uint8_t ns = (server_.arg("wxSrc").toInt() == 1) ? 1 : 0;
        if (ns != cfg_.weatherSource) {
            cfg_.weatherSource = ns;
            engineChanged = true;
        }
    }
    if (server_.hasArg("qwHost")) {
        char cleanHost[sizeof(cfg_.qweatherHost)]{};
        if (sanitizeQweatherHost(server_.arg("qwHost"), cleanHost, sizeof(cleanHost))) {
            if (strncmp(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost)) != 0) {
                memcpy(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost));
                engineChanged = true;
            }
        }
    }
    if (server_.hasArg("qwKeyClear") && server_.arg("qwKeyClear").toInt() != 0) {
        if (cfg_.qweatherKey[0] != '\0') {
            memset(cfg_.qweatherKey, 0, sizeof(cfg_.qweatherKey));
            engineChanged = true;
        }
    } else if (server_.hasArg("qwKey")) {
        String k = server_.arg("qwKey");
        k.trim();
        if (k.length() > 0) {
            char cleanKey[sizeof(cfg_.qweatherKey)]{};
            size_t kn = 0;
            for (size_t i = 0; i < k.length() && kn + 1 < sizeof(cleanKey); ++i) {
                const char c = k[i];
                if (c > 0x20 && c < 0x7F) cleanKey[kn++] = c;
            }
            cleanKey[kn] = '\0';
            if (kn > 0 && strncmp(cfg_.qweatherKey, cleanKey, sizeof(cfg_.qweatherKey)) != 0) {
                memcpy(cfg_.qweatherKey, cleanKey, sizeof(cfg_.qweatherKey));
                engineChanged = true;
            }
        }
    }
    if (server_.hasArg("city")) {
        String c = server_.arg("city");
        c.trim();
        if (c.length() > 0) {
            char cleanCity[sizeof(cfg_.weatherCity)]{};
            strncpy(cleanCity, c.c_str(), sizeof(cleanCity) - 1);
            cleanCity[sizeof(cleanCity) - 1] = '\0';
            trimUtf8Tail(cleanCity); // P1-8: never cut UTF-8 city name mid-codepoint!
            if (cleanCity[0] != '\0' && strncmp(cfg_.weatherCity, cleanCity, sizeof(cfg_.weatherCity)) != 0) {
                memcpy(cfg_.weatherCity, cleanCity, sizeof(cfg_.weatherCity));
                cityChanged = true;
            }
        }
    }
    bool gotCoords = false;
    bool coordsMoved = false;
    if (server_.hasArg("lat") && server_.hasArg("lon")) {
        const float lat = server_.arg("lat").toFloat();
        const float lon = server_.arg("lon").toFloat();
        if (isfinite(lat) && isfinite(lon) && lat >= -90.0f && lat <= 90.0f && lon >= -180.0f && lon <= 180.0f) {
            if (fabsf(lat - oldLat) > 0.01f || fabsf(lon - oldLon) > 0.01f) coordsMoved = true;
            cfg_.weatherLat = lat;
            cfg_.weatherLon = lon;
            gotCoords = true;
        }
    }
    if (server_.hasArg("locId")) {
        String lid = server_.arg("locId");
        lid.trim();
        char cleanId[sizeof(cfg_.qweatherLocId)]{};
        size_t ln = 0;
        for (size_t i = 0; i < lid.length() && ln + 1 < sizeof(cleanId); ++i) {
            const char c = lid[i];
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) cleanId[ln++] = c;
        }
        cleanId[ln] = '\0';
        if (strncmp(cfg_.qweatherLocId, cleanId, sizeof(cfg_.qweatherLocId)) != 0) {
            memcpy(cfg_.qweatherLocId, cleanId, sizeof(cfg_.qweatherLocId));
            coordsMoved = true;
        }
    } else if (cityChanged || coordsMoved) {
        // Explicit new city or manual lat/lon without a QWeather LocationID -> clear stale LocationID
        cfg_.qweatherLocId[0] = '\0';
    }
    // P1-2: Invalidate stale 24h & 7-day forecast caches immediately when switching cities/engines!
    if (cityChanged || coordsMoved || engineChanged) {
        snap_.dailyWxCount = 0;
        snap_.hasWeatherMinMax = false;
        wxDailyLoaded_ = false;
        wxCacheLoaded_ = false;
        snap_.weatherLastErr[0] = '\0';
    }
    bool gotDirectWx = false;
    const bool qwReady = (cfg_.weatherSource == 0) && cfg_.qweatherHost[0] && cfg_.qweatherKey[0];
    if (!qwReady && server_.hasArg("temp")) {
        const float t = server_.arg("temp").toFloat();
        if (isfinite(t) && t >= -100.0f && t <= 100.0f) {
            snap_.weatherTempC = t;
            if (server_.hasArg("hum")) {
                snap_.weatherHum = static_cast<uint8_t>(constrain(server_.arg("hum").toInt(), 0, 100));
            }
            if (server_.hasArg("code")) {
                snap_.weatherCode = static_cast<uint8_t>(constrain(server_.arg("code").toInt(), 0, 99));
            }
            if (server_.hasArg("isDay")) {
                snap_.weatherIsDay = (server_.arg("isDay").toInt() != 0);
            }
            if (server_.hasArg("wind")) {
                const float w = server_.arg("wind").toFloat();
                if (isfinite(w) && w >= 0.0f && w <= 200.0f) snap_.weatherWindKmh = w;
            }
            snap_.weatherOk = true;
            snap_.weatherFromCache = false;
            snap_.weatherActiveSrc = 1;
            strncpy(snap_.weatherLastErr, "OM:OK", sizeof(snap_.weatherLastErr) - 1);
            wxLiveEver_ = true;
            lastWeatherMs_ = millis();
            gotDirectWx = true;
        }
    }
    if (cityChanged || gotCoords || gotDirectWx || engineChanged) {
        taskENTER_CRITICAL(&weatherMux_);
        weatherGen_++;
        stagedWx_.ready = false; // Discard any stale in-flight result from previous city/engine
        taskEXIT_CRITICAL(&weatherMux_);
    }
    if (cbs_.saveSettings) cbs_.saveSettings();
    triggerWeatherFetch(cityChanged && !gotCoords && cfg_.qweatherLocId[0] == '\0');
    server_.send(200, "text/plain", "OK");
}

namespace {
struct WxSearchCtx {
    SemaphoreHandle_t done = nullptr;
    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    bool abandoned = false;
    char q[48]{};
    char qwHost[64]{};
    char qwKey[48]{};
    uint8_t srcMode = 0;
    // V3.8.31 #3: fixed-size buffer -- never touch the heap inside the critical section
    char jsonBuf[2048]{};
    bool workerDone = false;
};


static void wxSearchTaskEntry(void* arg) {
    auto* ctx = static_cast<WxSearchCtx*>(arg);
    // V3.8.31 #3: every Arduino String lives inside this scope, so its destructor
    // runs before vTaskDelete(nullptr) -- no more ~1 KB heap leak per city search.
    {
        String out;
        out.reserve(1024);
        bool gotAny = false;
        char srcTag[8] = "om";
        char errTag[32] = "";

        // 1) Try QWeather GeoAPI v2 first when configured (district-level precision + V3.8.28 auto-split retry!)
        if (ctx->srcMode == 0 && ctx->qwHost[0] && ctx->qwKey[0]) {
            WiFiClientSecure tls;
            tls.setInsecure();
            tls.setHandshakeTimeout(5);
            String body;
            char qwCode[12]{};
            auto tryQwSearch = [&](const String& path) -> bool {
                const int st = fetchQweatherJson(tls, ctx->qwHost, ctx->qwKey, path, body, qwCode, sizeof(qwCode));
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"location\":[");
                    if (arrS >= 0) {
                        String tmp;
                        tmp.reserve(1024);
                        tmp = "{\"src\":\"qw\",\"err\":\"\",\"items\":[";
                        int pos = arrS + 12;
                        const int len = static_cast<int>(body.length());
                        int cnt = 0;
                        while (pos < len && cnt < 8) {
                            const int oS = body.indexOf('{', pos);
                            if (oS < 0) break;
                            const int oE = body.indexOf('}', oS + 1);
                            if (oE < 0) break;
                            char nm[32]{}, id[16]{}, adm2[32]{}, adm1[32]{};
                            float lat = 0.0f, lon = 0.0f;
                            if (extractJsonStringRange(body, "\"name\"", oS, oE, nm, sizeof(nm)) &&
                                extractJsonNumFlexRange(body, "\"lat\"", oS, oE, lat) &&
                                extractJsonNumFlexRange(body, "\"lon\"", oS, oE, lon)) {
                                extractJsonStringRange(body, "\"id\"", oS, oE, id, sizeof(id));
                                extractJsonStringRange(body, "\"adm2\"", oS, oE, adm2, sizeof(adm2));
                                extractJsonStringRange(body, "\"adm1\"", oS, oE, adm1, sizeof(adm1));
                                if (cnt > 0) tmp += ',';
                                tmp += "{\"name\":\""; appendJsonEscapedStr(tmp, nm);
                                tmp += "\",\"adm2\":\""; appendJsonEscapedStr(tmp, adm2);
                                tmp += "\",\"adm1\":\""; appendJsonEscapedStr(tmp, adm1);
                                tmp += "\",\"id\":\""; appendJsonEscapedStr(tmp, id);
                                tmp += "\",\"lat\":" + String(lat, 4) + ",\"lon\":" + String(lon, 4) + "}";
                                cnt++;
                            }
                            pos = oE + 1;
                        }
                        tmp += "]}";
                        if (cnt > 0) {
                            out = tmp;
                            gotAny = true;
                            strncpy(srcTag, "qw", sizeof(srcTag) - 1);
                            return true;
                        }
                    }
                } else {
                    if (st != 200) snprintf(errTag, sizeof(errTag), "QW:HTTP%d", st);
                    else snprintf(errTag, sizeof(errTag), "QW:%s", qwCode[0] ? qwCode : "ERR");
                }
                return false;
            };
            const String path = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(ctx->q) + "&number=8&lang=zh";
            if (!tryQwSearch(path)) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(ctx->q, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    const String splitPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(locBuf) +
                                             "&adm=" + urlEncodeUtf8(admBuf) + "&number=8&lang=zh";
                    tryQwSearch(splitPath);
                }
            }
            tls.stop();
        }

        // 2) Fallback to Open-Meteo geocoding (with CN +"市" smart retry!)
        if (!gotAny) {
            WiFiClient client;
            auto runOm = [&](const char* qStr, String& itemsJson, int& outCnt, float& maxPop) {
                HTTPClient http;
                http.useHTTP10(true);
                http.setTimeout(4500);
                http.setReuse(false);
                const String url = String("http://geocoding-api.open-meteo.com/v1/search?count=8&language=zh&name=") + urlEncodeUtf8(qStr);
                if (!http.begin(client, url)) return;
                const int st = http.GET();
                String body;
                const bool ok = (st == 200) && readHttpBounded(http, body, 8192);
                http.end();
                client.stop();
                if (!ok) return;
                const int arrS = body.indexOf("\"results\":[");
                if (arrS < 0) return;
                int pos = arrS + 11;
                const int len = static_cast<int>(body.length());
                while (pos < len && outCnt < 8) {
                    const int oS = body.indexOf('{', pos);
                    if (oS < 0) break;
                    const int oE = body.indexOf('}', oS + 1);
                    if (oE < 0) break;
                    char nm[32]{}, adm1[32]{}, adm2[32]{};
                    float lat = 0.0f, lon = 0.0f, pop = 0.0f;
                    if (extractJsonStringRange(body, "\"name\"", oS, oE, nm, sizeof(nm)) &&
                        extractJsonNumFlexRange(body, "\"latitude\"", oS, oE, lat) &&
                        extractJsonNumFlexRange(body, "\"longitude\"", oS, oE, lon)) {
                        extractJsonStringRange(body, "\"admin1\"", oS, oE, adm1, sizeof(adm1));
                        extractJsonStringRange(body, "\"admin2\"", oS, oE, adm2, sizeof(adm2));
                        extractJsonNumFlexRange(body, "\"population\"", oS, oE, pop);
                        if (isfinite(pop) && pop > maxPop) maxPop = pop;
                        if (outCnt > 0) itemsJson += ',';
                        itemsJson += "{\"name\":\""; appendJsonEscapedStr(itemsJson, nm);
                        itemsJson += "\",\"adm2\":\""; appendJsonEscapedStr(itemsJson, adm2);
                        itemsJson += "\",\"adm1\":\""; appendJsonEscapedStr(itemsJson, adm1);
                        itemsJson += "\",\"id\":\"\",\"lat\":" + String(lat, 4) + ",\"lon\":" + String(lon, 4) + "}";
                        outCnt++;
                    }
                    pos = oE + 1;
                }
            };

            String items;
            int cnt = 0;
            float maxPop = 0.0f;
            const bool isCn = hasNonAsciiUtf8(ctx->q);
            // If bare Chinese city name (e.g. "杭州"), query "杭州市" first so the real city appears at top!
            if (isCn && !endsWithUtf8(ctx->q, "市") && !endsWithUtf8(ctx->q, "区") && !endsWithUtf8(ctx->q, "县")) {
                char withShi[56]{};
                snprintf(withShi, sizeof(withShi), "%s市", ctx->q);
                runOm(withShi, items, cnt, maxPop);
            }
            if (cnt < 6) {
                runOm(ctx->q, items, cnt, maxPop);
            }
            if (cnt == 0) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(ctx->q, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    runOm(locBuf, items, cnt, maxPop);
                    if (cnt < 6) runOm(admBuf, items, cnt, maxPop);
                }
            }
            out = "{\"src\":\"om\",\"err\":\"";
            appendJsonEscapedStr(out, errTag);
            out += "\",\"items\":[";
            out += items;
            out += "]}";
        }

        // Copy the finished JSON into the fixed caller buffer (zero heap).
        strncpy(ctx->jsonBuf, out.c_str(), sizeof(ctx->jsonBuf) - 1);
        ctx->jsonBuf[sizeof(ctx->jsonBuf) - 1] = '\0';
    }

    // V3.8.31 #3: atomic hand-off. Only one side (worker or the 504 timeout path)
    // is ever allowed to delete ctx / ctx->done, which kills the double-free race.
    bool needCleanup = false;
    taskENTER_CRITICAL(&ctx->mux);
    if (ctx->abandoned) {
        needCleanup = true;
    } else {
        ctx->workerDone = true;
    }
    taskEXIT_CRITICAL(&ctx->mux);
    if (needCleanup) {
        vSemaphoreDelete(ctx->done);
        delete ctx;
    } else {
        xSemaphoreGive(ctx->done);
    }
    vTaskDelete(nullptr);
}
} // namespace

void WebPortal::handleWxSearch() {
    buzzer_.stop(); // FW-13 P0: silence buzzer before xSemaphoreTake blocking wait
    String q = server_.arg("q");
    q.trim();
    if (q.length() == 0 || !snap_.wifiConnected) {
        server_.send(200, "application/json", "{\"src\":\"none\",\"err\":\"offline_or_empty\",\"items\":[]}");
        return;
    }
    auto* ctx = new (std::nothrow) WxSearchCtx();
    if (!ctx) {
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"oom\",\"items\":[]}");
        return;
    }
    ctx->done = xSemaphoreCreateBinary();
    if (!ctx->done) {
        delete ctx;
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"oom\",\"items\":[]}");
        return;
    }
    strncpy(ctx->q, q.c_str(), sizeof(ctx->q) - 1);
    ctx->q[sizeof(ctx->q) - 1] = '\0';
    ctx->srcMode = server_.hasArg("wxSrc") ? static_cast<uint8_t>(server_.arg("wxSrc").toInt() == 1 ? 1 : 0) : cfg_.weatherSource;

    // V3.8.31 #2: an explicitly supplied host must pass the whitelist -- never fall
    // back to the stored host on failure (that silently masks a typo / probe attempt).
    bool hostExplicit = false;
    if (server_.hasArg("qwHost")) {
        const String reqHost = server_.arg("qwHost");
        if (reqHost.length() > 0) {
            if (!sanitizeQweatherHost(reqHost, ctx->qwHost, sizeof(ctx->qwHost))) {
                vSemaphoreDelete(ctx->done);
                delete ctx;
                server_.send(200, "application/json",
                             "{\"src\":\"none\",\"err\":\"bad_host\",\"items\":[]}");
                return;
            }
            hostExplicit = true;
        }
    }
    if (!hostExplicit) {
        strncpy(ctx->qwHost, cfg_.qweatherHost, sizeof(ctx->qwHost) - 1);
        ctx->qwHost[sizeof(ctx->qwHost) - 1] = '\0';
    }

    const bool keyExplicit = server_.hasArg("qwKey") && server_.arg("qwKey").length() > 0;
    if (keyExplicit) {
        String k = server_.arg("qwKey");
        k.trim();
        strncpy(ctx->qwKey, k.c_str(), sizeof(ctx->qwKey) - 1);
        ctx->qwKey[sizeof(ctx->qwKey) - 1] = '\0';
    } else if (!hostExplicit || strcmp(ctx->qwHost, cfg_.qweatherHost) == 0) {
        // Same host as configured -> it is safe to reuse the locally stored key.
        strncpy(ctx->qwKey, cfg_.qweatherKey, sizeof(ctx->qwKey) - 1);
        ctx->qwKey[sizeof(ctx->qwKey) - 1] = '\0';
    } else {
        // Host changed but no fresh key supplied: NEVER forward the stored secret.
        ctx->qwKey[0] = '\0';
    }

    if (xTaskCreatePinnedToCore(wxSearchTaskEntry, "wx_geo", 14336, ctx, 1, nullptr, 0) != pdPASS) {
        vSemaphoreDelete(ctx->done);
        delete ctx;
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"task_fail\",\"items\":[]}");
        return;
    }

    if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(6000)) == pdTRUE) {
        // V3.8.31 #3: stream straight out of the fixed buffer (ctx stays alive until
        // send() has copied it into the TCP pbuf) -> no heap String, no 2 KB stack copy.
        server_.send(200, "application/json", ctx->jsonBuf);
        vSemaphoreDelete(ctx->done);
        delete ctx;
    } else {
        bool workerFinished = false;
        taskENTER_CRITICAL(&ctx->mux);
        if (ctx->workerDone) {
            workerFinished = true;
        } else {
            ctx->abandoned = true;   // worker will free ctx + done on its way out
        }
        taskEXIT_CRITICAL(&ctx->mux);
        if (workerFinished) {
            // Worker already published workerDone and is about to xSemaphoreGive():
            // drain that token first, then we own the teardown. If the token never
            // arrives the worker is wedged inside give(); deleting the semaphore then
            // would be a use-after-free, so we intentionally leak instead.
            if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(200)) == pdTRUE) {
                vSemaphoreDelete(ctx->done);
                delete ctx;
            }
        }
        server_.send(504, "application/json", "{\"src\":\"none\",\"err\":\"timeout\",\"items\":[]}");
    }
}
