#pragma once
#include "apps/app_base.h"
#include "drivers/sd_datastore.h"
#include "drivers/vfd_gp1247.h"

class AppDashboard : public AppBase {
public:
    AppDashboard(SdDataStore& store, VfdGp1247& vfd) : store_(store), vfd_(vfd) {}

    AppId id() const override { return AppId::DASHBOARD; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

private:
    // FW-05 V4.0 M3E hardware telemetry pages
    void renderM3eSysPage(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderM3eRadarPage(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg);
    // FW-35: shared 4-level BAM hardware grayscale calibration & A/B compare page (page_ == 2)
    void renderGrayCalPage(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    // FW-21 Rhine theme 3-page scientific diagnostics/radar/gray-cal renderer
    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderSocStorageThermal(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs);
    void renderSdBlackBox(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg);
    SdDataStore& store_;
    VfdGp1247& vfd_;
    uint8_t page_ = 0; // 0 = Flash Donut + SoC Thermal, 1 = I2C/Light/IMU, 2 = Radar/SD/WiFi/VFD, 3 = 24h SD Env Black-Box
    // V3.8.26 perf fix: cache flash partition metrics once so page 0 never calls blocking ESP.getSketchSize() per frame!
    bool     flashStatsCached_ = false;
    uint32_t cachedAppUsedB_   = 0;
    uint32_t cachedPartCapB_   = 3145728UL;
    uint32_t fsStatMs_ = 0;
    uint32_t fsTotalKB_ = 0;
    uint32_t fsUsedKB_ = 0;
    // #FW-30 [修-12]: EMA bar damping + 600ms deadband-throttled text state for Rhine 1/2
    bool diagPrimed_ = false;
    uint32_t diagTxtMs_ = 0;
    float dHeapFrac_ = 0.0f, dWifiFrac_ = 0.0f, dRadarFrac_ = 0.0f, dSocFrac_ = 0.0f;
    int dispHeapKB_ = 0, dispRssi_ = 0, dispRadarCm_ = 0, dispSocC_ = 0;
    // #FW-33: 60FPS Worm liquid indicator state for Rhine 1/2 & 2/2
    uint8_t  wormPrevPage_ = 255;
    uint8_t  wormFromPage_ = 0;
    uint32_t wormPageStartMs_ = 0;
};

class AppPixelWash : public AppBase {
public:
    AppId id() const override { return AppId::PIXEL_WASH; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

private:
    uint8_t pattern_ = 0; // 0 = Sweeping Bar, 1 = Slow Alternating Dither
};
