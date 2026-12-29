#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gfx_canvas.h"

// ============================================================================
// #V12-B: Pure C++ 4-Level Phosphor Persistence Conway's Game of Life
//   - Grid: 124 x 26 (2x2 px cells -> x=2..249, y=10..61)
//   - HUD:  y=1..7 crisp single-line telemetry ("LIFE 4G · G0128 · P412")
//   - 4-Level Grayscale Trail:
//       age == 3 (alive)      -> L3 (100% bright phosphor)
//       age == 2 (died 1 gen) -> L2 (67% soft afterglow)
//       age == 1 (died 2 gen) -> L1 (33% dim cyan residue)
//       age == 0 (dead >=3)   -> L0 (pure black)
//   - Presets: 0 = Random soup, 1 = Gosper Glider Gun, 2 = Pulsar
// ============================================================================
class LifeGray4 {
public:
    static constexpr int GW = 124;
    static constexpr int GH = 26;
    static constexpr int OX = 2;
    static constexpr int OY = 10;

    enum Preset : uint8_t { PRESET_RANDOM = 0, PRESET_GLIDER_GUN = 1, PRESET_PULSAR = 2, PRESET_COUNT = 3 };

    void seed(Preset preset, uint32_t seedVal = 0x5A17C391u) {
        preset_ = static_cast<uint8_t>(preset % PRESET_COUNT);
        gen_ = 0;
        memset(age_, 0, sizeof(age_));
        memset(nextAlive_, 0, sizeof(nextAlive_));

        if (preset_ == PRESET_RANDOM) {
            uint32_t s = seedVal ? seedVal : 0xA5A51234u;
            for (int y = 0; y < GH; ++y) {
                for (int x = 0; x < GW; ++x) {
                    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                    if ((s % 100u) < 28u) age_[y * GW + x] = 3;
                }
            }
        } else if (preset_ == PRESET_GLIDER_GUN) {
            // Classic Bill Gosper Glider Gun (36x9), offset neatly at top-left
            static const int8_t gun[][2] = {
                {0,4},{0,5},{1,4},{1,5},
                {10,4},{10,5},{10,6},{11,3},{11,7},{12,2},{12,8},{13,2},{13,8},
                {14,5},{15,3},{15,7},{16,4},{16,5},{16,6},{17,5},
                {20,2},{20,3},{20,4},{21,2},{21,3},{21,4},{22,1},{22,5},
                {24,0},{24,1},{24,5},{24,6},
                {34,2},{34,3},{35,2},{35,3}
            };
            const int bx = 12, by = 3;
            for (size_t i = 0; i < sizeof(gun) / sizeof(gun[0]); ++i) {
                setAlive(bx + gun[i][0], by + gun[i][1]);
            }
            // Add a second mirrored gun on right half for gorgeous colliding waves!
            const int bx2 = 110;
            for (size_t i = 0; i < sizeof(gun) / sizeof(gun[0]); ++i) {
                setAlive(bx2 - gun[i][0], by + gun[i][1] + 4);
            }
        } else {
            // Twin classic period-3 Pulsars (13x13) symmetrically placed
            static const int8_t q[][2] = {
                {2,0},{3,0},{4,0},{0,2},{0,3},{0,4},{5,2},{5,3},{5,4},{2,5},{3,5},{4,5}
            };
            const int centers[3][2] = { {28, 13}, {62, 13}, {96, 13} };
            for (int c = 0; c < 3; ++c) {
                for (size_t i = 0; i < sizeof(q) / sizeof(q[0]); ++i) {
                    const int dx = q[i][0], dy = q[i][1];
                    setAlive(centers[c][0] + dx, centers[c][1] + dy);
                    setAlive(centers[c][0] - dx, centers[c][1] + dy);
                    setAlive(centers[c][0] + dx, centers[c][1] - dy);
                    setAlive(centers[c][0] - dx, centers[c][1] - dy);
                }
            }
        }
        recount();
    }

    void step() {
        for (int y = 0; y < GH; ++y) {
            for (int x = 0; x < GW; ++x) {
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = (y + dy + GH) % GH;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int nx = (x + dx + GW) % GW;
                        if (age_[ny * GW + nx] == 3) n++;
                    }
                }
                const bool alive = (age_[y * GW + x] == 3);
                nextAlive_[y * GW + x] = alive ? (n == 2 || n == 3) : (n == 3);
            }
        }
        uint16_t pop = 0;
        for (int i = 0; i < GW * GH; ++i) {
            if (nextAlive_[i]) {
                age_[i] = 3;
                pop++;
            } else if (age_[i] > 0) {
                age_[i]--;
            }
        }
        pop_ = pop;
        gen_++;
    }

    void render(GfxCanvas& gfx, uint8_t speedIdx = 2) const {
        static const char* const PRESET_TAG[PRESET_COUNT] = { "RAND", "GUN", "PLSR" };
        static const char* const SPEED_TAG[4] = { "PAUSE", "SLOW", "MID", "FAST" };

        gfx.clear(false);
        const bool g4 = gfx.grayEnabled();

        // Top minimalist HUD (y=1..7, crisp 3x5 ASCII with wide center clearance, zero '??' or collision!)
        char hudL[36];
        snprintf(hudL, sizeof(hudL), "LIFE4G  G%04lu  P%03u",
                 static_cast<unsigned long>(gen_ % 10000UL), static_cast<unsigned>(pop_));
        char hudR[36];
        snprintf(hudR, sizeof(hudR), "%s %s  SW2:EXIT", PRESET_TAG[preset_], SPEED_TAG[speedIdx & 3]);
        const int rw = gfx.measureText35Width(hudR, 4);
        if (g4) {
            gfx.drawText35Gray(2, 2, hudL, GfxCanvas::GRAY_3, 4);
            gfx.drawText35Gray(GfxCanvas::W - 2 - rw, 2, hudR, GfxCanvas::GRAY_2, 4);
            gfx.drawHLineGray(0, 9, GfxCanvas::W, GfxCanvas::GRAY_1);
        } else {
            gfx.drawText35(2, 2, hudL, true, 4);
            gfx.drawText35(GfxCanvas::W - 2 - rw, 2, hudR, true, 4);
            gfx.drawHLine(0, 9, GfxCanvas::W, true);
        }

        // 124 x 26 grid -> 2x2 px cells with true 4-level phosphor decay
        for (int y = 0; y < GH; ++y) {
            const int py = OY + y * 2;
            for (int x = 0; x < GW; ++x) {
                const uint8_t a = age_[y * GW + x];
                if (a == 0) continue;
                const int px = OX + x * 2;
                if (g4) {
                    const uint8_t lv = (a >= 3) ? GfxCanvas::GRAY_3
                                     : ((a == 2) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
                    gfx.setPixelGray(px,     py,     lv);
                    gfx.setPixelGray(px + 1, py,     lv);
                    gfx.setPixelGray(px,     py + 1, lv);
                    gfx.setPixelGray(px + 1, py + 1, lv);
                } else if (a >= 3) {
                    gfx.setPixel(px,     py,     true);
                    gfx.setPixel(px + 1, py,     true);
                    gfx.setPixel(px,     py + 1, true);
                    gfx.setPixel(px + 1, py + 1, true);
                }
            }
        }
    }

    uint32_t generation() const { return gen_; }
    uint16_t population() const { return pop_; }
    uint8_t preset() const { return preset_; }

private:
    void setAlive(int x, int y) {
        if (x >= 0 && x < GW && y >= 0 && y < GH) age_[y * GW + x] = 3;
    }
    void recount() {
        uint16_t p = 0;
        for (int i = 0; i < GW * GH; ++i) if (age_[i] == 3) p++;
        pop_ = p;
    }

    uint8_t age_[GW * GH]{};
    uint8_t nextAlive_[GW * GH]{};
    uint32_t gen_ = 0;
    uint16_t pop_ = 0;
    uint8_t preset_ = 0;
};
