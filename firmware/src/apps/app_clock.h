#pragma once
#include "apps/app_base.h"
#include "ui/vfd_tube_fx.h"

// ============================================================================
// FW-20 Dynamic Weather Desk Clock 2.0 — M3E 4 dials / Rhine 3 dials
//   - Short-press OK cycles dials (boot default 0; switching to Rhine clamps >2 -> 0):
//       M3E (4):   1/4 天气时钟 WEATHER / 2/4 极简秒环 MINIMAL RING / 3/4 桌面看板 DESK PANEL / 4/4 实时地球 LIVE EARTH
//       Rhine (3): 1/3 翻页时钟 FLIP CLOCK / 2/3 实时地球 LIVE EARTH / 3/3 桌面看板 DESK PANEL
//   - Unified 12H/24H follows cfg.clock24h (WebUI/Astra switch) for all 3 dials
//   - Subtle top-left '<' affordance hinting Minus-One Screen on LEFT
//   - Top-right unified Sun & Moon + wind-driven drifting parallax clouds
//     (Partly Cloudy clouds drift over & partially occlude Sun/Moon;
//      Overcast/Rain/Snow/Storm completely obscure Sun/Moon!)
//   - High-speed rain (112-162 px/s) + true Wind x Drop-Mass slant coupling
//     (0-2 Bft calm = vertical rain & ZERO leaves/streaks; 3 Bft+ gust pacing!)
//   - Full-random lightning (x=18..244) + EMP electromagnetic glitch on struck
//     digit + independent per-element shockwave tremor across all digits & text!
// ============================================================================
class AppClock : public AppBase {
public:
    AppId id() const override { return AppId::CLOCK; }
    // FW-04: PS three-layer 46px weather clock runs at native 60 FPS
    uint32_t targetFrameMs() const override { return 16; }

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;

    // FW-12: per-dial wake zone choreography (dial 0/1/2 each return exact non-overflowing boxes)
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    // External test trigger (e.g. WebUI or verification script)
    void triggerTestLightning(uint32_t nowMs, int16_t forceX = -1);
    // #FW-43: lightweight live PC telemetry provider for dual-theme 3/3 desk dashboards
    using PcDashGetter = void (*)(uint32_t nowMs, bool& connected, uint8_t& cpuPct, uint8_t& gpuPct,
                                  uint8_t& gpuTempC, uint8_t* cpuSpark, uint8_t* gpuSpark, uint8_t& sparkN);
    static void setPcDashGetter(PcDashGetter fn) { pcDashGetter_ = fn; }
    static PcDashGetter pcDashGetter_;
    // #FW-44: restrained short EMP trigger for real thunderstorm lightning bolts
    using ShortEmpFn = void (*)(float strength);
    static void setShortEmpTrigger(ShortEmpFn fn) { shortEmpFn_ = fn; }
    static ShortEmpFn shortEmpFn_;
    // #FW-44: rising-edge callback when PC monitor transitions offline -> online while on Clock
    using PcAutoDashFn = void (*)(void);
    static void setPcAutoDashCallback(PcAutoDashFn fn) { pcAutoDashFn_ = fn; }
    static PcAutoDashFn pcAutoDashFn_;
    // #FW-44: exact single-digit bounding box registered each frame for strict aging isolation
    struct DigitRect {
        int16_t x0 = -1, y0 = -1, x1 = -1, y1 = -1;
        DigitRect() = default;
        DigitRect(int16_t a, int16_t b, int16_t c, int16_t d) : x0(a), y0(b), x1(c), y1(d) {}
    };
    DigitRect lastAgingDigitRect() const { return agingDigitRect_; }
    // #FW-39: runtime-only weather FX demo preview (ZERO NVS writes!)
    void setRuntimeWxDemo(uint8_t id) { runtimeWxDemo_ = (id <= 21) ? id : 0; lastFxWmo_ = 255; wxBlend_ = 1.0f; }
    uint8_t runtimeWxDemo() const { return runtimeWxDemo_; }
    static uint8_t wxDemoIdFromKey(const char* key);
    static const char* wxDemoKeyFromId(uint8_t id);
    // #FW-45: live satellite cloud buffer (256x128 2-bit = 8,192 B PSRAM, zero Flash writes)
    static bool setLiveEarthClouds(const uint8_t* data, size_t len, uint32_t nowMs);
    static bool liveEarthCloudsOk(uint32_t nowMs);
    static uint32_t liveEarthCloudsAgeSec(uint32_t nowMs);
    // #FW-45: host render helper to inspect timezone central meridian mapping
    static float earthLonForTzSec(int32_t tzSec);

    // FW-12: legacy temp micro-badge overlay accessor (host audit sheet F07 compatibility)
    void setTempBadgeDial(bool on) { tempBadgeDial_ = on ? 1u : 0u; }

    // V3.8.25: 3-byte hardware HV surge/sag signal during lightning strike
    //   0 = normal, 1 = 0..38 ms surge (+2 bri), 2 = 38..95 ms HV rail sag (-3 bri)
    uint8_t voltageSagPhase(uint32_t nowMs, bool tubeFxEnabled) const;

private:
    static constexpr uint32_t SCROLL_MS = 210;
    static constexpr int MAX_DROPS = 22;
    static constexpr int MAX_SPLASH = 10;
    static constexpr int MAX_FLAKES = 20;
    static constexpr int MAX_WIND = 10;

    struct RainDrop {
        float x, y;
        uint8_t len;
        bool active;
    };
    struct Splash {
        int16_t x, y;
        uint8_t age;
        bool big;
        bool active;
    };
    struct SnowFlake {
        float x, y, vy, phase;
        bool big;
    };
    struct WindItem {
        float x, y, vx, phase, waitSec;
        uint8_t kind; // 0=tiny leaf, 1=big leaf, 2=blown umbrella, 3=paper plane, 4=hat, 5=plastic bag
        bool active;
    };
    // FW-11: loose snow chunk sliding off the leeward roof edge, then crumbling into dots
    struct SnowSlide {
        float x, y, vx, vy, age;
        uint8_t size;
        bool active;
    };
    static constexpr int MAX_SNOW_SLIDE = 8;
    struct HeroLayout;

    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void seedWeatherFx();
    void probeSnowRoof(const HeroLayout& L, const uint8_t digits[4]);
    void spawnSnowSlide(uint8_t idx);
    void stepWeatherFx(float dt, uint8_t wmo, uint8_t bft, bool demoThunder, uint32_t nowMs);
    void drawWeatherBackdrop(GfxCanvas& gfx, uint8_t wmo, bool isDay, uint8_t bft, uint32_t nowMs, int shiftX, int shiftY);
    void drawWeatherParticles(GfxCanvas& gfx, uint8_t wmo, uint8_t bft, uint32_t nowMs);
    // V3.8.30 P1-2: lightning bolt + impact sparks, decoupled from the weather-demo gate.
    void drawLightningBolt(GfxCanvas& gfx, uint32_t boltElMs) const;
    void applyEmpGlitch(GfxCanvas& gfx, int bx, int by, int bw, int bh, uint32_t elMs, uint32_t nowMs, bool tubeFxEnabled, float severity = 1.0f);
    float queryEmpSeverity(int idx, bool tubeFxEnabled, uint32_t boltElMs) const;
    void queryEmpTubeState(uint32_t boltElMs, float severity, bool& outDropOff, bool& outCoreOnly) const;
    void evalDigitTubeFx(int idx, bool tubeFxEnabled, uint32_t boltElMs, bool& outDropOff, bool& outCoreOnly) const;
    void renderCarDeckStyle(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                            uint8_t effWmo, float effTemp, uint8_t effHum, uint8_t effBft,
                            const uint8_t nextD[6], const char* ampm, bool colonOn,
                            int shiftX, int shiftY, uint32_t tremorTick, uint32_t boltElMs, uint32_t nowMs);

    // FW-12: Giant Minimal centered layout + render helpers
    struct GiantLayout {
        int boxX[6]{};
        int boxW[6]{};
        int colonX = 0;
        int colonW = 0;
        int secX = 0;
        int secY = 0;
        int secW[2]{};
        int timeEnd = 0;
        int y = 5;
        int height = 46;
    };
    void buildGiantLayout(const uint8_t digits[6], int shiftX, int shiftY, GiantLayout& out) const;
    void renderGiantMinimal(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                            uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                            const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                            bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                            int shiftX, int shiftY);
    void renderDualClimate(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                           uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                           const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                           bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                           int shiftX, int shiftY);
    // #FW-45: M3E 4/4 Live Geostationary Earth dial
    void renderM3eEarth(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                        uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                        const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                        bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                        int shiftX, int shiftY);

    // FW-04 PS three-layer depth weather clock (dial 0)
    struct HeroLayout {
        int boxX[4]{};
        int boxW[4]{};
        int colonX = 0;
        int colonW = 0;
        int secX = 0;
        int secW[2]{};
        int timeEnd = 0;
        int secY = 30;
        int y = 4;
        int height = 46;
    };
    void buildHeroLayout(const uint8_t digits[6], int shiftX, int shiftY, HeroLayout& out) const;
    static int resolveHeroBoltTarget(const HeroLayout& L, int bx);
    void drawPsBackdrop(GfxCanvas& gfx, uint8_t effWmo, bool effDay, uint8_t effBft, uint32_t nowMs);
    void renderPsClock(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                       uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                       const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                       bool mode12h, bool hasWx, bool fxEnabled,
                       uint32_t tremorTick, uint32_t boltElMs, uint32_t nowMs,
                       int shiftX, int shiftY, bool tubeFxOn);
    static void compositeFgWithMoat(GfxCanvas& gfx, const uint8_t mask[GfxCanvas::BANDS][GfxCanvas::W]);

    static uint8_t kmhToBeaufort(float kmh);
    static float computeRainSlant(uint8_t rTier, uint8_t bft);
    static void drawSpriteWithRim(GfxCanvas& gfx, int cx, int cy, const int8_t* pts, int count);
    static void drawSubtleLeftHint(GfxCanvas& gfx, int x, int y);
    void tremorOffset(uint32_t frameTick, uint8_t elemId, int elemX, uint32_t boltElMs, int& dx, int& dy) const;

    uint8_t prevDigits_[6]{};
    uint8_t curDigits_[6]{};
    uint32_t animStartMs_[6]{};
    bool digitsPrimed_ = false;
    // FW-22 Rhine RL-01 continuous motion state
    float    rl01Slx_ = 0.0f;
    bool     rl01SlxPrimed_ = false;
    float    rl01TickPos_ = 0.0f;
    float    rl01TickFrom_ = 0.0f;
    float    rl01TickTo_ = 0.0f;
    uint32_t rl01TickStartMs_ = 0;
    bool     rl01TickPrimed_ = false;
    uint8_t  rl01TickLastActive_ = 255;
    // FW-17B Lone theme rolling digits (260ms upward mechanical roll, silent first init)
    uint32_t rollStartMs_[6]{};
    bool loneRollPrimed_ = false;
    uint32_t fastFrameMs_ = 100;

    bool fxSeeded_ = false;
    uint32_t lastFxMs_ = 0;
    uint32_t rng_ = 0x5A17C391UL;
    float simSec_ = 0.0f;
    float cloudPhaseA_ = 18.0f;
    float cloudPhaseB_ = 148.0f;
    float cloudPhaseC_ = 216.0f;

    RainDrop drops_[MAX_DROPS]{};
    Splash splashes_[MAX_SPLASH]{};
    uint8_t splashCursor_ = 0;
    SnowFlake flakes_[MAX_FLAKES]{};
    WindItem winds_[MAX_WIND]{};

    uint32_t nextLightningMs_ = 0;
    uint32_t boltStartMs_ = 0;
    uint32_t cloudFlashStartMs_ = 0;   // FW-09: 0.25s in-cloud pre-flash before main bolt/EMP
    int16_t boltX_ = 128;
    int8_t empTarget_ = -1; // -1=none, 0..3=HHMM, 4..5=SS, 6=colon, 7=left text
    uint8_t tempBadgeDial_ = 0;        // FW-09: OK_SHORT dual dial (0=pure, 1=temp micro-badge)
    uint8_t runtimeWxDemo_ = 0;        // #FW-39: runtime-only weather preview (0=off/live, no NVS write)
    bool pcWasConnected_ = false;      // #FW-44: rising-edge offline->online auto-jump to 3/3 dashboard
    uint32_t lastEmpBoltMs_ = 0;       // #FW-44: deduplicate one short EMP per lightning strike
    DigitRect agingDigitRect_{};       // #FW-44: exact single big-digit box for isolated ballast aging
    uint8_t lastSecSeen_ = 255;        // #FW-39: 60FPS smooth 60s ring sub-second anchor
    uint32_t secAnchorMs_ = 0;
    uint8_t activeDial_ = 0;           // FW-13: only dial 0 steps/draws snow piles & slides
    uint32_t dial1EnterMs_ = 0;        // #FW-40: 280ms elastic 60s ring expand on entering Dial 1
    uint8_t wormPrevDial_ = 255;       // FW-33: RL-02/RL-03 3-dot Worm liquid bridge state
    uint8_t wormFromDial_ = 0;
    uint32_t wormDialStartMs_ = 0;
    uint16_t lastMinuteSeen_ = 0xFFFF;
    float snowCap_[4]{};               // FW-11: per-digit snow pile thickness 0..3.8px
    float snowTrackCap_ = 0.0f;        // FW-11: soft wavy snow mounds above Y=58 track
    int16_t snowSpanL_[4]{};           // FW-11: true glyph roof support span (pixel-probed, layer 2)
    int16_t snowSpanR_[4]{};
    int8_t snowTopY_[4][32]{};         // per-column top support row (-1 unsupported), absolute y
    int16_t snowEdgeY_[4]{};           // leeward edge roof row for snow slide spawn
    bool snowSupportValid_[4]{};
    SnowSlide snowSlides_[MAX_SNOW_SLIDE]{};
    uint8_t snowSlideCursor_ = 0;
    uint8_t lastFxWmo_ = 255;          // FW-09: ~1s smooth weather transition state
    float wxBlend_ = 1.0f;
    bool dropSlideActive_ = false;     // FW-09: 暴雨 droplet sliding down digit outer edge
    float dropSlideX_ = 0.0f;
    float dropSlideY_ = 0.0f;
    AgedBallastChannel agedBallast_{};
};
