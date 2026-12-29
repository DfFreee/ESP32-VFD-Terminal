#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// FW-19: main ring converges to 5 pages (INBOX moved to SW2 double-click special page);
// DEPRECATED_UNUSED/BADAPPLE/PIXEL_WASH plus LAB3D/MUSICBOX/LABGAME remain independent AppIds.
static constexpr uint8_t MAIN_APP_COUNT = 5;

enum class AppId : uint8_t {
    CLOCK      = 0,  // 0. 时序终端 / 天气时钟（开机默认页）
    DEPRECATED_UNUSED = 1, // FW-11: reserved deprecated id 1 (NVS pageOrder numbering); always falls back to CLOCK
    AUDIO      = 2,  // 1. 声学监测 / 音频监测
    PCMON      = 3,  // 2. 主机遥测 / 性能监测
    BADAPPLE   = 4,  // lab: 复古视频
    POMODORO   = 5,  // 4. 专注计时 / 番茄专注
    DASHBOARD  = 6,  // 5. 系统自检 / 硬件自检
    PIXEL_WASH = 7,  // lab: 护屏洗屏
    BRIEFING   = 8,  // 每日档案 / 日常简报（仅时钟页左滑进入）
    INBOX      = 9,  // 3. 讯息调度 / 通知中心（SW2 双击特殊页）
    LAB3D      = 10, // lab: 3D 线框 & BAM 实验室
    MUSICBOX   = 11, // lab: 8-bit 音乐盒
    LABGAME    = 12, // lab: 宽屏拨轮小游戏
    COUNT      = 13
};

// FW-19 default 5-slot main-ring order: CLOCK, AUDIO, PCMON, POMODORO, DASHBOARD
// (AppId::INBOX=9 is kept reserved as a global SW2 double-click special page, not a main-ring page.)
static constexpr uint8_t V4_MAIN_RING[MAIN_APP_COUNT] = {
    static_cast<uint8_t>(AppId::CLOCK),
    static_cast<uint8_t>(AppId::AUDIO),
    static_cast<uint8_t>(AppId::PCMON),
    static_cast<uint8_t>(AppId::POMODORO),
    static_cast<uint8_t>(AppId::DASHBOARD)
};

static inline bool isMainRingApp(uint8_t id) {
    for (uint8_t i = 0; i < MAIN_APP_COUNT; ++i) {
        if (V4_MAIN_RING[i] == id) return true;
    }
    return false;
}

// FW-20: theme-aware page naming (Rhine scientific archive catalogue vs M3E rounded).
// uiTheme == 1 selects Rhine names; 0 selects M3E names. Off-ring lab apps keep shared names.
inline const char* appIdName(AppId id, uint8_t lang = 0, uint8_t uiTheme = 0) {
    if (uiTheme == 1) {
        if (lang == 1) {
            switch (id) {
                case AppId::CLOCK:      return "时序终端";
                case AppId::AUDIO:      return "声学监测";
                case AppId::PCMON:      return "主机遥测";
                case AppId::POMODORO:   return "专注计时";
                case AppId::DASHBOARD:  return "系统自检";
                case AppId::BRIEFING:   return "每日档案";
                case AppId::INBOX:      return "讯息调度";
                case AppId::BADAPPLE:   return "复古视频";
                case AppId::PIXEL_WASH: return "护屏洗屏";
                case AppId::LAB3D:      return "3D 线框实验室";
                case AppId::MUSICBOX:   return "8-bit 音乐盒";
                case AppId::LABGAME:    return "宽屏小游戏";
                default:                return "未知";
            }
        }
        switch (id) {
            case AppId::CLOCK:      return "CHRONO";
            case AppId::AUDIO:      return "ACOUSTICS";
            case AppId::PCMON:      return "TELEMETRY";
            case AppId::POMODORO:   return "FOCUS TIMER";
            case AppId::DASHBOARD:  return "DIAGNOSTICS";
            case AppId::BRIEFING:   return "DAILY ARCHIVE";
            case AppId::INBOX:      return "DISPATCH";
            case AppId::BADAPPLE:   return "RETRO VIDEO";
            case AppId::PIXEL_WASH: return "PIXEL WASH";
            case AppId::LAB3D:      return "3D WIREFRAME LAB";
            case AppId::MUSICBOX:   return "8-BIT MUSIC BOX";
            case AppId::LABGAME:    return "WIDE MINI GAME";
            default:                return "UNKNOWN";
        }
    }
    if (lang == 1) {
        switch (id) {
            case AppId::CLOCK:      return "天气时钟";
            case AppId::AUDIO:      return "音频监测";
            case AppId::PCMON:      return "性能监测";
            case AppId::BADAPPLE:   return "复古视频";
            case AppId::POMODORO:   return "番茄专注";
            case AppId::DASHBOARD:  return "硬件自检";
            case AppId::PIXEL_WASH: return "护屏洗屏";
            case AppId::BRIEFING:   return "日常简报";
            case AppId::INBOX:      return "通知中心";
            case AppId::LAB3D:      return "3D 线框实验室";
            case AppId::MUSICBOX:   return "8-bit 音乐盒";
            case AppId::LABGAME:    return "宽屏小游戏";
            default:                return "未知";
        }
    }
    switch (id) {
        case AppId::CLOCK:      return "WEATHER CLOCK";
        case AppId::AUDIO:      return "AUDIO";
        case AppId::PCMON:      return "PC MONITOR";
        case AppId::BADAPPLE:   return "RETRO VIDEO";
        case AppId::POMODORO:   return "POMODORO";
        case AppId::DASHBOARD:  return "DIAGNOSTICS";
        case AppId::PIXEL_WASH: return "PIXEL WASH";
        case AppId::BRIEFING:   return "BRIEFING";
        case AppId::INBOX:      return "INBOX";
        case AppId::LAB3D:      return "3D WIREFRAME LAB";
        case AppId::MUSICBOX:   return "8-BIT MUSIC BOX";
        case AppId::LABGAME:    return "WIDE MINI GAME";
        default:                return "UNKNOWN";
    }
}

// NVS schema version: bump this + add a migration branch in main.cpp::loadSettings() on any layout change.
// v16 (FW-02): appended manualBrightLevel (B-scheme 1..10) + autoMinBright/autoMaxBright (0..500).
// v17 (FW-04): buzzer_volume upgraded to 0/1..8 (old 0..3 migrated safely).
// v18 (FW-05): main ring pageOrder converged to V4 6 slots (first 6 used, CLOCK pinned 0).
// v19 (FW-10): appended Bilibili native follower fetch config tail (biliUid/biliEnabled/biliIntervalMin/biliCardSlot); v18 prefix stays byte-identical.
// v20 (FW-12): appended unified 12H/24H clock format switch (clock24h) for all 3 clock dials; v19 prefix stays byte-identical.
// v21 (FW-17): appended Lone Trail dual-UI tail (uiTheme/pageAnimMode/rhineBootAnim) after clock24h; v20 prefix stays 100% byte-readable.
// v22 (FW-24): official PCB1 V2.2 WS-001 wheel direction calibration (wheelSwapLR default 1 -> 0); layout identical to v21.
// v24 (FW-35): true 4-level BAM hardware grayscale (grayMode).
// v25 (FW-43): appended neon tube FX preferences tail (bootSfxEn/ballastAgingEn/ballastAgingFreq); v24 prefix stays byte-identical.
// v26 (FW-44): appended wakeAnimMode (0=soft spark 320ms default, 1=crisp neon ignition 680ms); v25 prefix stays byte-identical.
constexpr uint16_t SETTINGS_SCHEMA_VERSION = 27;

// Buzzer 9-channel trigger mask (NVS v27, default 0x01FF = all enabled)
constexpr uint16_t BZM_WHEEL_CLICK = (1u << 0);
constexpr uint16_t BZM_BOOT_CHORD  = (1u << 1);
constexpr uint16_t BZM_TUBE_ARC    = (1u << 2);
constexpr uint16_t BZM_THUNDER     = (1u << 3);
constexpr uint16_t BZM_UI_TRANS    = (1u << 4);
constexpr uint16_t BZM_POMODORO    = (1u << 5);
constexpr uint16_t BZM_REMINDER    = (1u << 6);
constexpr uint16_t BZM_NOTIFY      = (1u << 7);
constexpr uint16_t BZM_LAB_GAME    = (1u << 8);
constexpr uint16_t BZM_ALL         = 0x01FFu;
constexpr uint16_t BZM_IMPORTANT   = (BZM_POMODORO | BZM_REMINDER | BZM_NOTIFY);

static inline bool isValidBiliUidStr(const char* s) {
    if (!s) return false;
    const size_t n = strlen(s);
    if (n < 1 || n > 15) return false;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

// FW-02 B-scheme manual brightness: 10 perceptually even steps mapped into 0..500.
static constexpr uint16_t MANUAL_BRIGHT_LUT[10] = {15, 35, 65, 105, 155, 210, 275, 345, 420, 500};
static constexpr uint8_t MANUAL_BRIGHT_LEVELS = 10;

static inline uint16_t brightnessLevelToValue(uint8_t level) {
    if (level < 1) level = 1;
    if (level > MANUAL_BRIGHT_LEVELS) level = MANUAL_BRIGHT_LEVELS;
    return MANUAL_BRIGHT_LUT[level - 1];
}

// Nearest B-scheme level (1..10) for an arbitrary 0..500 target.
static inline uint8_t brightnessValueToLevel(uint16_t value) {
    if (value > 500) value = 500;
    uint8_t best = 1;
    int bestDiff = 100000;
    for (uint8_t i = 0; i < MANUAL_BRIGHT_LEVELS; ++i) {
        int d = static_cast<int>(value) - static_cast<int>(MANUAL_BRIGHT_LUT[i]);
        if (d < 0) d = -d;
        if (d < bestDiff) {
            bestDiff = d;
            best = static_cast<uint8_t>(i + 1);
        }
    }
    return best;
}

struct DeviceSettings {
    uint16_t version;         // Settings schema version (== SETTINGS_SCHEMA_VERSION)
    char wifiSsid[33];
    char wifiPass[65];
    char hostname[25];
    char ntpServer[48];
    int32_t tzOffsetSec;      // Default +8*3600 (UTC+8 Beijing)

    // V4.0 (Schema v15): GP1247AI 0xA0 dimming, 0..500 hard-capped at 500.
    uint16_t vfd_brightness;  // 0..500 target mirrored from manualBrightLevel (default 210 = level 6)
    uint8_t minBrightness;    // DEPRECATED v15 LDR 8-step lower bound (kept for binary layout compat)
    uint8_t maxBrightness;    // DEPRECATED v15 LDR 8-step upper bound (kept for binary layout compat)
    bool autoBrightness;      // True: GL5528 500-level continuous auto brightness

    bool radarSleepEnabled;   // True: auto power-save VFD via safe dual-pin state machine
    uint16_t radarTimeoutSec; // Default 120s absence before sleep
    bool burnInShiftEnabled;  // True: +/-2px periodic shift in static views

    uint8_t defaultApp;       // Cast to AppId
    uint8_t clockStyle;       // FW-12: 0=3-Layer Weather, 1=Giant Minimal, 2=Dual Climate (old NVS >2 -> 0)
    char videoFile[64];       // Default "/video/badapple.vfdv"

    // V3.0 Bilingual System UI & Pomodoro Settings
    uint8_t language;         // 0=English, 1=简体中文 (10x10 Fusion Pixel)
    uint8_t pomoPreset;       // 0=CLASSIC(25/5), 1=FLOW(50/10), 2=WARMUP(15/3->25/5), 3=EXAM(90/20), 4=CUSTOM
    uint8_t pomoStyle;        // 0=SchemeA(Ring+Glass), 1=SchemeB(BigGlass), 2=SchemeB+(BigGlass+SlimLine)
    uint8_t pomoFocusMin;     // 5..95 (default 25)
    uint8_t pomoShortMin;     // 1..30 (default 5)
    uint8_t pomoLongMin;      // 5..60 (default 15)
    uint8_t pomoRounds;       // 2..6 cycles before long break (default 4)
    uint8_t pomoWarmupRounds; // 1..3 warmup rounds before auto-upgrade to 25/5 (default 2)
    bool pomoWarmupAutoStep;  // True: WARMUP graduates into CLASSIC 25/5 after warmup rounds
    bool pomoAutoNext;        // False (default): wait for OK click at 00:00; True: auto flip & continue
    bool pomoConfigured;      // False until user completes first-time preset selection

    // V3.2 legacy NVS-layout fields (deprecated app removed; kept for binary compatibility)
    bool oceanAutoWave;       // False (default): dead-calm unless tilted/shaken; True: gentle desk swell
    bool oceanRealTide;       // True (default): real M2 lunar semi-diurnal tide + spring/neap volume
    int16_t oceanTideOffsetMin; // Coastal high-tide phase offset in minutes (-360..+360)

    // V3.4 LAN Compute Offload Host (optional LAN host) + Auto Failover
    bool offloadEnabled;      // True (default): accept LAN offload frames; auto-fallback in 1.5s
    char offloadHost[48];     // Default "" (hostname or IPv4 configured by user)

    // V3.7 Outdoor Weather Clock City Configuration (Open-Meteo keyless plain-HTTP)
    char weatherCity[32];     // Default "上海" (supports Chinese & English city names)
    float weatherLat;         // Default 31.23 (Shanghai)
    float weatherLon;         // Default 121.47 (Shanghai)

    // V3.8.19 Custom Page Order (WebUI editable, Retro Video last by default) + Weather Demo Mode
    // FW-19: first MAIN_APP_COUNT(5) slots are the live main-ring order (INBOX removed)
    // (CLOCK pinned at 0); trailing slots kept zero for binary layout compatibility.
    uint8_t pageOrder[8];     // V4 permutation of V4_MAIN_RING in slots 0..5
    uint8_t weatherDemo;      // 0..21 = live/off/20 demo weather+wind presets (FW-09 table)

    // V3.8.23 Dual-Engine Weather: QWeather Primary (和风天气) + Precision Open-Meteo Fallback
    uint8_t weatherSource;    // 0=Auto(QWeather Primary + Open-Meteo Fallback), 1=Open-Meteo Only
    char qweatherHost[64];    // Per-user QWeather API Host (e.g. "xxxxxx.re.qweatherapi.com", no https://)
    char qweatherKey[48];     // QWeather API KEY (X-QW-Api-Key header)
    char qweatherLocId[16];   // Optional cached QWeather LocationID (e.g. "101121401"); empty -> lon,lat

    // V3.8.25 VFD Tube Physical State Machine (VfdTubeFx) & Aged Ballast Preferences
    uint8_t tubeFxEnabled   = 1; // 0=关闭总特效, 1=开启
    uint8_t tubeIgniteStyle = 2; // FW-12 aligned: 0=关闭(秒亮), 1=柔和(CRISP慢), 2=标准(HARD), 3=凌厉(快CRISP)
    uint8_t tubeSleepStyle  = 1; // 0=直接熄灭, 1=方案A高压余晖淡出(默认)
    uint8_t tubeAgedBallast = 1; // 0=关闭(健康), 1=轻微(15~30s,默认), 2=明显(6~12s)

    // V3.8.26 Hardware Bring-up: Wheel L/R Swap (IMU fields removed in V4.0 / v15)
    uint8_t wheelSwapLR     = 0;     // 0=正常(适配正式版PCB1 V2.2 WS-001), 1=反转左右

    // V4.0 FW-01/04 (NVS v15/v17): buzzer 0/1..8 acoustic levels (default 5)
    uint8_t  buzzer_volume  = 5;     // 0=静音, 1..8=声学 permille 档位（默认 5）
    bool     buzzer_click   = true;  // 拨轮点击音
    bool     dnd_mute       = false; // 勿扰静音（SW2 切换）
    uint16_t sit_remind_min = 45;    // 雷达连续在席久坐提醒分钟（0=关闭）
    bool     bam_lab_mode   = false; // 4 级 BAM 实验室测试开关

    // V3.8.27 Radar Dormitory Max Effective Distance Gate (0=unlimited, 40..600 cm)
    uint16_t radarMaxDistCm = 0;     // 0=不限距离, 70..1000=宿舍有效距离上限(cm)

    // V3.8.28 Configurable daily focus goal for Minus-One rings & 7D bar chart (15..600 min)
    uint16_t pomoDailyGoalMin = 120; // 15..600 min daily focus goal for Minus-One rings & 7D bar chart

    // V3.8.30 Microclimate AHT20 thermal-drift compensation (NVS Schema v14)
    int16_t  ahtTempOffDeci  = 0;    // Fixed temp offset in 0.1 C (-100..+100 -> -10.0..+10.0 C)
    int8_t   ahtRhOffPct     = 0;    // Fixed RH offset in % (-20..+20%)
    uint8_t  ahtAutoComp     = 1;    // 0=raw only, 1=apply offset + dynamic SoC/VFD thermal comp + Magnus RH
    uint16_t ahtSocKPermille = 0;    // Dynamic SoC coupling k_soc in 0.001 (0..300)
    uint8_t  ahtBriKCent     = 0;    // Dynamic VFD brightness coupling k_vfd in 0.01 C/step (0..50)

    // V4.0 FW-02 (Schema v16) — appended at the tail so the v15 binary prefix stays readable.
    uint8_t  manualBrightLevel = 6;  // 1..10 B-scheme level (default 6 -> 210)
    uint16_t autoMinBright     = 20; // 0..500 GL5528 auto lower bound
    uint16_t autoMaxBright     = 480;// 0..500 GL5528 auto upper bound

    // V4.0 FW-10 (Schema v19) — appended at the very tail so v18 binary prefix stays 100% readable.
    char     biliUid[16]        = "";    // numeric UID 1..15 digits, user-configured (empty = disabled)
    bool     biliEnabled        = false; // native ESP32 low-frequency HTTPS task
    uint16_t biliIntervalMin    = 10;           // 1..1440 minutes (default 10m anti-412)
    uint8_t  biliCardSlot       = 1;            // bind CustomCardStore slot 0..3 (default slot 1)

    // V4.0 FW-12 (Schema v20) — appended at the very tail so v19 binary prefix stays 100% readable.
    bool     clock24h           = true;          // true=24H (default), false=12H AM/PM; unified for all 3 clock dials

    // V4.0 FW-17 (Schema v21) — appended at the very tail so v20 binary prefix stays 100% readable.
    uint8_t  uiTheme            = 0;     // 0=M3E 现代圆润(默认), 1=孤星 LONE TRAIL 莱茵测控
    uint8_t  pageAnimMode       = 2;     // 0=关闭, 1=精简, 2=完整(方向视差+落地微暗号,默认2)
    bool     rhineBootAnim      = true;  // 孤星主题下通电开机播放莱茵 ∞(+/-) 开场动画

    // V4.0 FW-31 (Schema v23) — appended at the very tail so v22 binary prefix stays 100% readable.
    uint8_t  summaryLayout      = 0;               // 0=双卡并排(2页×2卡), 1=上下双栏(2页×2卡), 2=单卡巨幕(4页×1卡)
    uint8_t  summaryOrder[4]    = {0, 1, 2, 3};    // 无重复排列 0..3，决定 05/06 摘要双卡分组与顺序

    // V4.0 FW-35 (Schema v24) — true 4-level BAM hardware grayscale (74.7 Hz @ VFD_INT=224 Hz)
    uint8_t  grayMode           = 1;               // 0=1-BIT 60FPS, 1=4-GRAY 75Hz (default 1)

    // V4.0 FW-43 (Schema v25) — neon tube physical FX user preferences (zero-loss tail)
    bool     bootSfxEn          = true;            // true=play arc SFX on cold-start / FX:COLDSTART
    bool     ballastAgingEn     = true;            // true=enable steady-state single-digit aging twitch
    uint8_t  ballastAgingFreq   = 1;               // 0=极低(0.3%), 1=低(0.8%), 2=中(1.5%), 3=高(2.8%)

    // V4.0 FW-44 (Schema v26) — wake animation style (0=柔光快醒 320ms default, 1=老式荧光管启辉 680ms)
    uint8_t  wakeAnimMode       = 0;               // 0=soft wake (default), 1=crisp neon ignition

    // V4.0 FW-46 (Schema v27) — 9-channel buzzer trigger mask (1-byte aligned, zero struct padding!)
    uint8_t  buzzerMaskLo       = 0xFFu;
    uint8_t  buzzerMaskHi       = 0x01u;

    uint16_t buzzerMask() const {
        return static_cast<uint16_t>((static_cast<uint16_t>(buzzerMaskHi) << 8) | buzzerMaskLo) & BZM_ALL;
    }
    void setBuzzerMask(uint16_t m) {
        m &= BZM_ALL;
        buzzerMaskLo = static_cast<uint8_t>(m & 0xFFu);
        buzzerMaskHi = static_cast<uint8_t>((m >> 8) & 0x01u);
        buzzer_click = (m & BZM_WHEEL_CLICK) != 0;
        bootSfxEn    = (m & BZM_TUBE_ARC) != 0;
    }
    bool buzzerEnabled(uint16_t bit) const {
        return (buzzerMask() & bit) != 0;
    }

    static bool isValidSummaryOrder(const uint8_t ord[4]) {
        uint8_t bits = 0;
        for (int i = 0; i < 4; ++i) {
            if (ord[i] > 3) return false;
            bits |= static_cast<uint8_t>(1u << ord[i]);
        }
        return bits == 0x0Fu;
    }

    void syncManualBrightness() {
        vfd_brightness = brightnessLevelToValue(manualBrightLevel);
    }

    // FW-19: validate main-ring 5-slot permutation (CLOCK pinned at slot 0; INBOX excluded).
    static bool isValidPageOrder(const uint8_t ord[8]) {
        if (ord[0] != static_cast<uint8_t>(AppId::CLOCK)) return false;
        uint16_t bits = 0;
        for (int i = 0; i < MAIN_APP_COUNT; ++i) {
            if (!isMainRingApp(ord[i])) return false;
            const uint16_t bit = static_cast<uint16_t>(1u << (ord[i] & 0x0F));
            if (bits & bit) return false;
            bits |= bit;
        }
        return bits == static_cast<uint16_t>((1u << 0) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 6));
    }

    // FW-19 smooth migration: preserve relative order of surviving 5 main-ring apps,
    // pin CLOCK at 0, automatically drop legacy INBOX (6-slot v21 order -> 5-slot), zero tail.
    static void migratePageOrderToV4(const uint8_t oldOrd[8], uint8_t outOrd[8]) {
        uint8_t list[MAIN_APP_COUNT];
        uint8_t n = 0;
        list[n++] = static_cast<uint8_t>(AppId::CLOCK);
        static const uint8_t CAND[4] = {
            static_cast<uint8_t>(AppId::AUDIO), static_cast<uint8_t>(AppId::PCMON),
            static_cast<uint8_t>(AppId::POMODORO), static_cast<uint8_t>(AppId::DASHBOARD)
        };
        for (int i = 0; i < 8 && n < MAIN_APP_COUNT; ++i) {
            for (int c = 0; c < 4; ++c) {
                if (oldOrd[i] != CAND[c]) continue;
                bool dup = false;
                for (uint8_t k = 0; k < n; ++k) if (list[k] == CAND[c]) dup = true;
                if (!dup) list[n++] = CAND[c];
            }
        }
        for (int c = 0; c < 4 && n < MAIN_APP_COUNT; ++c) {
            bool dup = false;
            for (uint8_t k = 0; k < n; ++k) if (list[k] == CAND[c]) dup = true;
            if (!dup) list[n++] = CAND[c];
        }
        // list already contains CLOCK + all 4 surviving apps (n == MAIN_APP_COUNT)
        for (int i = 0; i < MAIN_APP_COUNT; ++i) outOrd[i] = (i < n) ? list[i] : V4_MAIN_RING[i];
        for (int i = MAIN_APP_COUNT; i < 8; ++i) outOrd[i] = 0;
    }

    void setV3830ClimateDefaults() {
        ahtTempOffDeci  = 0;
        ahtRhOffPct     = 0;
        ahtAutoComp     = 1;
        ahtSocKPermille = 0;
        ahtBriKCent     = 0;
    }

    void setV3828Defaults() {
        pomoDailyGoalMin = 120;
        setV3830ClimateDefaults();
    }

    void setV3827Defaults() {
        radarMaxDistCm = 0;
        setV3828Defaults();
    }

    void setV3826Defaults() {
        wheelSwapLR    = 0;
        setV3827Defaults();
    }

    // V4.0 (NVS v15/v16): 500-level GP1247AI brightness + buzzer / DND / sit reminder / BAM lab switch
    void setV40Defaults() {
        manualBrightLevel = 6;             // B-scheme level 6 -> 210
        vfd_brightness    = MANUAL_BRIGHT_LUT[5];
        autoMinBright     = 20;
        autoMaxBright     = 480;
        buzzer_volume     = 5;
        buzzer_click      = true;
        dnd_mute          = false;
        sit_remind_min    = 45;
        bam_lab_mode      = false;
    }

    void setV3825Defaults() {
        tubeFxEnabled   = 1;
        tubeIgniteStyle = 2;
        tubeSleepStyle  = 1;
        tubeAgedBallast = 1;
        setV3826Defaults();
    }

    void setV3823Defaults() {
        weatherSource = 0; // Auto: QWeather primary when configured, seamless Open-Meteo fallback
        memset(qweatherHost, 0, sizeof(qweatherHost));
        memset(qweatherKey, 0, sizeof(qweatherKey));
        memset(qweatherLocId, 0, sizeof(qweatherLocId));
        setV3825Defaults();
    }

    void setV3819Defaults() {
        // FW-05 V4.0 default main-ring order: CLOCK, AUDIO, PCMON, INBOX, POMODORO, DASHBOARD
        static const uint8_t DEF_ORD[8] = {
            static_cast<uint8_t>(AppId::CLOCK),
            static_cast<uint8_t>(AppId::AUDIO),
            static_cast<uint8_t>(AppId::PCMON),
            static_cast<uint8_t>(AppId::POMODORO),
            static_cast<uint8_t>(AppId::DASHBOARD),
            0, 0, 0
        };
        memcpy(pageOrder, DEF_ORD, 8);
        weatherDemo = 0;
        setV3823Defaults();
    }

    void setV37WeatherDefaults() {
        memset(weatherCity, 0, sizeof(weatherCity));
        strncpy(weatherCity, "上海", sizeof(weatherCity) - 1);
        weatherLat = 31.23f;
        weatherLon = 121.47f;
        setV3819Defaults();
    }

    void setV34OffloadDefaults() {
        offloadEnabled = true;
        memset(offloadHost, 0, sizeof(offloadHost));
        setV37WeatherDefaults();
    }

    void setV32OceanDefaults() {
        oceanAutoWave = false;
        oceanRealTide = true;
        oceanTideOffsetMin = 0;
        setV34OffloadDefaults();
    }

    void setV3Defaults() {
        language = 1;
        pomoPreset = 0;
        pomoStyle = 0;
        pomoFocusMin = 25;
        pomoShortMin = 5;
        pomoLongMin = 15;
        pomoRounds = 4;
        pomoWarmupRounds = 2;
        pomoWarmupAutoStep = true;
        pomoAutoNext = false;
        pomoConfigured = false;
        setV32OceanDefaults();
    }

    void setDefaults() {
        memset(this, 0, sizeof(*this));
        version = SETTINGS_SCHEMA_VERSION;
        strncpy(hostname, "vfd", sizeof(hostname) - 1);
        strncpy(ntpServer, "ntp.aliyun.com", sizeof(ntpServer) - 1);
        tzOffsetSec = 8 * 3600;
        vfd_brightness = 210;
        minBrightness = 1;   // deprecated legacy slot, unused in V4.0
        maxBrightness = 6;   // deprecated legacy slot, unused in V4.0
        autoBrightness = true;
        radarSleepEnabled = true;
        radarTimeoutSec = 120;
        burnInShiftEnabled = true;
        defaultApp = static_cast<uint8_t>(AppId::CLOCK);
        clockStyle = 0; // FW-12: boot on 3-Layer Weather dial (3 dials: 0/1/2, legacy NVS >2 falls back to 0)
        strncpy(videoFile, "/video/badapple.vfdv", sizeof(videoFile) - 1);
        setV3Defaults();
        setV40Defaults();
        // FW-10 v19 tail defaults
        memset(biliUid, 0, sizeof(biliUid));
        biliEnabled = false;
        biliIntervalMin = 10;
        biliCardSlot = 1;
        // FW-12 v20 tail default
        clock24h = true;
        // FW-17 v21 tail defaults
        uiTheme = 0;
        pageAnimMode = 2;
        rhineBootAnim = true;
        // FW-31 v23 tail defaults
        summaryLayout = 0;
        summaryOrder[0] = 0; summaryOrder[1] = 1; summaryOrder[2] = 2; summaryOrder[3] = 3;
        // FW-35 v24 tail default
        grayMode = 1;
        // FW-43 v25 tail defaults
        bootSfxEn = true;
        ballastAgingEn = true;
        ballastAgingFreq = 1;
        // FW-44 v26 tail default
        wakeAnimMode = 0;
        // FW-46 v27 tail default (all 9 buzzer channels ON)
        buzzerMaskLo = 0xFFu;
        buzzerMaskHi = 0x01u;
    }
};

struct SensorSnapshot {
    // AHT20 (tempC/humidityPct are compensated outputs; raw* keep original sensor readings)
    bool ahtOk = false;
    float tempC = 24.0f;
    float humidityPct = 45.0f;
    float rawTempC = 24.0f;
    float rawHumidityPct = 45.0f;
    float ahtCompDeltaC = 0.0f;

    // RX8025T
    bool rtcOk = false;
    bool rtcPowerLost = false;
    uint16_t year = 2026;
    uint8_t month = 12;
    uint8_t day = 2;
    uint8_t weekday = 3; // 0=Sun..6=Sat
    uint8_t hour = 12;
    uint8_t minute = 0;
    uint8_t second = 0;
    bool ntpSynced = false;

    // LDR1 (GL5528: bright = LOW voltage, dark = HIGH voltage)
    uint16_t ldrMilliVolts = 1200;
    uint8_t recommendedBrightness = 5;   // legacy compatibility (1..8 step mirror)
    float ldrLux = 10.0f;                // GL5528 physical illuminance (lux, clamped 1..500)
    uint16_t autoBrightTarget = 300;     // continuous 0..500 auto target (with +/-4 deadband)

    // Radar (HLK-LD2410B)
    bool radarPinPresent = true;
    bool radarUartAlive = false;
    uint8_t radarState = 0;       // 0=none, 1=moving, 2=stationary, 3=both
    uint16_t moveDistCm = 0;
    uint8_t moveEnergy = 0;
    uint16_t statDistCm = 0;
    uint8_t statEnergy = 0;
    uint16_t detectDistCm = 0;
    bool userPresent = true;
    uint32_t absenceSec = 0;
    uint8_t radarRxPin = 4;        // 当前监听/锁定的 RX GPIO（4 或 5）
    uint32_t radarBaud = 256000;   // 当前监听/锁定的波特率
    bool radarSwapped = false;     // true 表示软件对调使用了 IO5 作为 RX
    uint8_t radarProto = 0;        // 0=无, 1=LD2410B/C, 2=LD2410S, 3=ASCII/LD2420, 4=LD2410D工程模式
    // FW-03: HLK-LD2410D engineering-mode 16-gate energies (dB = 10*log10(raw))
    float radarMoveGateDb[16]{};   // moving energy per distance gate (dB)
    float radarStatGateDb[16]{};   // micro-motion / stationary energy per gate (dB)
    uint32_t sitDurationSec = 0;   // continuous presence duration for sit reminder (s)
    uint8_t radarIo4Level = 0;     // 上电下拉检测的 IO4 空闲电平（1=被雷达TX驱动高电平）
    uint8_t radarIo5Level = 0;     // 上电下拉检测的 IO5 空闲电平（1=被雷达TX驱动高电平）
    uint32_t radarRxBytes = 0;     // 当前通道累计接收字节数
    uint32_t radarIo4Bytes = 0;    // IO4 累计接收字节数
    uint32_t radarIo5Bytes = 0;    // IO5 累计接收字节数
    uint8_t radarRawSample[32]{};  // 捕获到的前 32 字节原始样本（便于排查协议/波特率）
    uint8_t radarRawSampleLen = 0;
    uint16_t radarRawDistCm = 0;   // 滤波前原始距离 (cm)
    bool radarInRange = true;      // 是否处于有效距离门限内（含4秒抗抖滞回）

    // Internal LittleFS (field names kept for data-store/WebUI compatibility)
    bool sdMounted = false;
    uint32_t sdTotalMB = 0;
    uint32_t sdUsedMB = 0;

    // Display telemetry
    bool displaySleeping = false;
    uint16_t currentBrightness = 210; // 0..500 actual damped 0xA0 value
    float vfdFps = 0.0f;
    uint32_t vfdAvgBytesPerFrame = 0;
    uint32_t vfdLastFrameUs = 0;
    float vfdIntHz = 0.0f;            // measured GPIO13 frame-sync INT frequency
    float vfdBamHz = 0.0f;            // measured 2-bit BAM 4-level grayscale refresh rate
    bool  vfdGrayActive = false;      // true when hardware BAM flipping is actively running

    // Network
    bool wifiConnected = false;
    bool apMode = false;
    char ipStr[20] = "0.0.0.0";
    int8_t rssi = 0;

    // Legacy tide telemetry fields (kept for NVS/status compatibility)
    uint8_t oceanTidePct = 55;
    bool oceanTideRising = true;

    // Live LAN Edge-Offload telemetry (LAN host <-> ESP32-S3 failover status)
    bool offloadActive = false;
    float offloadFps = 0.0f;
    char offloadPeer[24] = "";

    // V3.5 Remote Companion Agent Status (0=Offload N100, 1=PC Monitor Main PC)
    bool svcOffloadOnline = false;
    bool svcOffloadRunning = false;
    char svcOffloadIp[24] = "";
    bool svcPcmonOnline = false;
    bool svcPcmonRunning = false;
    char svcPcmonIp[24] = "";
    bool svcAudioOnline = false;
    bool svcAudioRunning = false;
    char svcAudioIp[24] = "";
    // FW-11: SVC_NOTIFY = 3 (PC notification bridge / companion tray)
    bool svcNotifyOnline = false;
    bool svcNotifyRunning = false;
    char svcNotifyIp[20] = "";

    // V3.7/V3.8.19/V3.8.20 Live & 24h-Offline Outdoor Weather telemetry (Open-Meteo WMO + day/night + wind + Hi/Lo)
    bool weatherOk = false;
    float weatherTempC = 0.0f;
    float weatherTempMinC = 0.0f;
    float weatherTempMaxC = 0.0f;
    bool hasWeatherMinMax = false;
    uint8_t weatherHum = 0;
    uint8_t weatherCode = 0;
    bool weatherIsDay = true;
    float weatherWindKmh = 0.0f;
    bool weatherFromCache = false; // True when serving from 24h NVS offline forecast
    uint8_t weatherActiveSrc = 0;  // 0=None, 1=Open-Meteo, 2=QWeather, 3=OfflineCache
    char weatherLastErr[48] = "";  // Concise engine/fallback status for WebUI

    // V3.8.20 SD NAND Offline Font & Minus-One Summary Telemetry
    bool sdFontReady = false;
    uint16_t todayPomoMin = 0;
    uint8_t todayPomoRounds = 0;
    uint8_t todoPendingCount = 0;
    uint8_t todoTotalCount = 0;
    uint8_t unreadNotifCount = 0;    // FW-05 NotificationInbox unread badge count

    // V3.8.21 7-Day Daily Weather Forecast (for Minus-One Card 0 curve + tiered icons)
    struct DailySlot {
        int8_t  tMax = 0;
        int8_t  tMin = 0;
        uint8_t wmoCode = 0;
        uint8_t weekday = 0; // 0=Sun..6=Sat
    };
    DailySlot dailyWx[7]{};
    uint8_t dailyWxCount = 0;

    // V3.8.21 Live PC Media Now-Playing Metadata (UDP 4214 type 0x07 from smtc_lyrics.py)
    bool mediaValid = false;
    bool mediaPlaying = false;
    uint16_t mediaPosSec = 0;
    uint16_t mediaDurSec = 0;
    uint32_t mediaLastRxMs = 0;
    char mediaTitle[64] = "";
    char mediaArtist[48] = "";
    char mediaSource[20] = "PC SMTC";

    // V3.8.19 ESP32-S3 Thermal & Power-Save Telemetry (shared with WebUI + AppDashboard Donut Page)
    float socTempC = 0.0f;
    float socTempMinC = 99.0f;
    float socTempMaxC = 0.0f;
    bool wifiModemSleep = false;
    static constexpr uint8_t SOC_HIST_LEN = 60;
    int16_t socTempHistDeci[SOC_HIST_LEN]{}; // 0.1 C units (e.g. 462 = 46.2 C)
    uint8_t socTempHistCount = 0;
    uint8_t socTempHistHead = 0;

    // FW-10: Bilibili native follower fetch runtime telemetry (WebUI / status)
    bool biliOk = false;
    int32_t biliFollower = 0;
    int32_t biliDeltaToday = 0;
    uint32_t biliLastSyncEpoch = 0;
    char biliLastSyncStr[12] = "";
    char biliLastErr[32] = "";

    // FW-17B: background network fetch indicator (weather / Bilibili / portal pass-through)
    bool netSyncing = false;
};

// V3.8.19 Compact 24-hour Offline Weather Forecast Blob (164 bytes, stored in NVS "wx24")
struct WeatherForecastSlot {
    int8_t tempC;
    uint8_t hum;
    uint8_t wmoCode;
    uint8_t windKmh;
    uint8_t isDay;
    uint8_t reserved;
};

struct WeatherCacheBlob {
    static constexpr uint32_t MAGIC = 0x57583234UL; // "WX24"
    uint32_t magic;
    uint32_t startEpochHour; // epochSec / 3600 corresponding to slots[0]
    float lat;
    float lon;
    uint8_t count;           // 1..24 valid hourly forecast entries
    uint8_t pad[3];
    WeatherForecastSlot slots[24];
};

// V3.8.21 Compact 7-Day Daily Weather Forecast Blob (48 bytes, stored in NVS "wx7d")
struct WeatherDailyBlob {
    static constexpr uint32_t MAGIC = 0x57583745UL; // "WX7E" (includes lat/lon validation)
    uint32_t magic;
    uint32_t startYmd;       // YYYYMMDD corresponding to days[0]
    float    lat;
    float    lon;
    uint8_t  count;          // 1..7 valid daily entries
    uint8_t  pad[3];
    SensorSnapshot::DailySlot days[7];
};
