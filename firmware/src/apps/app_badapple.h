#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include "apps/app_base.h"
#include "drivers/storage_sd.h"

// ============================================================================
// VFDV v1 (1-bit, 2024B) & VFDV v2 (4-GRAY, 4048B [MSB][LSB]) Video Format
// ============================================================================
struct __attribute__((packed)) VfdvHeader {
    char magic[4];            // "VFDV"
    uint16_t version;         // 1 = 1-bit (2024B), 2 = 4-GRAY (4048B, flag 0x0010)
    uint16_t width;           // 253
    uint16_t height;          // 63
    uint16_t fpsNum;          // e.g. 15 / 24 / 30
    uint16_t fpsDen;          // e.g. 1
    uint16_t flags;           // bits1..3: template (0=full..4=wallpaper), bit4 (0x0010): VFDV_FLAG_GRAY4
    uint32_t frameCount;
    uint16_t keyframeInterval;
    uint16_t reserved;
    uint32_t seekTableOffset;
    uint32_t durationMs;
};
static_assert(sizeof(VfdvHeader) == 32, "VfdvHeader must be exactly 32 bytes");

static constexpr uint16_t VFDV_FLAG_GRAY4 = 0x0010u;
static constexpr size_t   VFDV_GRAY_FB_BYTES = BoardPins::VFD_FB_BYTES * 2u; // 4048
static constexpr size_t   VFDV_PKT_BUF_BYTES = 4104u;

enum class VfdvFrameType : uint8_t {
    RAW_2048      = 0x00, // v1=2024B raw, v2=4048B raw ([MSB][LSB])
    KEY_RLE       = 0x01,
    DELTA_XOR_RLE = 0x02,
    NOOP          = 0x03
};

class AppBadApple : public AppBase {
public:
    enum class UiMode : uint8_t {
        LIST        = 0,
        ACTION      = 1,
        CONFIRM_DEL = 2,
        PLAYING     = 3
    };

    struct ClipEntry {
        String path;
        uint32_t sizeBytes = 0;
        bool isV2Gray4 = false;
    };

    using ClipsChangedCb = void (*)();
    using ToastCb = void (*)(const char* msg, uint16_t ms);

    explicit AppBadApple(StorageSd& sd) : sd_(sd) {}

    AppId id() const override { return AppId::BADAPPLE; }
    uint32_t targetFrameMs() const override { return (uiMode_ == UiMode::PLAYING) ? 33 : 50; }

    void setClipsChangedCallback(ClipsChangedCb cb) { onClipsChanged_ = cb; }
    void setToastCallback(ToastCb cb) { onToast_ = cb; }

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    // Step-back handler for SW2 / OK_DOUBLE: returns true if consumed internally
    // (PLAYING -> LIST, CONFIRM_DEL -> ACTION, ACTION -> LIST), false to exit to CLOCK.
    bool handleBack();

    // External control from WebUI / Studio
    bool openClip(const char* path);
    void enterPlayingMode() { if (fileOpen_) uiMode_ = UiMode::PLAYING; }
    void closeIfActive(const char* path);
    void refreshLibrary();
    void togglePause();
    void setWallpaperMode(bool en) { forceWallpaper_ = en; }
    bool wallpaperMode() const { return forceWallpaper_; }
    bool isPlayingFile() const { return fileOpen_; }
    bool isPaused() const { return paused_; }
    bool isGray4() const { return isGray4_; }
    uint16_t formatVersion() const { return hdr_.version; }
    uint32_t currentFrame() const { return curFrameIdx_; }
    uint32_t totalFrames() const { return hdr_.frameCount; }
    const String& activeClipPath() const { return activePath_; }
    UiMode uiMode() const { return uiMode_; }
    const std::vector<ClipEntry>& clipEntries() const { return clipEntries_; }

    // Shared lossless decoder primitives (also used by host unit/audit tests)
    static bool unpackPackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, bool xorMode);
    static bool decodePacket(VfdvFrameType ftype, const uint8_t* payload, size_t payloadLen,
                             uint8_t* curFb, size_t frameBytes);

    // Direct visual helpers (also used by real C++ MSVC audit renderer)
    void renderListView(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) const;
    void renderActionModal(GfxCanvas& gfx, const DeviceSettings& cfg) const;
    void renderConfirmDelModal(GfxCanvas& gfx, const DeviceSettings& cfg) const;
    void renderCinemaSidebars(GfxCanvas& gfx, const SensorSnapshot& snap, int stageL, int stageR);
    void renderNasaLeftDeck(GfxCanvas& gfx, const SensorSnapshot& snap);
    void renderWallpaperClock(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs);

    // Host test injection helpers (zero impact on production paths)
    void setClipEntriesForTest(const std::vector<ClipEntry>& entries, uint32_t freeBytes, uint32_t totalBytes) {
        clipEntries_ = entries;
        lfsFreeBytes_ = freeBytes;
        lfsTotalBytes_ = totalBytes;
        listIdx_ = 0;
        listScroll_ = 0;
    }
    void setUiStateForTest(UiMode mode, int listIdx = 0, uint8_t actionIdx = 0, uint8_t confirmIdx = 0) {
        uiMode_ = mode;
        listIdx_ = listIdx;
        actionIdx_ = actionIdx;
        confirmIdx_ = confirmIdx;
    }

private:
    enum class DecodeStatus : uint8_t { OK = 0, WRAPPED = 1, ERR = 2 };

    bool ensureBuffers();
    DecodeStatus decodeNextFrame(uint32_t nowMs);
    void seekToStart(uint32_t nowMs);
    void updateStageVu(int stageL, int stageR);
    void renderProceduralDemo(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs);
    void deleteSelectedClip(DeviceSettings& cfg);
    void notifyToast(const char* msg, uint16_t ms = 1000) const;
    static String clipShortName(const String& path);

    StorageSd& sd_;
    File file_;
    bool fileOpen_ = false;
    bool paused_ = false;
    bool forceWallpaper_ = false;
    String activePath_;

    UiMode uiMode_ = UiMode::LIST;
    std::vector<ClipEntry> clipEntries_;
    int listIdx_ = 0;       // 0..N-1 = clips, N = <- BACK
    int listScroll_ = 0;
    uint8_t actionIdx_ = 0; // 0=PLAY, 1=DEL, 2=BACK
    uint8_t confirmIdx_ = 0;// 0=NO, 1=YES
    uint32_t lfsFreeBytes_ = 0;
    uint32_t lfsTotalBytes_ = 0;
    String statusTip_;
    uint32_t statusTipUntilMs_ = 0;

    ClipsChangedCb onClipsChanged_ = nullptr;
    ToastCb onToast_ = nullptr;

    VfdvHeader hdr_{};
    uint32_t dataStartOffset_ = sizeof(VfdvHeader);
    uint32_t curFrameIdx_ = 0;
    uint32_t playStartMs_ = 0;
    uint32_t pauseStartedMs_ = 0;
    uint32_t osdUntilMs_ = 0;

    float vuSmooth_[4]{};
    bool isGray4_ = false;
    size_t frameBytes_ = BoardPins::VFD_FB_BYTES;
    // Allocated in PSRAM so VFDV v2 (4048B double plane) adds zero internal DRAM pressure
    uint8_t* curFb_ = nullptr;
    uint8_t* pktBuf_ = nullptr;
};
