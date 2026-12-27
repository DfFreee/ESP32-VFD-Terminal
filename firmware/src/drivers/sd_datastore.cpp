#include "drivers/sd_datastore.h"
#include <Preferences.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static constexpr const char* FONT_PATH = "/fonts/cn10_gb2312.bin";
static constexpr const char* TODO_PATH = "/data/todos.txt";
static constexpr const char* POMO_PATH = "/data/pomo_log.csv";
static constexpr const char* ENV_PATH  = "/data/env_log.csv";

uint32_t SdDataStore::ymdFromSnap(const SensorSnapshot& snap) {
    return static_cast<uint32_t>(snap.year) * 10000UL +
           static_cast<uint32_t>(snap.month) * 100UL +
           static_cast<uint32_t>(snap.day);
}

// Howard Hinnant civil-to-days algorithm (pure integer, zero TZ issues)
int32_t SdDataStore::daysFromCivil(int y, int m, int d) {
    y -= (m <= 2) ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return static_cast<int32_t>(era) * 146097 + static_cast<int32_t>(doe) - 719468;
}

int32_t SdDataStore::ymdToDays(uint32_t ymd) {
    const int y = static_cast<int>(ymd / 10000UL);
    const int m = static_cast<int>((ymd / 100UL) % 100UL);
    const int d = static_cast<int>(ymd % 100UL);
    if (y < 2020 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
    return daysFromCivil(y, m, d);
}

void SdDataStore::ensureDirs() {
    if (!sdMounted_) return;
    if (!LittleFS.exists("/fonts")) LittleFS.mkdir("/fonts");
    if (!LittleFS.exists("/data"))  LittleFS.mkdir("/data");
}

bool SdDataStore::openFontFile() {
    fontReady_ = false;
    fontCount_ = 0;
    for (int i = 0; i < FONT_CACHE_SIZE; ++i) fontCache_[i].valid = false;
    if (fontFile_) fontFile_.close();
    if (!sdMounted_ || !LittleFS.exists(FONT_PATH)) return false;

    fontFile_ = LittleFS.open(FONT_PATH, FILE_READ);
    if (!fontFile_) return false;
    uint8_t hdr[8]{};
    if (fontFile_.read(hdr, 8) != 8 || memcmp(hdr, "F10B", 4) != 0) {
        fontFile_.close();
        return false;
    }
    const uint32_t cnt = static_cast<uint32_t>(hdr[4]) |
                         (static_cast<uint32_t>(hdr[5]) << 8) |
                         (static_cast<uint32_t>(hdr[6]) << 16) |
                         (static_cast<uint32_t>(hdr[7]) << 24);
    if (cnt == 0 || cnt > 30000 || fontFile_.size() < (8UL + cnt * 22UL)) {
        fontFile_.close();
        return false;
    }
    fontCount_ = cnt;
    fontReady_ = true;
    Serial.printf("[STORE] SD GB2312 CN10 font ready: %lu glyphs (%lu KB)\n",
                  static_cast<unsigned long>(cnt),
                  static_cast<unsigned long>(fontFile_.size() / 1024));
    return true;
}

void SdDataStore::closeFontForUpload() {
    fontReady_ = false;
    if (fontFile_) fontFile_.close();
}

bool SdDataStore::reloadFont(SensorSnapshot& snap) {
    ensureDirs();
    const bool ok = openFontFile();
    snap.sdFontReady = ok;
    return ok;
}

bool SdDataStore::lookupExtCn10(uint16_t cp, uint16_t outRows[10]) {
    if (!fontReady_ || !fontFile_ || fontCount_ == 0) return false;

    // 1. Check 64-entry RAM cache first (<1 us, zero SPI traffic; includes negative cache for P1-14!)
    for (int i = 0; i < FONT_CACHE_SIZE; ++i) {
        if (fontCache_[i].valid && fontCache_[i].cp == cp) {
            if (!fontCache_[i].found) return false;
            memcpy(outRows, fontCache_[i].rows, sizeof(uint16_t) * 10);
            return true;
        }
    }

    // 2. Binary search sorted 22-byte records in /fonts/cn10_gb2312.bin
    int32_t lo = 0;
    int32_t hi = static_cast<int32_t>(fontCount_) - 1;
    uint8_t rec[22];
    while (lo <= hi) {
        const int32_t mid = (lo + hi) >> 1;
        if (!fontFile_.seek(8UL + static_cast<uint32_t>(mid) * 22UL)) return false;
        if (fontFile_.read(rec, 22) != 22) return false;
        const uint16_t midCp = static_cast<uint16_t>(rec[0] | (static_cast<uint16_t>(rec[1]) << 8));
        if (midCp == cp) {
            for (int r = 0; r < 10; ++r) {
                outRows[r] = static_cast<uint16_t>(rec[2 + r * 2] | (static_cast<uint16_t>(rec[3 + r * 2]) << 8));
            }
            FontCacheEntry& slot = fontCache_[fontCacheCursor_];
            fontCacheCursor_ = static_cast<uint8_t>((fontCacheCursor_ + 1) % FONT_CACHE_SIZE);
            slot.cp = cp;
            slot.valid = true;
            slot.found = true;
            memcpy(slot.rows, outRows, sizeof(uint16_t) * 10);
            return true;
        }
        if (midCp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    // P1-14: negative-cache miss so non-GB2312 chars (kana/emoji) don't storm SD SPI at 15 FPS
    FontCacheEntry& miss = fontCache_[fontCacheCursor_];
    fontCacheCursor_ = static_cast<uint8_t>((fontCacheCursor_ + 1) % FONT_CACHE_SIZE);
    miss.cp = cp;
    miss.valid = true;
    miss.found = false;
    return false;
}

bool SdDataStore::begin(bool sdMounted, SensorSnapshot& snap) {
    sdMounted_ = sdMounted;
    ensureDirs();
    openFontFile();
    loadTodos();
    const uint32_t today = ymdFromSnap(snap);
    loadPomoStats(today);
    loadEnvHistoryTail();
    syncSnapshotSummary(snap);
    return true;
}

void SdDataStore::syncSnapshotSummary(SensorSnapshot& snap) const {
    snap.sdFontReady = fontReady_;
    snap.todayPomoMin = todayPomoMin_;
    snap.todayPomoRounds = todayPomoRounds_;
    snap.todoTotalCount = static_cast<uint8_t>(todoCount_);
    snap.todoPendingCount = static_cast<uint8_t>(pendingTodoCount());
}

int SdDataStore::pendingTodoCount() const {
    int c = 0;
    for (int i = 0; i < todoCount_; ++i) {
        if (!todos_[i].done) c++;
    }
    return c;
}

static void trimIncompleteUtf8(char* s, size_t len) {
    if (!s || len == 0) return;
    size_t n = len;
    // Walk back past any trailing continuation bytes (10xxxxxx)
    size_t cont = 0;
    while (n > 0 && (static_cast<uint8_t>(s[n - 1]) & 0xC0u) == 0x80u) {
        n--;
        cont++;
    }
    if (n == 0) {
        s[0] = '\0';
        return;
    }
    const uint8_t lead = static_cast<uint8_t>(s[n - 1]);
    if (lead < 0x80u) {
        // ASCII followed by stray continuation bytes
        if (cont > 0) s[n] = '\0';
        return;
    }
    size_t expected = 0;
    if ((lead & 0xE0u) == 0xC0u) expected = 2;
    else if ((lead & 0xF0u) == 0xE0u) expected = 3;
    else if ((lead & 0xF8u) == 0xF0u) expected = 4;
    if (expected == 0 || (cont + 1u) < expected) {
        s[n - 1] = '\0';
    } else if ((cont + 1u) > expected) {
        s[n - 1 + expected] = '\0';
    }
}

static void sanitizeTodoText(const char* src, char* dst, size_t cap) {
    if (!dst || cap == 0) return;
    size_t j = 0;
    if (src) {
        for (size_t i = 0; src[i] != '\0' && j + 1 < cap; ++i) {
            const char c = src[i];
            if (c == '\r' || c == '\n' || c == '|') dst[j++] = ' ';
            else dst[j++] = c;
        }
    }
    dst[j] = '\0';
    trimIncompleteUtf8(dst, j);
}

void SdDataStore::loadTodos() {
    todoCount_ = 0;
    nextTodoId_ = 1;

    if (sdMounted_ && LittleFS.exists(TODO_PATH)) {
        File f = LittleFS.open(TODO_PATH, FILE_READ);
        if (f) {
            while (f.available() && todoCount_ < MAX_TODOS) {
                String line = f.readStringUntil('\n');
                line.trim();
                if (line.length() < 8) continue;
                int p1 = line.indexOf('|');
                int p2 = (p1 >= 0) ? line.indexOf('|', p1 + 1) : -1;
                int p3 = (p2 >= 0) ? line.indexOf('|', p2 + 1) : -1;
                int p4 = (p3 >= 0) ? line.indexOf('|', p3 + 1) : -1;
                int p5 = (p4 >= 0) ? line.indexOf('|', p4 + 1) : -1;
                int p6 = (p5 >= 0) ? line.indexOf('|', p5 + 1) : -1;
                if (p6 < 0) continue;

                TodoItem& it = todos_[todoCount_];
                it.id = static_cast<uint16_t>(line.substring(0, p1).toInt());
                if (it.id == 0) it.id = nextTodoId_;
                if (it.id >= nextTodoId_) {
                    nextTodoId_ = static_cast<uint16_t>(it.id + 1);
                    if (nextTodoId_ == 0) nextTodoId_ = 1;
                }
                const int hr = line.substring(p1 + 1, p2).toInt();
                const int mn = line.substring(p2 + 1, p3).toInt();
                it.hour = (hr >= 0 && hr <= 23) ? static_cast<uint8_t>(hr) : 255;
                it.minute = (mn >= 0 && mn <= 59) ? static_cast<uint8_t>(mn) : 0;
                it.repeatDaily = (line.substring(p3 + 1, p4).toInt() != 0) ? 1 : 0;
                it.done = (line.substring(p4 + 1, p5).toInt() != 0) ? 1 : 0;
                it.lastFiredYmd = static_cast<uint32_t>(strtoul(line.substring(p5 + 1, p6).c_str(), nullptr, 10));
                sanitizeTodoText(line.substring(p6 + 1).c_str(), it.text, sizeof(it.text));
                if (it.text[0] != '\0') todoCount_++;
            }
            f.close();
            Serial.printf("[STORE] Loaded %d todos from SD\n", todoCount_);
            return;
        }
    }

    // Fallback: load from NVS if SD not mounted
    Preferences p;
    if (p.begin("vfd_term", true)) {
        const size_t sz = p.getBytesLength("todos");
        if (sz > 0 && sz <= sizeof(todos_) && (sz % sizeof(TodoItem)) == 0) {
            p.getBytes("todos", todos_, sz);
            todoCount_ = static_cast<int>(sz / sizeof(TodoItem));
            for (int i = 0; i < todoCount_; ++i) {
                todos_[i].text[sizeof(todos_[i].text) - 1] = '\0';
                if (todos_[i].id >= nextTodoId_) {
                    nextTodoId_ = static_cast<uint16_t>(todos_[i].id + 1);
                    if (nextTodoId_ == 0) nextTodoId_ = 1;
                }
            }
        }
        p.end();
    }
}

void SdDataStore::saveTodos() {
    if (sdMounted_) {
        ensureDirs();
        if (LittleFS.exists(TODO_PATH)) LittleFS.remove(TODO_PATH);
        File f = LittleFS.open(TODO_PATH, FILE_WRITE);
        if (f) {
            for (int i = 0; i < todoCount_; ++i) {
                const TodoItem& it = todos_[i];
                f.printf("%u|%u|%u|%u|%u|%lu|%s\n",
                         static_cast<unsigned>(it.id),
                         static_cast<unsigned>(it.hour),
                         static_cast<unsigned>(it.minute),
                         static_cast<unsigned>(it.repeatDaily),
                         static_cast<unsigned>(it.done),
                         static_cast<unsigned long>(it.lastFiredYmd),
                         it.text);
            }
            f.close();
        }
    }
    // Also persist compact copy in NVS (<= 720 B) so bare board without SD survives reboot
    Preferences p;
    if (p.begin("vfd_term", false)) {
        if (todoCount_ > 0) {
            p.putBytes("todos", todos_, static_cast<size_t>(todoCount_) * sizeof(TodoItem));
        } else {
            p.remove("todos");
        }
        p.end();
    }
}

bool SdDataStore::addTodo(const char* text, uint8_t hour, uint8_t minute, bool repeatDaily, SensorSnapshot& snap) {
    if (!text || text[0] == '\0') return false;
    if (todoCount_ >= MAX_TODOS) {
        // Evict oldest completed item if full
        int evict = -1;
        for (int i = 0; i < todoCount_; ++i) {
            if (todos_[i].done) { evict = i; break; }
        }
        if (evict < 0) return false;
        for (int i = evict; i + 1 < todoCount_; ++i) todos_[i] = todos_[i + 1];
        todoCount_--;
    }
    TodoItem& it = todos_[todoCount_++];
    memset(&it, 0, sizeof(it));
    it.id = nextTodoId_++;
    if (nextTodoId_ == 0) nextTodoId_ = 1;
    it.hour = (hour <= 23) ? hour : 255;
    it.minute = (minute <= 59) ? minute : 0;
    it.repeatDaily = repeatDaily ? 1 : 0;
    it.done = 0;
    it.lastFiredYmd = 0;
    sanitizeTodoText(text, it.text, sizeof(it.text));
    if (it.text[0] == '\0') {
        todoCount_--;
        return false;
    }
    saveTodos();
    syncSnapshotSummary(snap);
    return true;
}

bool SdDataStore::toggleTodo(uint16_t id, SensorSnapshot& snap) {
    for (int i = 0; i < todoCount_; ++i) {
        if (todos_[i].id == id) {
            todos_[i].done = todos_[i].done ? 0 : 1;
            saveTodos();
            syncSnapshotSummary(snap);
            return true;
        }
    }
    return false;
}

bool SdDataStore::toggleFirstPending(SensorSnapshot& snap) {
    for (int i = 0; i < todoCount_; ++i) {
        if (!todos_[i].done) {
            todos_[i].done = 1;
            saveTodos();
            syncSnapshotSummary(snap);
            return true;
        }
    }
    return false;
}

bool SdDataStore::deleteTodo(uint16_t id, SensorSnapshot& snap) {
    for (int i = 0; i < todoCount_; ++i) {
        if (todos_[i].id == id) {
            for (int j = i; j + 1 < todoCount_; ++j) todos_[j] = todos_[j + 1];
            todoCount_--;
            saveTodos();
            syncSnapshotSummary(snap);
            return true;
        }
    }
    return false;
}

bool SdDataStore::checkDueReminder(const SensorSnapshot& snap, uint8_t lang, char* outBanner, size_t maxLen) {
    if (snap.year < 2024 || todoCount_ == 0 || !outBanner || maxLen < 16) return false;
    const uint32_t secKey = static_cast<uint32_t>(snap.hour) * 3600UL +
                            static_cast<uint32_t>(snap.minute) * 60UL +
                            static_cast<uint32_t>(snap.second);
    if (secKey == lastDueCheckSec_) return false;
    lastDueCheckSec_ = secKey;

    const uint32_t todayYmd = ymdFromSnap(snap);
    for (int i = 0; i < todoCount_; ++i) {
        TodoItem& it = todos_[i];
        if (it.done || it.hour > 23) continue;
        // P1-4: One-shot reminders fire once and never repeat on subsequent days!
        if (!it.repeatDaily && it.lastFiredYmd != 0) continue;
        if (it.hour == snap.hour && it.minute == snap.minute && it.lastFiredYmd != todayYmd) {
            it.lastFiredYmd = todayYmd;
            if (lang == 1) {
                snprintf(outBanner, maxLen, "提醒 %02u:%02u %s",
                         static_cast<unsigned>(it.hour), static_cast<unsigned>(it.minute), it.text);
            } else {
                snprintf(outBanner, maxLen, "TODO %02u:%02u %s",
                         static_cast<unsigned>(it.hour), static_cast<unsigned>(it.minute), it.text);
            }
            saveTodos();
            return true;
        }
    }
    return false;
}

static void appendJsonEsc(String& out, const char* s) {
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        const uint8_t c = *p;
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c >= 0x20) out += static_cast<char>(c);
    }
}

void SdDataStore::formatTodosJson(String& out) const {
    out += "[";
    for (int i = 0; i < todoCount_; ++i) {
        const TodoItem& it = todos_[i];
        if (i > 0) out += ",";
        out += "{\"id\":"; out += String(it.id);
        out += ",\"h\":"; out += String(it.hour);
        out += ",\"m\":"; out += String(it.minute);
        out += ",\"rep\":"; out += (it.repeatDaily ? "true" : "false");
        out += ",\"done\":"; out += (it.done ? "true" : "false");
        out += ",\"text\":\""; appendJsonEsc(out, it.text); out += "\"}";
    }
    out += "]";
}

void SdDataStore::loadPomoStats(uint32_t todayYmd) {
    statsYmd_ = todayYmd;
    todayPomoMin_ = 0;
    todayPomoRounds_ = 0;
    memset(weekPomoMin_, 0, sizeof(weekPomoMin_));
    if (!sdMounted_ || !LittleFS.exists(POMO_PATH)) return;

    const int32_t todayDays = ymdToDays(todayYmd);
    if (todayDays < 0) return;

    File f = LittleFS.open(POMO_PATH, FILE_READ);
    if (!f) return;
    // If file grew very large over years, seek to last 8 KB (more than enough for 7 days!)
    if (f.size() > 8192) {
        f.seek(f.size() - 8192);
        f.readStringUntil('\n');
    }
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        int c = line.indexOf(',');
        if (c < 8) continue;
        const uint32_t ymd = static_cast<uint32_t>(strtoul(line.substring(0, c).c_str(), nullptr, 10));
        const int mins = line.substring(c + 1).toInt();
        if (mins <= 0 || mins > 240) continue;
        const int32_t d = ymdToDays(ymd);
        if (d < 0) continue;
        const int32_t age = todayDays - d;
        if (age >= 0 && age < 7) {
            weekPomoMin_[6 - age] = static_cast<uint16_t>(weekPomoMin_[6 - age] + mins);
            if (age == 0) {
                todayPomoMin_ = static_cast<uint16_t>(todayPomoMin_ + mins);
                if (todayPomoRounds_ < 255) todayPomoRounds_++;
            }
        }
    }
    f.close();
}

void SdDataStore::refreshDailyStats(const SensorSnapshot& snap) {
    if (snap.year < 2024) return;
    const uint32_t today = ymdFromSnap(snap);
    if (today != statsYmd_) {
        loadPomoStats(today);
    }
}

void SdDataStore::recordPomodoro(const SensorSnapshot& snap, uint16_t focusMin) {
    if (focusMin == 0) return;
    const uint32_t today = (snap.year >= 2024) ? ymdFromSnap(snap) : statsYmd_;
    if (today != statsYmd_ && today >= 20240101UL) {
        loadPomoStats(today);
    }
    todayPomoMin_ = static_cast<uint16_t>(todayPomoMin_ + focusMin);
    if (todayPomoRounds_ < 255) todayPomoRounds_++;
    weekPomoMin_[6] = static_cast<uint16_t>(weekPomoMin_[6] + focusMin);

    if (sdMounted_ && today >= 20240101UL) {
        ensureDirs();
        File f = LittleFS.open(POMO_PATH, FILE_APPEND);
        if (f) {
            f.printf("%lu,%u\n", static_cast<unsigned long>(today), static_cast<unsigned>(focusMin));
            f.close();
        }
    }
}

void SdDataStore::loadEnvHistoryTail() {
    envHead_ = 0;
    envCount_ = 0;
    if (!sdMounted_ || !LittleFS.exists(ENV_PATH)) return;
    File f = LittleFS.open(ENV_PATH, FILE_READ);
    if (!f) return;
    if (f.size() > 4096) {
        f.seek(f.size() - 4096);
        f.readStringUntil('\n');
    }
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        int p1 = line.indexOf(',');
        int p2 = (p1 >= 0) ? line.indexOf(',', p1 + 1) : -1;
        int p3 = (p2 >= 0) ? line.indexOf(',', p2 + 1) : -1;
        if (p3 < 0) continue;
        int p4 = line.indexOf(',', p3 + 1);
        EnvSample s{};
        s.roomTempDeci = static_cast<int16_t>(line.substring(p1 + 1, p2).toInt());
        s.roomRhPct = static_cast<uint8_t>(constrain(line.substring(p2 + 1, p3).toInt() / 10, 0, 100));
        s.socTempDeci = static_cast<int16_t>((p4 >= 0 ? line.substring(p3 + 1, p4) : line.substring(p3 + 1)).toInt());
        envHist_[envHead_] = s;
        envHead_ = (envHead_ + 1) % ENV_HIST_MAX;
        if (envCount_ < ENV_HIST_MAX) envCount_++;
    }
    f.close();
}

void SdDataStore::tickEnvLogger(const SensorSnapshot& snap, uint32_t nowMs) {
    // Sample quickly on fresh boot (every 30s until 6 points exist), then every 10 minutes
    const uint32_t ramStep = (envCount_ < 6) ? 30000UL : 600000UL;
    if (lastEnvSampleMs_ != 0 && (nowMs - lastEnvSampleMs_) < ramStep) return;
    if (!snap.ahtOk && snap.socTempC < 1.0f) return;
    lastEnvSampleMs_ = nowMs;

    EnvSample s{};
    s.roomTempDeci = snap.ahtOk ? static_cast<int16_t>(lroundf(snap.tempC * 10.0f)) : static_cast<int16_t>(lroundf(snap.socTempC * 10.0f));
    s.roomRhPct = snap.ahtOk ? static_cast<uint8_t>(constrain(static_cast<int>(lroundf(snap.humidityPct)), 0, 100)) : 0;
    s.socTempDeci = static_cast<int16_t>(lroundf(snap.socTempC * 10.0f));
    envHist_[envHead_] = s;
    envHead_ = (envHead_ + 1) % ENV_HIST_MAX;
    if (envCount_ < ENV_HIST_MAX) envCount_++;

    // Append to SD NAND CSV at most once per 10 minutes to minimize Flash wear
    if (sdMounted_ && (lastEnvSdWriteMs_ == 0 || (nowMs - lastEnvSdWriteMs_) >= 600000UL)) {
        lastEnvSdWriteMs_ = nowMs;
        ensureDirs();
        File f = LittleFS.open(ENV_PATH, FILE_APPEND);
        if (f) {
            const uint32_t ep = static_cast<uint32_t>(time(nullptr));
            const int16_t outDeci = snap.weatherOk ? static_cast<int16_t>(lroundf(snap.weatherTempC * 10.0f)) : -999;
            f.printf("%lu,%d,%d,%d,%d\n",
                     static_cast<unsigned long>(ep),
                     static_cast<int>(s.roomTempDeci),
                     static_cast<int>(s.roomRhPct) * 10,
                     static_cast<int>(s.socTempDeci),
                     static_cast<int>(outDeci));
            f.close();
        }
    }
}

const SdDataStore::EnvSample& SdDataStore::envHistAt(int oldestIdx) const {
    static const EnvSample ZERO{};
    if (envCount_ <= 0 || oldestIdx < 0 || oldestIdx >= envCount_) return ZERO;
    const int start = (envHead_ - envCount_ + ENV_HIST_MAX) % ENV_HIST_MAX;
    return envHist_[(start + oldestIdx) % ENV_HIST_MAX];
}
