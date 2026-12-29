#pragma once
#include <stdint.h>
#include "app_config.h"
#include "drivers/gfx_canvas.h"

// FW-17A: shared Lone Trail page helpers rendered by real C++ code on both
// firmware (main.cpp Astra menu / boot launch) and host audit renderer.
namespace LoneTrailPages {
// 9-item Rhine RL-12 archive config menu with elastic selection bar / scrollbar
// (selY/barY are animated screen coordinates from main.cpp AstraEase states;
//  negative values fall back to the static target row).
    void renderAstraMenu(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
    uint8_t curIdx, uint8_t scrollTop, bool labOpen,
    float selY = -1.0f, float selW = 169.0f, float barY = -1.0f, uint32_t nowMs = 0,
    bool editBri = false, bool editBuz = false,
    uint8_t labCount = 4, const char* pluginLabel = nullptr);

// Authentic Rhine Lab infinity launch emblem frame (LT3-13)
void renderLaunchFrame(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                       uint32_t nowMs);
} // namespace LoneTrailPages
