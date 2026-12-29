#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include "drivers/gfx_canvas.h"
#include "assets/earth_horizon_assets.h"
#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

// ============================================================================
// GP1247AI #FW-45 Geostationary Satellite Earth Horizon Renderer
//   - Camera locks to current timezone central meridian (e.g. UTC+8 -> 120E,
//     UTC+9 -> 135E, UTC+1 -> 15E, UTC-5 -> -75W) so continents stay steady
//   - Solar illumination vector L + deep-space Sun dot rotate over true 24h time
//   - Sub-pixel bilinear cloud sampling gently drifts east without 1px snapping
//   - Optional 8,192 B (256x128 2-bit) PSRAM live satellite cloud buffer fed by
//     POST /api/earth/clouds (3h TTL); seamlessly falls back to kEarthClouds2b
//   - Zero runtime sqrt/asin/atan2 via PSRAM LUT; 4x4 Bayer ONLY on planet/glow
// ============================================================================
class EarthHorizonRenderer {
public:
    static constexpr int W = GfxCanvas::W; // 253
    static constexpr int H = GfxCanvas::H; // 63
    static constexpr float CX = 178.0f;
    static constexpr float CY = 216.0f;
    static constexpr float R  = 198.0f;
    static constexpr size_t LIVE_CLOUDS_BYTES = (EARTH_TEX_W * EARTH_TEX_H) / 4; // 8,192 B
    static constexpr uint32_t LIVE_CLOUDS_TTL_MS = 3UL * 3600UL * 1000UL;        // 3 hours

    struct LutEntry {
        uint16_t pixIdx; // y * W + x
        int8_t   nx;     // -127..127
        int8_t   ny;     // -127..127
        int8_t   nz;     // 0..127 (0 outside sphere)
        uint8_t  u;      // 0..255 equirectangular longitude (relative to lon0=122E)
        uint8_t  v;      // 0..127 equirectangular latitude
        uint8_t  altQ;   // 0 inside sphere; 1..255 = roundf(alt * 10.0f) outside sphere
    };

    static float lonForTzOffsetSec(int32_t tzSec) {
        float lon = (static_cast<float>(tzSec) / 3600.0f) * 15.0f;
        while (lon > 180.0f) lon -= 360.0f;
        while (lon < -180.0f) lon += 360.0f;
        return lon;
    }

    bool setLiveClouds(const uint8_t* data, size_t len, uint32_t nowMs) {
        if (!data || len != LIVE_CLOUDS_BYTES) return false;
        if (!liveClouds2b_) {
#if defined(ESP32)
            liveClouds2b_ = static_cast<uint8_t*>(heap_caps_malloc(LIVE_CLOUDS_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!liveClouds2b_) liveClouds2b_ = static_cast<uint8_t*>(malloc(LIVE_CLOUDS_BYTES));
#else
            liveClouds2b_ = static_cast<uint8_t*>(malloc(LIVE_CLOUDS_BYTES));
#endif
            if (!liveClouds2b_) return false;
        }
        memcpy(liveClouds2b_, data, LIVE_CLOUDS_BYTES);
        liveCloudsUpdatedMs_ = (nowMs == 0) ? 1UL : nowMs;
        liveCloudsSeq_++;
        cacheValid_ = false;
        return true;
    }

    bool liveCloudsOk(uint32_t nowMs) const {
        if (!liveClouds2b_ || liveCloudsUpdatedMs_ == 0) return false;
        return static_cast<uint32_t>(nowMs - liveCloudsUpdatedMs_) <= LIVE_CLOUDS_TTL_MS;
    }

    uint32_t liveCloudsAgeSec(uint32_t nowMs) const {
        if (!liveClouds2b_ || liveCloudsUpdatedMs_ == 0) return 0UL;
        return static_cast<uint32_t>(nowMs - liveCloudsUpdatedMs_) / 1000UL;
    }

    void ensureLut() {
        if (lutTried_) return;
        lutTried_ = true;

        const float maxR = R + 9.0f;
        const float maxR2 = maxR * maxR;
        uint32_t count = 0;
        for (int y = 0; y < H; ++y) {
            const float dy = (static_cast<float>(y) + 0.5f) - CY;
            const float dy2 = dy * dy;
            for (int x = 0; x < W; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - CX;
                if (dx * dx + dy2 <= maxR2) count++;
            }
        }
        const size_t bytes = count * sizeof(LutEntry);
#if defined(ESP32)
        lut_ = static_cast<LutEntry*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!lut_) lut_ = static_cast<LutEntry*>(malloc(bytes));
#else
        lut_ = static_cast<LutEntry*>(malloc(bytes));
#endif
        if (!lut_) {
            lutCount_ = 0;
            return;
        }

        // Base camera basis centered at lon0 = 122E, lat0 = -35 deg
        // Visible horizon naturally spans ~15N..54N around (lon0 + viewOffset)
        constexpr float deg2rad = 3.14159265f / 180.0f;
        const float lat0 = -35.0f * deg2rad;
        const float lon0 = 122.0f * deg2rad;
        const float Fx = cosf(lat0) * cosf(lon0), Fy = sinf(lat0), Fz = cosf(lat0) * sinf(lon0);
        const float Ex = -sinf(lon0),             Ey = 0.0f,       Ez = cosf(lon0);
        const float Nx = -sinf(lat0) * cosf(lon0), Ny = cosf(lat0), Nz = -sinf(lat0) * sinf(lon0);

        uint32_t idx = 0;
        for (int y = 0; y < H; ++y) {
            const float dy = (static_cast<float>(y) + 0.5f) - CY;
            const float dy2 = dy * dy;
            for (int x = 0; x < W; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - CX;
                const float d2 = dx * dx + dy2;
                if (d2 > maxR2) continue;
                const float dist = sqrtf(d2);
                LutEntry e{};
                e.pixIdx = static_cast<uint16_t>(y * W + x);
                if (dist <= R) {
                    const float nx = dx / R;
                    const float ny = dy / R;
                    const float nz = sqrtf(std::max(0.0f, 1.0f - nx * nx - ny * ny));
                    e.nx = static_cast<int8_t>(lroundf(nx * 127.0f));
                    e.ny = static_cast<int8_t>(lroundf(ny * 127.0f));
                    e.nz = static_cast<int8_t>(lroundf(nz * 127.0f));
                    const float wx = nx * Ex + (-ny) * Nx + nz * Fx;
                    const float wy = nx * Ey + (-ny) * Ny + nz * Fy;
                    const float wz = nx * Ez + (-ny) * Nz + nz * Fz;
                    const float lat = asinf(std::max(-1.0f, std::min(1.0f, wy)));
                    const float lon = atan2f(wz, wx);
                    const float uf = (lon * (180.0f / 3.14159265f) + 180.0f) * (EARTH_TEX_W / 360.0f);
                    const float vf = (90.0f - lat * (180.0f / 3.14159265f)) * (EARTH_TEX_H / 180.0f);
                    e.u = static_cast<uint8_t>(static_cast<int>(floorf(uf)) & (EARTH_TEX_W - 1));
                    int vi = static_cast<int>(floorf(vf));
                    if (vi < 0) vi = 0;
                    if (vi >= EARTH_TEX_H) vi = EARTH_TEX_H - 1;
                    e.v = static_cast<uint8_t>(vi);
                    e.altQ = 0;
                } else {
                    const float invD = 1.0f / dist;
                    e.nx = static_cast<int8_t>(lroundf(dx * invD * 127.0f));
                    e.ny = static_cast<int8_t>(lroundf(dy * invD * 127.0f));
                    e.nz = 0;
                    const float alt = dist - R;
                    int aq = static_cast<int>(lroundf(alt * 10.0f));
                    if (aq < 1) aq = 1;
                    if (aq > 255) aq = 255;
                    e.altQ = static_cast<uint8_t>(aq);
                    e.v = (alt <= 0.85f) ? 1 : ((alt <= 1.25f) ? 2 : 0);
                }
                lut_[idx++] = e;
            }
        }
        lutCount_ = idx;
    }

    // Real-time solar vector L from local hour (0..24)
    static void solarVectorForHour(float hour24, float& lx, float& ly, float& lz) {
        const float a = (hour24 - 12.0f) * (3.14159265f / 12.0f);
        float rx = -sinf(a);
        float ry = -0.34f - 0.42f * cosf(a);
        float rz =  0.14f + 0.56f * cosf(a);
        if (cosf(a) < -0.35f) {
            ry = 0.52f;
            rz = -0.78f;
        }
        const float len = sqrtf(rx * rx + ry * ry + rz * rz);
        lx = rx / len; ly = ry / len; lz = rz / len;
    }

    static const char* phaseTagForHour(float hour24) {
        if (hour24 >= 5.0f && hour24 < 9.0f)   return "DAWN";
        if (hour24 >= 9.0f && hour24 < 16.5f)  return "NOON";
        if (hour24 >= 16.5f && hour24 < 19.5f) return "DUSK";
        return "NIGHT";
    }

    static const char* phaseTagCnForHour(float hour24) {
        if (hour24 >= 5.0f && hour24 < 9.0f)   return "晨";
        if (hour24 >= 9.0f && hour24 < 16.5f)  return "昼";
        if (hour24 >= 16.5f && hour24 < 19.5f) return "暮";
        return "夜";
    }

    // #FW-45: Geostationary satellite Earth locked to viewCenterLonDeg (continents rock-solid!)
    //         + smooth bilinear drifting clouds (prefers liveClouds2b_ when valid, falls back to NASA kEarthClouds2b)
    //         + 24h real solar terminator & deep-space Sun beacon
    void renderBackdrop(GfxCanvas& gfx, float hour24, uint32_t nowMs, bool grayMode,
                        float viewCenterLonDeg = 120.0f,
                        bool forceCustomSun = false, float customLx = 0, float customLy = 0, float customLz = 1) {
        ensureLut();
        if (!lut_ || lutCount_ == 0) {
            renderSimpleArc(gfx, grayMode);
            return;
        }

        const bool useLive = liveCloudsOk(nowMs);
        // Quantize geostationary view longitude to 0.5 deg for clean cache keying
        const int16_t lonQ = static_cast<int16_t>(lroundf(viewCenterLonDeg * 2.0f));
        // Gentle 1.5s cache refresh keeps sub-pixel bilinear clouds gracefully flowing with minimal CPU
        const uint32_t bucket = forceCustomSun ? 0xFFFFFFFFUL : (nowMs / 1500UL);
        const uint16_t minKey = static_cast<uint16_t>(lroundf(hour24 * 60.0f));
        const bool needRedraw = forceCustomSun || !cacheValid_ ||
                                (cacheGray_ != grayMode) ||
                                (cacheMinKey_ != minKey) ||
                                (cacheLonQ_ != lonQ) ||
                                (cacheUseLive_ != useLive) ||
                                (cacheCloudSeq_ != liveCloudsSeq_) ||
                                (cacheBucket_ != bucket);

        if (needRedraw) {
            float lx, ly, lz;
            if (forceCustomSun) {
                const float len = sqrtf(customLx * customLx + customLy * customLy + customLz * customLz);
                lx = customLx / len; ly = customLy / len; lz = customLz / len;
            } else {
                solarVectorForHour(hour24, lx, ly, lz);
            }
            // Geostationary lock: shift equirectangular longitude so lens center points at viewCenterLonDeg
            // LUT base lon0 = 122.0E. To view 15E -> delta = -107 deg; -75W -> delta = -197 deg.
            float lonDeltaDeg = viewCenterLonDeg - 122.0f;
            float uOffF = fmodf(lonDeltaDeg * (static_cast<float>(EARTH_TEX_W) / 360.0f), static_cast<float>(EARTH_TEX_W));
            if (uOffF < 0.0f) uOffF += static_cast<float>(EARTH_TEX_W);
            const int uShift = static_cast<int>(lroundf(uOffF)) & (EARTH_TEX_W - 1);

            // Smooth sub-pixel cloud drift (very gentle eastward breeze + subtle wave)
            // Built-in clouds drift slightly across land; live satellite clouds drift very gently (0.04 texel/s)
            // so real weather systems stay geographically faithful while feeling alive!
            const float driftRate = useLive ? 0.045f : 0.16f;
            const float secNow = static_cast<float>(nowMs) * 0.001f;
            float cloudDriftU = fmodf(secNow * driftRate, static_cast<float>(EARTH_TEX_W));
            if (cloudDriftU < 0.0f) cloudDriftU += static_cast<float>(EARTH_TEX_W);
            const float cloudDriftV = sinf(secNow * (useLive ? 0.015f : 0.035f)) * (useLive ? 0.15f : 0.42f);

            rebuildCache(lx, ly, lz, uShift, uOffF + cloudDriftU, cloudDriftV, useLive, grayMode);
            cacheValid_ = true;
            cacheGray_ = grayMode;
            cacheMinKey_ = minKey;
            cacheLonQ_ = lonQ;
            cacheUseLive_ = useLive;
            cacheCloudSeq_ = liveCloudsSeq_;
            cacheBucket_ = bucket;
        }

        // Fast blit of cached planet pixels + stars onto target canvas
        if (grayMode && gfx.rawLsb() != nullptr) {
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    const uint8_t lv = cacheLv_[y * W + x];
                    if (lv > 0) gfx.setPixelGray(x, y, lv);
                }
            }
        } else {
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    if (cacheLv_[y * W + x] >= 2) gfx.setPixel(x, y, true);
                }
            }
        }

        // Distant deep-space Sun beacon (visible strictly during daytime/twilight 5.2h..18.8h)
        if (hour24 >= 5.2f && hour24 <= 18.8f) {
            const float dayT = (hour24 - 5.2f) / 13.6f; // 0=dawn east(right), 0.5=noon top-mid, 1=dusk west(left)
            const int sx = 242 - static_cast<int>(lroundf(dayT * 112.0f));
            const int sy = 16 - static_cast<int>(lroundf(sinf(dayT * 3.14159265f) * 10.0f));
            const float ddx = static_cast<float>(sx) - CX;
            const float ddy = static_cast<float>(sy) - CY;
            if (sx >= 124 && sx < W - 2 && sy >= 3 && sy <= 18 && (ddx * ddx + ddy * ddy) > (R + 6.5f) * (R + 6.5f)) {
                if (grayMode && gfx.rawLsb() != nullptr) {
                    gfx.setPixelGray(sx, sy, GfxCanvas::GRAY_3);
                    gfx.setPixelGray(sx - 1, sy, GfxCanvas::GRAY_2);
                    gfx.setPixelGray(sx + 1, sy, GfxCanvas::GRAY_2);
                    gfx.setPixelGray(sx, sy - 1, GfxCanvas::GRAY_2);
                    gfx.setPixelGray(sx, sy + 1, GfxCanvas::GRAY_2);
                    if (sx >= 2) gfx.setPixelGray(sx - 2, sy, GfxCanvas::GRAY_1);
                    if (sx < W - 2) gfx.setPixelGray(sx + 2, sy, GfxCanvas::GRAY_1);
                    if (sy >= 2) gfx.setPixelGray(sx, sy - 2, GfxCanvas::GRAY_1);
                    if (sy < H - 2) gfx.setPixelGray(sx, sy + 2, GfxCanvas::GRAY_1);
                } else {
                    gfx.setPixel(sx, sy, true);
                    gfx.setPixel(sx - 1, sy, true);
                    gfx.setPixel(sx + 1, sy, true);
                }
            }
        }
    }

private:
    static inline float clamp01(float v) { return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v); }
    static inline float smoothstep(float e0, float e1, float x) {
        const float t = clamp01((x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }
    static inline uint8_t unpack2bProgmem(const uint8_t* arr, int u, int v) {
        u &= (EARTH_TEX_W - 1);
        if (v < 0) v = 0;
        if (v >= EARTH_TEX_H) v = EARTH_TEX_H - 1;
        const int idx = (v << 8) | u;
        return static_cast<uint8_t>((pgm_read_byte(&arr[idx >> 2]) >> ((idx & 3) << 1)) & 3u);
    }
    static inline uint8_t unpack2bRam(const uint8_t* arr, int u, int v) {
        u &= (EARTH_TEX_W - 1);
        if (v < 0) v = 0;
        if (v >= EARTH_TEX_H) v = EARTH_TEX_H - 1;
        const int idx = (v << 8) | u;
        return static_cast<uint8_t>((arr[idx >> 2] >> ((idx & 3) << 1)) & 3u);
    }
    static inline float cloudAlphaFromQ(uint8_t q) {
        return (q == 0) ? 0.0f : ((q == 1) ? 0.28f : ((q == 2) ? 0.64f : 0.94f));
    }
    float sampleCloudAlphaBilinear(float uf, float vf, bool useLive) const {
        while (uf < 0.0f) uf += static_cast<float>(EARTH_TEX_W);
        const int u0 = static_cast<int>(floorf(uf)) & (EARTH_TEX_W - 1);
        const int u1 = (u0 + 1) & (EARTH_TEX_W - 1);
        const float fu = uf - floorf(uf);
        if (vf < 0.0f) vf = 0.0f;
        if (vf > static_cast<float>(EARTH_TEX_H - 1)) vf = static_cast<float>(EARTH_TEX_H - 1);
        const int v0 = static_cast<int>(floorf(vf));
        const int v1 = (v0 + 1 < EARTH_TEX_H) ? (v0 + 1) : v0;
        const float fv = vf - static_cast<float>(v0);

        uint8_t q00, q10, q01, q11;
        if (useLive && liveClouds2b_) {
            q00 = unpack2bRam(liveClouds2b_, u0, v0);
            q10 = unpack2bRam(liveClouds2b_, u1, v0);
            q01 = unpack2bRam(liveClouds2b_, u0, v1);
            q11 = unpack2bRam(liveClouds2b_, u1, v1);
        } else {
            q00 = unpack2bProgmem(kEarthClouds2b, u0, v0);
            q10 = unpack2bProgmem(kEarthClouds2b, u1, v0);
            q01 = unpack2bProgmem(kEarthClouds2b, u0, v1);
            q11 = unpack2bProgmem(kEarthClouds2b, u1, v1);
        }
        const float c00 = cloudAlphaFromQ(q00);
        const float c10 = cloudAlphaFromQ(q10);
        const float c01 = cloudAlphaFromQ(q01);
        const float c11 = cloudAlphaFromQ(q11);
        const float top = c00 + (c10 - c00) * fu;
        const float bot = c01 + (c11 - c01) * fu;
        return top + (bot - top) * fv;
    }

    static inline uint8_t dither4(float rad, int x, int y) {
        static constexpr uint8_t kBayer4[4][4] = {
            {  0,  8,  2, 10 },
            { 12,  4, 14,  6 },
            {  3, 11,  1,  9 },
            { 15,  7, 13,  5 }
        };
        const float s = clamp01(rad) * 3.0f;
        const int base = static_cast<int>(s);
        if (base >= 3) return 3;
        const float frac = s - static_cast<float>(base);
        const float thr = (static_cast<float>(kBayer4[y & 3][x & 3]) + 0.5f) * (1.0f / 16.0f);
        return static_cast<uint8_t>(base + (frac > thr ? 1 : 0));
    }

    static void renderSimpleArc(GfxCanvas& gfx, bool g4) {
        for (int x = 0; x < W; ++x) {
            const float dx = static_cast<float>(x) - CX;
            const float inside = R * R - dx * dx;
            if (inside <= 0.0f) continue;
            const int yt = static_cast<int>(lroundf(CY - sqrtf(inside)));
            if (yt >= 0 && yt < H) {
                if (g4) {
                    gfx.setPixelGray(x, yt, GfxCanvas::GRAY_3);
                    if (yt + 1 < H) gfx.setPixelGray(x, yt + 1, GfxCanvas::GRAY_2);
                    if (yt - 1 >= 0) gfx.setPixelGray(x, yt - 1, GfxCanvas::GRAY_1);
                } else {
                    gfx.setPixel(x, yt, true);
                }
            }
        }
    }

    void rebuildCache(float lx, float ly, float lz, int uShift, float cloudOffU, float cloudDriftV,
                      bool useLiveClouds, bool grayMode) {
        memset(cacheLv_, 0, sizeof(cacheLv_));

        // 1) Subtle deep-space background stars (keep top-left clock region pure black)
        uint32_t rng = 0x9E3779B9u ^ 0x4104u;
        for (int i = 0; i < 40; ++i) {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const int sx = static_cast<int>(rng % static_cast<uint32_t>(W));
            const int sy = static_cast<int>((rng >> 10) % 52u);
            if (sx < 110 && sy < 38) continue;
            const float dx = static_cast<float>(sx) - CX;
            const float dy = static_cast<float>(sy) - CY;
            if (dx * dx + dy * dy < (R + 6.0f) * (R + 6.0f)) continue;
            cacheLv_[sy * W + sx] = ((rng & 7u) == 0u) ? 2 : 1;
        }

        // Half vector for ocean glint
        float hx = lx, hy = ly, hz = lz + 1.0f;
        const float hlen = sqrtf(hx * hx + hy * hy + hz * hz);
        hx /= hlen; hy /= hlen; hz /= hlen;

        // 2) Shade precomputed active pixels from PSRAM LUT
        for (uint32_t i = 0; i < lutCount_; ++i) {
            const LutEntry e = lut_[i];
            const int pxIdx = e.pixIdx;
            const int x = pxIdx % W;
            const int y = pxIdx / W;
            const float nx = static_cast<float>(e.nx) * (1.0f / 127.0f);
            const float ny = static_cast<float>(e.ny) * (1.0f / 127.0f);
            const float nz = static_cast<float>(e.nz) * (1.0f / 127.0f);
            const float ndl = nx * lx + ny * ly + nz * lz;

            const int rotU = (e.u + uShift) & 255;
            if (e.altQ == 0) {
                if (!grayMode) {
                    if (nz < 0.08f) {
                        cacheLv_[pxIdx] = (ndl > -0.25f) ? 3 : 0;
                    } else if (ndl > 0.05f) {
                        const uint8_t alb = unpack2bProgmem(kEarthAlbedo2b, rotU, e.v);
                        const float cA = sampleCloudAlphaBilinear(static_cast<float>(e.u) + cloudOffU,
                                                                  static_cast<float>(e.v) + cloudDriftV,
                                                                  useLiveClouds);
                        if ((alb >= 2 || cA > 0.58f) && ((x + y) & 1) == 0) cacheLv_[pxIdx] = 2;
                    } else {
                        const uint8_t ngt = unpack2bProgmem(kEarthNight2b, rotU, e.v);
                        if (ngt >= 3) cacheLv_[pxIdx] = 3;
                    }
                    continue;
                }

                // Inside planet disk (stationary crust + bilinear drifting clouds!)
                const uint8_t albQ = unpack2bProgmem(kEarthAlbedo2b, rotU, e.v);
                const float cloudAlpha = sampleCloudAlphaBilinear(static_cast<float>(e.u) + cloudOffU,
                                                                  static_cast<float>(e.v) + cloudDriftV,
                                                                  useLiveClouds);
                const uint8_t ngtQ = unpack2bProgmem(kEarthNight2b, rotU, e.v);

                static constexpr float kAlbLut[4] = { 0.08f, 0.36f, 0.54f, 0.70f };
                const float baseAlb = kAlbLut[albQ];
                const float surfAlb = baseAlb * (1.0f - cloudAlpha * 0.80f) + 0.96f * (cloudAlpha * 0.80f);

                float spec = 0.0f;
                if (albQ == 0 && ndl > 0.05f) {
                    const float ndh = std::max(0.0f, nx * hx + ny * hy + nz * hz);
                    const float p4 = ndh * ndh * ndh * ndh;
                    spec = p4 * p4 * p4 * 0.30f * smoothstep(0.0f, 0.35f, ndl);
                }

                const float lambert = std::max(0.0f, ndl);
                const float twilight = smoothstep(-0.18f, 0.16f, ndl);
                float rad = surfAlb * (0.02f + 0.98f * lambert) * (0.14f + 0.86f * twilight) + spec * (1.0f - cloudAlpha * 0.72f);

                // Fresnel inner atmospheric scatter: (1 - N·V)^4
                const float omv = 1.0f - nz;
                const float omv2 = omv * omv;
                const float fresnel = omv2 * omv2;
                const float sunLimb = smoothstep(-0.35f, 0.45f, ndl);
                rad = clamp01(rad + fresnel * (0.10f + 0.90f * sunLimb) * 0.62f);

                // Razor-thin inner limb line
                if (nz < 0.095f) {
                    cacheLv_[pxIdx] = (sunLimb > 0.42f) ? 3 : ((sunLimb > 0.14f) ? 2 : 1);
                    continue;
                }

                // Night side NASA Black Marble 2016 pinpoint city lights
                const float nightMask = smoothstep(0.06f, -0.16f, ndl);
                if (nightMask > 0.20f && ngtQ > 0) {
                    uint32_t h = (static_cast<uint32_t>(x) * 374761393u) ^ (static_cast<uint32_t>(y) * 668265263u);
                    h = (h ^ (h >> 13)) * 1274126177u;
                    const float spark = static_cast<float>((h ^ (h >> 16)) & 0xFFu) * (1.0f / 255.0f);
                    const float vis = (1.0f - cloudAlpha * 0.38f) * nightMask;
                    if (ngtQ >= 3 && vis > 0.35f && spark > 0.40f) {
                        cacheLv_[pxIdx] = 3;
                        continue;
                    } else if (ngtQ == 2 && vis > 0.30f && spark > 0.48f) {
                        cacheLv_[pxIdx] = (spark > 0.72f) ? 2 : 1;
                        continue;
                    } else if (ngtQ == 1 && vis > 0.50f && spark > 0.72f) {
                        cacheLv_[pxIdx] = 1;
                        continue;
                    }
                }

                cacheLv_[pxIdx] = dither4(rad, x, y);
            } else {
                // Outside planet edge: Fresnel atmospheric limb glow
                const float alt = static_cast<float>(e.altQ) * 0.1f;
                const float sunFactor = smoothstep(-0.32f, 0.48f, ndl);
                if (!grayMode) {
                    if (e.v == 1 && sunFactor > 0.45f) cacheLv_[pxIdx] = 3;
                    continue;
                }
                if (e.v == 1 && sunFactor > 0.48f) {
                    cacheLv_[pxIdx] = 3;
                } else if (e.v <= 2 && e.v > 0 && sunFactor <= 0.48f && sunFactor > 0.08f) {
                    cacheLv_[pxIdx] = 1;
                } else {
                    const float scaleH = 0.85f + 1.85f * sunFactor;
                    const float glow = (0.14f + 0.78f * sunFactor) * expf(-alt / scaleH);
                    if (glow > 0.10f) {
                        cacheLv_[pxIdx] = dither4(glow, x, y);
                    }
                }
            }
        }
    }

    LutEntry* lut_ = nullptr;
    uint32_t lutCount_ = 0;
    bool lutTried_ = false;
    uint8_t* liveClouds2b_ = nullptr;
    uint32_t liveCloudsUpdatedMs_ = 0;
    uint32_t liveCloudsSeq_ = 0;
    uint8_t cacheLv_[W * H]{};
    bool cacheValid_ = false;
    bool cacheGray_ = true;
    int16_t cacheLonQ_ = 0x7FFF;
    bool cacheUseLive_ = false;
    uint32_t cacheCloudSeq_ = 0;
    uint16_t cacheMinKey_ = 0xFFFF;
    uint32_t cacheBucket_ = 0xFFFFFFFFUL;
};
