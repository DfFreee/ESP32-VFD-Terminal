#pragma once
#include <stdint.h>
#include "app_config.h"
#include "drivers/gfx_canvas.h"
#include "drivers/input_wheel.h"

// ============================================================================
// V3.8.30-R2: Semantic spatial ignition zone descriptor (POD, zero heap)
//   Each zone describes one real UI element's bounding box on the 256x64 panel.
//   The VfdTubeFx engine replays the physical VFD cold-cathode ignition of
//   every zone independently (micro-arc burst train -> sputter -> overdrive -> lock).
// ============================================================================
struct WakeZone {
    uint16_t x;        // 0..255
    uint8_t  y;        // 0..63
    uint16_t w;        // 1..256 (0 is treated as full width 256)
    uint8_t  h;        // 1..64
    uint8_t  startPct; // 3..58  (% of total ignition duration when micro-arc sputtering begins)
    uint8_t  lockPct;  // 18..100 (% of total ignition duration when the zone locks solid)
    uint8_t  flags;    // WZ_* bit flags
    uint8_t  group;    // optional visual group id (0..7) for coherent phase/seed variation
};

static constexpr uint8_t WZ_FAST         = 0x01; // 1 burst, crisp structural lines (dividers, frames)
static constexpr uint8_t WZ_STUBBORN     = 0x02; // extra bursts & late lock (stubborn tail element)
static constexpr uint8_t WZ_NO_JITTER    = 0x04; // suppress 1px vertical jitter (1px thin lines)
static constexpr uint8_t WZ_SPARSE_SPARK = 0x08; // start with 25% sparse phosphor sparks (fluid/stars)
static constexpr uint8_t MAX_WAKE_ZONES  = 48;

class AppBase {
public:
    virtual ~AppBase() = default;
    virtual AppId id() const = 0;
    virtual uint32_t targetFrameMs() const { return 16; } // FW-26: 60 FPS default

    virtual void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) {}
    virtual void onExit() {}

    // Returns true if the app consumed the wheel event; false lets main switch apps
    virtual bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) {
        return false;
    }

    virtual void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) = 0;

    // V3.8.30-R2: Describe semantic spatial zones for physical VFD micro-arc ignition.
    // Returns the number of zones written into outZones (0..maxZones).
    // Returning 0 triggers one clean whole-screen HV arc strike (raw opaque frames).
    virtual uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                                 WakeZone* outZones, uint8_t maxZones) const {
        (void)snap;
        (void)cfg;
        (void)outZones;
        (void)maxZones;
        return 0;
    }
};
