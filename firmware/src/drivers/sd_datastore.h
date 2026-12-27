#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include "app_config.h"

// ============================================================================
// V3.8.20 SD NAND Practical Data Hub & Full Offline GB2312 CN10 Font Engine
//   - /fonts/cn10_gb2312.bin : Binary-searched full 10x10 CN font + 64-slot RAM cache
//   - /data/todos.txt        : Scheduled Todo reminders (fallback NVS if SD absent)
//   - /data/pomo_log.csv     : Daily Pomodoro focus ledger (today + 7-day bar chart)
//   - /data/env_log.csv      : 24h indoor AHT20 / SoC / outdoor black-box history
// ============================================================================
class SdDataStore {
public:
    static constexpr int MAX_TODOS = 12;
    static constexpr int ENV_HIST_MAX = 48;
    static constexpr int FONT_CACHE_SIZE = 64;

    struct TodoItem {
        uint16_t id = 0;
        uint8_t  hour = 255;       // 0..23 scheduled alarm, 255 = display only
        uint8_t  minute = 0;       // 0..59
        uint8_t  repeatDaily = 0;  // 0=once, 1=daily
        uint8_t  done = 0;         // 0=pending, 1=completed
        uint32_t lastFiredYmd = 0; // YYYYMMDD dedupe guard
        char     text[48]{};       // UTF-8 title
    };

    struct EnvSample {
        int16_t roomTempDeci = 0; // 0.1 C
        uint8_t roomRhPct = 0;    // 0..100
        int16_t socTempDeci = 0;  // 0.1 C
    };

    bool begin(bool sdMounted, SensorSnapshot& snap);

    // Offline GB2312 Font Engine (0 B ESP32 Flash, <1 us cache hit)
    bool lookupExtCn10(uint16_t cp, uint16_t outRows[10]);
    bool fontReady() const { return fontReady_; }
    uint32_t fontGlyphCount() const { return fontCount_; }
    void closeFontForUpload();
    bool reloadFont(SensorSnapshot& snap);

    // Todo CRUD + Scheduled Reminder Checker
    int todoCount() const { return todoCount_; }
    const TodoItem& todoAt(int idx) const { return todos_[idx]; }
    int pendingTodoCount() const;
    bool addTodo(const char* text, uint8_t hour, uint8_t minute, bool repeatDaily, SensorSnapshot& snap);
    bool toggleTodo(uint16_t id, SensorSnapshot& snap);
    bool deleteTodo(uint16_t id, SensorSnapshot& snap);
    bool toggleFirstPending(SensorSnapshot& snap);
    bool checkDueReminder(const SensorSnapshot& snap, uint8_t lang, char* outBanner, size_t maxLen);
    void formatTodosJson(String& out) const;

    // Pomodoro Focus Ledger (Today + Last 7 Days)
    void recordPomodoro(const SensorSnapshot& snap, uint16_t focusMin);
    void refreshDailyStats(const SensorSnapshot& snap);
    uint16_t todayPomoMin() const { return todayPomoMin_; }
    uint8_t todayPomoRounds() const { return todayPomoRounds_; }
    const uint16_t* weekPomoMin() const { return weekPomoMin_; } // [0]=6d ago .. [6]=today

    // Environment Black-Box History (24h Room Temp/RH + SoC)
    void tickEnvLogger(const SensorSnapshot& snap, uint32_t nowMs);
    int envHistCount() const { return envCount_; }
    const EnvSample& envHistAt(int oldestIdx) const;

    void syncSnapshotSummary(SensorSnapshot& snap) const;

private:
    struct FontCacheEntry {
        uint16_t cp = 0;
        bool valid = false;
        bool found = false;
        uint16_t rows[10]{};
    };

    static uint32_t ymdFromSnap(const SensorSnapshot& snap);
    static int32_t daysFromCivil(int y, int m, int d);
    static int32_t ymdToDays(uint32_t ymd);

    void ensureDirs();
    bool openFontFile();
    void loadTodos();
    void saveTodos();
    void loadPomoStats(uint32_t todayYmd);
    void loadEnvHistoryTail();

    bool sdMounted_ = false;

    // External GB2312 binary font state
    File fontFile_;
    bool fontReady_ = false;
    uint32_t fontCount_ = 0;
    FontCacheEntry fontCache_[FONT_CACHE_SIZE]{};
    uint8_t fontCacheCursor_ = 0;

    // Todos
    TodoItem todos_[MAX_TODOS]{};
    int todoCount_ = 0;
    uint16_t nextTodoId_ = 1;
    uint32_t lastDueCheckSec_ = 0xFFFFFFFFUL;

    // Pomodoro daily & 7-day stats
    uint32_t statsYmd_ = 0;
    uint16_t todayPomoMin_ = 0;
    uint8_t todayPomoRounds_ = 0;
    uint16_t weekPomoMin_[7]{};

    // Environment ring buffer
    EnvSample envHist_[ENV_HIST_MAX]{};
    int envHead_ = 0;
    int envCount_ = 0;
    uint32_t lastEnvSampleMs_ = 0;
    uint32_t lastEnvSdWriteMs_ = 0;
};
