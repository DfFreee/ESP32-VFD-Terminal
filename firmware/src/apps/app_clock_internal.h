#pragma once
#include <stdint.h>
#include "apps/app_clock.h"
#include "apps/clock_earth_horizon.h"
#include "ui/lone_trail_kit.h"

namespace clock_internal {

struct WxDemoPreset {
    uint8_t wmo;
    bool day;
    float tempC;
    uint8_t hum;
    float windKmh;
    const char* cn;
    const char* en;
};

extern EarthHorizonRenderer gEarthHorizon;
extern const char* const WEEK_NAMES[7];
extern const char* const WEEK_NAMES_CN[7];
extern const WxDemoPreset kWxDemoTable[22];

void drawOflGrayClock(GfxCanvas& gfx, const RhineOflFont& font, const char* txt, int x, int y, uint8_t lv = GfxCanvas::GRAY_3);
void drawClockMarqueeMix(GfxCanvas& gfx, int x, int y, int maxW, const char* txt, uint32_t nowMs, uint8_t lv = GfxCanvas::GRAY_3);
void drawDashAreaWave(GfxCanvas& gfx, int x0, int yBot, int w, int maxH,
                      const uint8_t* vals, uint8_t n, bool onL1);
void drawCompactWxIcon(GfxCanvas& gfx, int x, int y, uint8_t wmo, bool isDay);
const char* wmoCondCn(uint8_t code);
const char* wmoCondEn(uint8_t code, bool isDay = true);
uint8_t wmoRainTier(uint8_t code);
bool wmoIsSnow(uint8_t code);
bool wmoIsShower(uint8_t code);
uint32_t xorshift32(uint32_t& s);
float rand01(uint32_t& s);
uint32_t quickHash(uint32_t a, uint32_t b);

} // namespace clock_internal
