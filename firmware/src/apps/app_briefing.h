#pragma once
#include <functional>
#include "apps/app_base.h"
#include "apps/app_pomodoro.h"
#include "drivers/sd_datastore.h"

// ============================================================================
// FW-20 Minus-One Screen (每日档案 / 日常简报 — entered ONLY via LEFT from Clock!)
//   - RIGHT returns directly to Clock (Slot 0), except in Card 1 Active Media Control Mode
//   - Short-press OK cycles 6 graphic-designed cards:
//       01 总览 OVERVIEW  : High-Density 3-Column Overview Homepage (Weather + Focus Ring + Mini Media/Todos)
//       02 媒体 MEDIA     : Material-You Squiggly Sine-Wave Media Player + 5s VFD Dial Control
//                         (LEFT enters 5s Active Control Mode: LEFT=Prev, OK=Play/Pause, RIGHT=Next)
//       03 气象 WEATHER   : Rhine weather A+ today + Swiss axis + 6-day trend
//       04 环境 CLIMATE   : Microclimate Instrument (AHT20 T/RH + dew point + comfort ruler)
//       05 摘要 SUMMARY   : Custom cards / Pomodoro summary
//       06 待办 TASKS     : Detailed Today Todo List (GB2312 Chinese + Daily Tag)
// ============================================================================
class AppBriefing : public AppBase {
public:
    using MediaCmdFn = std::function<bool(uint8_t)>; // 1=PLAY_PAUSE, 2=PREV, 3=NEXT

    AppBriefing(SdDataStore& store, const AppPomodoro& pomo, MediaCmdFn mediaCmdCb = nullptr)
        : store_(store), pomo_(pomo), mediaCmdCb_(mediaCmdCb) {}

    AppId id() const override { return AppId::BRIEFING; }
    uint32_t targetFrameMs() const override { return frameMs_; }

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    uint8_t card() const { return card_; }
    uint8_t currentCard() const { return card_; }
    bool isMediaCtrlActive(uint32_t nowMs) const {
        return card_ == 1 && mediaCtrlActive_ && static_cast<int32_t>(nowMs - mediaCtrlExpireMs_) < 0;
    }
    void exitMediaCtrl() { mediaCtrlActive_ = false; }
    bool lastMediaCmdOk() const { return lastMediaCmdOk_; }

private:
    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void noteCardChange(uint8_t oldCard, uint8_t newCard, uint32_t nowMs);
    void renderOverviewCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderMediaCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderWeather7dCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg);
    void renderFocus7dCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg);
    // FW-05 Card 4: 4-slot crawler/custom info card (CustomCardStore, LittleFS)
    void renderCustomCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderTodoListCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderMicroclimateCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);

    void drawPageDots(GfxCanvas& gfx, uint8_t activeCard);
    uint32_t m3eNowMs_ = 0; // FW-33: render timestamp for M3E 6-dot Worm liquid animation
    static void drawTieredWxIcon(GfxCanvas& gfx, int cx, int y0, uint8_t wmo);
    static void drawMusicNoteIcon(GfxCanvas& gfx, int x, int y, bool on);
    static void drawTransportIcon(GfxCanvas& gfx, int cx, int cy, uint8_t kind, bool playing, bool on);

    SdDataStore& store_;
    const AppPomodoro& pomo_;
    MediaCmdFn mediaCmdCb_;

uint8_t  card_ = 0;            // 0=Overview, 1=Media, 2=7D Weather, 3=Microclimate, 4=Custom Card, 5=Todo List
uint8_t  customSlot_ = 0;     // FW-05 card 4 active slot (0..3)
uint8_t  rhineSlot_ = 0;      // FW-21/31/32 Rhine 05/06 summary active page (0..1 or 0..3)
uint8_t  prevSummaryPage_ = 0; // FW-32 bottom Worm liquid dot source page
uint32_t summaryAnimStartMs_ = 0;
uint8_t  todoSel_ = 0;        // FW-05 card 5 selected todo row (0..3)
    uint32_t frameMs_ = 250;       // 65ms (~15FPS) for sine-wave / marquee scroll, 250ms static cards
    bool     mediaCtrlActive_ = false;
    uint32_t mediaCtrlExpireMs_ = 0;
    int8_t   btnFlashIdx_ = -1;    // 0=Prev, 1=Play/Pause, 2=Next
    uint32_t btnFlashUntilMs_ = 0;
    bool     lastMediaCmdOk_ = false;
    uint32_t marqueeStartMs_ = 0;
    uint32_t marqueeKeyHash_ = 0;
    bool     needsMarquee_ = false;

    // V3.8.30-R4 (NVS v14): zero-heap analytically integrated critically damped
    //   composite comfort-score (0..100) needle (unconditionally stable for ANY dt)
    float    comfortGaugePos_ = 50.0f;
    float    comfortGaugeVel_ = 0.0f;
    bool     comfortGaugePrimed_ = false;
    bool     comfortGaugeSettled_ = true;
    uint32_t comfortGaugeLastMs_ = 0;
    // FW-17B Lone dossier index-ear 180ms highlight underline slide
    float earSlideFromPx_ = 0.0f;
    float earSlideToPx_ = 0.0f;
    float earSlidePos_ = 0.0f;
    uint32_t earSlideStartMs_ = 0;
    uint8_t earLastCard_ = 255;
    uint32_t wipeStartMs_ = 0;     // FW-19 100ms Bayer erase on card change
    // FW-22 Rhine telemetry page/hero/slider/todo motion state
    uint8_t  cardRollPrev_ = 0;
    int8_t   cardRollDir_ = 1;
    uint32_t cardRollStartMs_ = 0;
    bool     cardRollPrimed_ = false;
    char     wxOldBuf_[12]{};
    char     wxCurBuf_[12]{};
    uint32_t wxRollStartMs_ = 0;
    int8_t   wxRollDir_ = 1;
    bool     wxRollPrimed_ = false;
    char     envOldBuf_[12]{};
    char     envCurBuf_[12]{};
    uint32_t envRollStartMs_ = 0;
    int8_t   envRollDir_ = 1;
    bool     envRollPrimed_ = false;
    float    envSliderPos_ = 15.0f;
    float    envSliderFrom_ = 15.0f;
    float    envSliderTo_ = 15.0f;
    uint32_t envSliderStartMs_ = 0;
    bool     envSliderPrimed_ = false;
    float    envHumPos_ = 8.0f;
    float    envHumFrom_ = 8.0f;
    float    envHumTo_ = 8.0f;
    uint32_t envHumStartMs_ = 0;
    bool     envHumPrimed_ = false;
    AstraEase todoSelY_{};
    uint32_t todoSelLastMs_ = 0;
    bool     todoSelPrimed_ = false;
};
