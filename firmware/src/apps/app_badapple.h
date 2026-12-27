#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include "apps/app_base.h"
#include "drivers/storage_sd.h"

// ============================================================================
// VFDV v1 Binary Differential Video Format (253x63 1-bit, 8x253 Band Layout)
// ============================================================================
struct __attribute__((packed)) VfdvHeader {
    char magic[4];            // "VFDV"
    uint16_t version;         // 1
    uint16_t width;           // 256
    uint16_t height;          // 64
    uint16_t fpsNum;          // e.g. 30
    uint16_t fpsDen;          // e.g. 1
    uint16_t flags;           // bit0: seek table, bits1..3: template (0=full,1=wide,2=fit,3=nasa,4=wallpaper)
    uint32_t frameCount;
    uint16_t keyframeInterval;
    uint16_t reserved;
    uint32_t seekTableOffset;
    uint32_t durationMs;
};
static_assert(sizeof(VfdvHeader) == 32, "VfdvHeader must be exactly 32 bytes");

enum class VfdvFrameType : uint8_t {
    RAW_2048      = 0x00,
    KEY_RLE       = 0x01,
    DELTA_XOR_RLE = 0x02,
    NOOP          = 0x03
};

class AppBadApple : public AppBase {
public:
    explicit AppBadApple(StorageSd& sd) : sd_(sd) {}

    AppId id() const override { return AppId::BADAPPLE; }
    uint32_t targetFrameMs() const override { return 33; }

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    // External control from WebUI
    bool openClip(const char* path);
    void togglePause();
    void setWallpaperMode(bool en) { forceWallpaper_ = en; }
    bool wallpaperMode() const { return forceWallpaper_; }
    bool isPlayingFile() const { return fileOpen_; }
    bool isPaused() const { return paused_; }
    uint32_t currentFrame() const { return curFrameIdx_; }
    uint32_t totalFrames() const { return hdr_.frameCount; }
    const String& activeClipPath() const { return activePath_; }

private:
    enum class DecodeStatus : uint8_t { OK = 0, WRAPPED = 1, ERR = 2 };

    DecodeStatus decodeNextFrame(uint32_t nowMs);
    static bool unpackPackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, bool xorMode);
    void seekToStart(uint32_t nowMs);
    void updateStageVu(int stageL, int stageR);
    void renderProceduralDemo(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs);
    void renderCinemaSidebars(GfxCanvas& gfx, const SensorSnapshot& snap, int stageL, int stageR);
    void renderNasaLeftDeck(GfxCanvas& gfx, const SensorSnapshot& snap);
    void renderWallpaperClock(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs);

    StorageSd& sd_;
    File file_;
    bool fileOpen_ = false;
    bool paused_ = false;
    bool forceWallpaper_ = false;
    String activePath_;
    std::vector<String> playlist_;
    int playlistIdx_ = 0;

    VfdvHeader hdr_{};
    uint32_t dataStartOffset_ = sizeof(VfdvHeader);
    uint32_t curFrameIdx_ = 0;
    uint32_t playStartMs_ = 0;
    uint32_t pauseStartedMs_ = 0;
    uint32_t osdUntilMs_ = 0;

    float vuSmooth_[4]{};
    uint8_t curFb_[BoardPins::VFD_FB_BYTES]{};
    uint8_t pktBuf_[2100]{};
};
