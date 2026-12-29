#include "apps/app_lab.h"
#include "ui/m3e_kit.h"
#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ============================================================================
// AppLab3d — rotating 3D wireframe cube (60 FPS) + live VFD FPS/INT + BAM state
// ============================================================================
void AppLab3d::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    speedLevel_ = 1;
}

bool AppLab3d::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    if (ev == WheelEvent::OK_SHORT) {
        cfg.grayMode = cfg.grayMode ? 0 : 1;
        cfg.bam_lab_mode = (cfg.grayMode != 0);
        return true;
    }
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        if (speedLevel_ == 0) return false; // FW-13 P0: single wheel exits lab3d at lower bound
        speedLevel_--;
        return true;
    }
    if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        if (speedLevel_ == 2) return false; // FW-13 P0: single wheel exits lab3d at upper bound
        speedLevel_++;
        return true;
    }
    return false;
}

void AppLab3d::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const float t = nowMs * 0.001f;
    const float spd = (speedLevel_ == 0) ? 0.55f : ((speedLevel_ == 1) ? 1.15f : 2.0f);
    const float ay = t * spd;
    const float ax = 0.62f + 0.30f * sinf(t * 0.7f);
    const float az = 0.25f * sinf(t * 0.35f);
    const float cy = cosf(ay), sy = sinf(ay);
    const float cx = cosf(ax), sx = sinf(ax);
    const float cz = cosf(az), sz = sinf(az);
    static const float V[8][3] = {
        {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
        {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1}
    };
    static const uint8_t E[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };
    int px[8], py[8];
    float rz[8];
    const float cxm = 192.0f, cym = 31.0f, scale = 15.5f;
    auto rotPoint = [&](float x, float y, float z, float& ox, float& oy, float& oz) {
        const float x1 = x * cy + z * sy;
        const float z1 = -x * sy + z * cy;
        const float y2 = y * cx - z1 * sx;
        const float z2 = y * sx + z1 * cx;
        ox = x1 * cz - y2 * sz;
        oy = x1 * sz + y2 * cz;
        oz = z2;
    };
    for (int i = 0; i < 8; ++i) {
        float x3, y3, z3;
        rotPoint(V[i][0], V[i][1], V[i][2], x3, y3, z3);
        px[i] = static_cast<int>(lroundf(cxm + x3 * scale));
        py[i] = static_cast<int>(lroundf(cym + y3 * scale));
        rz[i] = z3;
    }
    (void)rz;

    const bool g4 = (cfg.grayMode != 0);
    if (g4) {
        // FW-35: solid flat-shaded 3D cube with backface culling + directional light -> L1/L2/L3 + L3 specular edges!
        static const uint8_t F[6][4] = {
            {0, 3, 2, 1}, // -Z back
            {4, 5, 6, 7}, // +Z front
            {0, 1, 5, 4}, // -Y top
            {3, 7, 6, 2}, // +Y bottom
            {0, 4, 7, 3}, // -X left
            {1, 2, 6, 5}, // +X right
        };
        static const float N[6][3] = {
            {0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}
        };
        // Normalized directional key light from top-left-front
        constexpr float lx = -0.46f, ly = -0.56f, lz = 0.69f;
        for (int f = 0; f < 6; ++f) {
            float nx, ny, nz;
            rotPoint(N[f][0], N[f][1], N[f][2], nx, ny, nz);
            if (nz <= 0.0f) continue; // backface cull
            const float ndotl = nx * lx + ny * ly + nz * lz;
            uint8_t shade = GfxCanvas::GRAY_1;
            if (ndotl >= 0.56f)      shade = GfxCanvas::GRAY_3;
            else if (ndotl >= 0.14f) shade = GfxCanvas::GRAY_2;
            const uint8_t i0 = F[f][0], i1 = F[f][1], i2 = F[f][2], i3 = F[f][3];
            gfx.fillTriangleGray(px[i0], py[i0], px[i1], py[i1], px[i2], py[i2], shade);
            gfx.fillTriangleGray(px[i0], py[i0], px[i2], py[i2], px[i3], py[i3], shade);
            // Crisp specular edge highlight (or dark crease on L3 face for unmistakable depth!)
            const uint8_t edgeLv = (shade == GfxCanvas::GRAY_3) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_3;
            gfx.drawLineGray(px[i0], py[i0], px[i1], py[i1], edgeLv);
            gfx.drawLineGray(px[i1], py[i1], px[i2], py[i2], edgeLv);
            gfx.drawLineGray(px[i2], py[i2], px[i3], py[i3], edgeLv);
            gfx.drawLineGray(px[i3], py[i3], px[i0], py[i0], edgeLv);
        }
    } else {
        for (int e = 0; e < 12; ++e) {
            gfx.drawLine(px[E[e][0]], py[E[e][0]], px[E[e][1]], py[E[e][1]], true);
        }
        for (int i = 0; i < 8; ++i) {
            M3eKit::drawCircleFill(gfx, px[i], py[i], 1.5f, true);
        }
    }

    // Left HUD column
    M3eKit::drawPillFilled(gfx, 4, 2, 74, 14, true, true);
    gfx.drawTextMix(9, 4, g4 ? (zh ? "3D 光影" : "3D SHADE") : (zh ? "3D 线框" : "3D LAB"), false);
    char buf[32];
    snprintf(buf, sizeof(buf), "FPS %2.0f", static_cast<double>(snap.vfdFps));
    gfx.drawTextGray(6, 19, buf, 1, GfxCanvas::GRAY_2);
    snprintf(buf, sizeof(buf), "INT %3.0fHZ", static_cast<double>(snap.vfdIntHz));
    gfx.drawTextGray(6, 29, buf, 1, GfxCanvas::GRAY_2);
    snprintf(buf, sizeof(buf), "BAM %4.1f", static_cast<double>(snap.vfdBamHz));
    gfx.drawTextGray(6, 39, buf, 1, GfxCanvas::GRAY_3);
    // 4-GRAY / 1-BIT mode pill
    if (g4) {
        M3eKit::drawPillFilled(gfx, 4, 50, 52, 12, true, true);
        gfx.drawText35(10, 54, "4-GRAY", false, 4);
    } else {
        M3eKit::drawSquircleOutlined(gfx, 4, 50, 52, 12, 6, true, false);
        gfx.drawText35(10, 54, "1-BIT", true, 4);
    }
    // Footer hint (small)
    gfx.drawText35Gray(64, 54, "OK:4G/1B  <>:SPD", GfxCanvas::GRAY_1, 4);
}

uint8_t AppLab3d::getWakeZones(const SensorSnapshot&, const DeviceSettings&,
                               WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto put = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h, uint8_t s, uint8_t l, uint8_t f) {
        if (n >= maxZones) return;
        outZones[n].x = x; outZones[n].y = y; outZones[n].w = w; outZones[n].h = h;
        outZones[n].startPct = s; outZones[n].lockPct = l; outZones[n].flags = f; outZones[n].group = 0;
        n++;
    };
    put(4, 2, 70, 14, 6, 28, WZ_FAST);
    put(124, 8, 126, 46, 14, 62, 0);
    put(4, 19, 70, 44, 30, 78, 0);
    put(4, 50, 240, 12, 70, 96, WZ_STUBBORN | WZ_NO_JITTER);
    return n;
}

// ============================================================================
// AppMusicBox — 6 built-in 8-bit tunes with bouncing note/spectrum animation
// ============================================================================
namespace {
const char* const BOX_NAMES_CN[6] = {"小星星", "欢乐颂", "音阶练习", "铃儿响叮当", "生日快乐", "风铃和弦"};
const char* const BOX_NAMES_EN[6] = {"TWINKLE", "ODE TO JOY", "8-BIT SCALE", "JINGLE BELLS", "HAPPY BDAY", "CHIME ARP"};
}

void AppMusicBox::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    playing_ = false;
    buzzer_.stop();
}

void AppMusicBox::onExit() {
    if (buzzer_.isBoxTunePlaying()) buzzer_.stop();
    playing_ = false;
}

bool AppMusicBox::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    const bool allowGameSfx = cfg.buzzerEnabled(BZM_LAB_GAME);
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        tuneIdx_ = static_cast<uint8_t>((tuneIdx_ + Buzzer::BOX_TUNE_COUNT - 1) % Buzzer::BOX_TUNE_COUNT);
        if (playing_ && allowGameSfx) { buzzer_.stop(); buzzer_.playBoxTune(tuneIdx_); startedMs_ = millis(); }
        return true;
    }
    if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        tuneIdx_ = static_cast<uint8_t>((tuneIdx_ + 1) % Buzzer::BOX_TUNE_COUNT);
        if (playing_ && allowGameSfx) { buzzer_.stop(); buzzer_.playBoxTune(tuneIdx_); startedMs_ = millis(); }
        return true;
    }
    if (ev == WheelEvent::OK_SHORT) {
        if (playing_ && buzzer_.isBoxTunePlaying()) {
            buzzer_.stop();
            playing_ = false;
        } else if (allowGameSfx) {
            buzzer_.playBoxTune(tuneIdx_);
            playing_ = buzzer_.isBoxTunePlaying();
            startedMs_ = millis();
        }
        return true;
    }
    return false;
}

void AppMusicBox::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)snap;
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    if (playing_ && !buzzer_.isBoxTunePlaying() && (nowMs - startedMs_) > 400UL) {
        playing_ = false; // finished naturally or muted
    }
    const char* mTitle = zh ? "8-bit 音乐盒" : "8-BIT MUSIC BOX";
    M3eKit::drawPillFilled(gfx, 4, 2, gfx.measureTextMix(mTitle) + 12, 14, true, true);
    gfx.drawTextMix(10, 4, mTitle, false);
    if (playing_) {
        M3eKit::drawPillFilled(gfx, 200, 2, 48, 13, true, true);
        gfx.drawText35(209, 6, "PLAY", false, 4);
    } else {
        M3eKit::drawSquircleOutlined(gfx, 200, 2, 48, 13, 6, true, false);
        gfx.drawText35(208, 6, "PAUSE", true, 4);
    }

    char info[40];
    snprintf(info, sizeof(info), "%u/%u  %s", static_cast<unsigned>(tuneIdx_ + 1),
             static_cast<unsigned>(Buzzer::BOX_TUNE_COUNT),
             zh ? BOX_NAMES_CN[tuneIdx_] : BOX_NAMES_EN[tuneIdx_]);
    gfx.drawTextMix(8, 19, info, true);

    // Animated 20-bar 1-bit bouncing spectrum + note glyphs
    const float t = nowMs * 0.001f;
    // FW-13 P1: spectrum bars clamped y<=49 so they never touch y=52..57 control hint
    for (int i = 0; i < 20; ++i) {
        const float ph = t * 6.0f + i * 0.62f;
        float hgt = 4.0f + 6.0f * (0.5f + 0.5f * sinf(ph) * (0.6f + 0.4f * sinf(t * 2.1f + i * 0.3f)));
        if (!playing_) hgt = 2.0f + ((i & 1) ? 1.0f : 0.0f);
        int bh = static_cast<int>(lroundf(hgt));
        if (bh < 1) bh = 1;
        if (bh > 8) bh = 8;
        const int x = 8 + i * 11;
        gfx.fillRect(x, 49 - bh, 7, bh, true);
    }
    // Two bouncing 3x5 notes on the right
    for (int k = 0; k < 2; ++k) {
        const int nx = 232 + k * 8;
        const float nyF = 30.0f + (playing_ ? 8.0f * sinf(t * 4.0f + k * 1.7f) : 0.0f);
        const int ny = static_cast<int>(lroundf(nyF));
        // Tiny 1-bit eighth note (head + stem + flag)
        M3eKit::drawCircleFill(gfx, nx + 2, ny + 5, 2.0f, true);
        gfx.fillRect(nx + 3, ny, 1, 6, true);
        gfx.fillRect(nx + 4, ny, 2, 1, true);
        gfx.fillRect(nx + 5, ny + 1, 1, 2, true);
    }
    M3eKit::drawText35RightHalo(gfx, "< > TUNE  OK PLAY/PAUSE", 247, 52, true, 4);
}

// ============================================================================
// AppLabGame — 253x63 wide Breakout (wheel paddle, OK launch/restart, buzzer SFX)
// ============================================================================
namespace {
constexpr int GAME_COLS = 12;
constexpr int GAME_ROWS = 3;
constexpr int BRICK_X = 5;
constexpr int BRICK_Y = 12;
constexpr int BRICK_W = 19;
constexpr int BRICK_H = 5;
constexpr int BRICK_GAP = 1;
constexpr int PADDLE_W = 28;
constexpr int PADDLE_H = 4;
constexpr int PADDLE_Y = 56;
}

void AppLabGame::resetGame() {
    memset(bricks_, 1, sizeof(bricks_));
    paddleX_ = 112.0f;
    score_ = 0;
    gameOver_ = false;
    cleared_ = false;
    launched_ = false;
    lastMs_ = 0;
    ballX_ = paddleX_ + PADDLE_W * 0.5f;
    ballY_ = PADDLE_Y - 3.0f;
    vx_ = 92.0f;
    vy_ = -86.0f;
}

bool AppLabGame::brickSolid(int row, int col) const {
    if (row < 0 || row >= GAME_ROWS || col < 0 || col >= GAME_COLS) return false;
    return bricks_[row][col] != 0;
}

void AppLabGame::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    resetGame();
}

bool AppLabGame::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings&) {
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        paddleX_ -= 12.0f;
        if (paddleX_ < 2.0f) paddleX_ = 2.0f;
        if (!launched_) ballX_ = paddleX_ + PADDLE_W * 0.5f;
        return true;
    }
    if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        paddleX_ += 12.0f;
        if (paddleX_ > GfxCanvas::W - PADDLE_W - 2) paddleX_ = static_cast<float>(GfxCanvas::W - PADDLE_W - 2);
        if (!launched_) ballX_ = paddleX_ + PADDLE_W * 0.5f;
        return true;
    }
    if (ev == WheelEvent::OK_SHORT) {
        if (gameOver_ || cleared_) {
            resetGame();
            return true;
        }
        if (!launched_) {
            launched_ = true;
            lastMs_ = 0;
            buzzer_.playConfirmBeep();
        }
        return true;
    }
    return false;
}

void AppLabGame::stepPhysics(uint32_t nowMs) {
    if (gameOver_ || cleared_) { lastMs_ = nowMs; return; }
    if (!launched_) {
        ballX_ = paddleX_ + PADDLE_W * 0.5f;
        ballY_ = PADDLE_Y - 3.0f;
        lastMs_ = nowMs;
        return;
    }
    if (lastMs_ == 0) { lastMs_ = nowMs; return; }
    float dt = (nowMs - lastMs_) * 0.001f;
    lastMs_ = nowMs;
    if (dt <= 0.0f) return;
    if (dt > 0.05f) dt = 0.05f;

    // 2 sub-steps for robust collision at 30 FPS
    for (int step = 0; step < 2; ++step) {
        const float h = dt * 0.5f;
        ballX_ += vx_ * h;
        ballY_ += vy_ * h;

        // Side walls
        if (ballX_ < 2.0f) { ballX_ = 2.0f; vx_ = fabsf(vx_); buzzer_.playClick(); }
        if (ballX_ > GfxCanvas::W - 3) { ballX_ = static_cast<float>(GfxCanvas::W - 3); vx_ = -fabsf(vx_); buzzer_.playClick(); }
        // Top HUD wall
        if (ballY_ < 10.0f) { ballY_ = 10.0f; vy_ = fabsf(vy_); buzzer_.playClick(); }

        // Paddle bounce
        if (vy_ > 0.0f && ballY_ + 1.5f >= PADDLE_Y && ballY_ <= PADDLE_Y + PADDLE_H + 2.0f &&
            ballX_ >= paddleX_ - 2.0f && ballX_ <= paddleX_ + PADDLE_W + 2.0f) {
            ballY_ = PADDLE_Y - 1.5f;
            vy_ = -fabsf(vy_);
            const float rel = (ballX_ - (paddleX_ + PADDLE_W * 0.5f)) / (PADDLE_W * 0.5f);
            vx_ = 92.0f * ((rel < -0.25f) ? -1.0f : ((rel > 0.25f) ? 1.0f : ((vx_ >= 0.0f) ? 0.85f : -0.85f)));
            buzzer_.playClick();
        }

        // Brick collisions (at most one per sub-step)
        if (ballY_ >= BRICK_Y - 1.0f && ballY_ <= BRICK_Y + GAME_ROWS * (BRICK_H + BRICK_GAP) + 1.0f) {
            const int col = static_cast<int>((ballX_ - BRICK_X) / (BRICK_W + BRICK_GAP));
            const int row = static_cast<int>((ballY_ - BRICK_Y) / (BRICK_H + BRICK_GAP));
            if (brickSolid(row, col)) {
                bricks_[row][col] = 0;
                score_ = static_cast<uint16_t>(score_ + 10);
                // Bounce from nearest edge
                const float brickCx = BRICK_X + col * (BRICK_W + BRICK_GAP) + BRICK_W * 0.5f;
                const float brickCy = BRICK_Y + row * (BRICK_H + BRICK_GAP) + BRICK_H * 0.5f;
                if (fabsf(ballX_ - brickCx) / (BRICK_W * 0.5f) > fabsf(ballY_ - brickCy) / (BRICK_H * 0.5f)) {
                    vx_ = -vx_;
                } else {
                    vy_ = -vy_;
                }
                buzzer_.playConfirmBeep();
                bool any = false;
                for (int r = 0; r < GAME_ROWS; ++r)
                    for (int c = 0; c < GAME_COLS; ++c)
                        if (bricks_[r][c]) any = true;
                if (!any) {
                    cleared_ = true;
                    buzzer_.playPomodoroWin();
                }
            }
        }

        // Bottom lose
        if (ballY_ > GfxCanvas::H + 2) {
            gameOver_ = true;
            buzzer_.playMessage();
            break;
        }
    }
}

void AppLabGame::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)snap;
    // Fixed-timestep safety: keep lastMs_ fresh even when app not active? onEnter resets.
    if (lastMs_ == 0 || (nowMs - lastMs_) > 150UL) lastMs_ = nowMs;
    stepPhysics(nowMs);
    gfx.clear(false);
    const bool zh = (cfg.language == 1);

    // HUD
    char hud[24];
    (void)zh;
    snprintf(hud, sizeof(hud), "SCORE %u", static_cast<unsigned>(score_));
    M3eKit::drawText35Halo(gfx, hud, 5, 4, true, 4);
    M3eKit::drawText35RightHalo(gfx, "L/R MOVE  OK FIRE", 247, 4, true, 4);

    // Bricks
    for (int r = 0; r < GAME_ROWS; ++r) {
        for (int c = 0; c < GAME_COLS; ++c) {
            if (!bricks_[r][c]) continue;
            const int x = BRICK_X + c * (BRICK_W + BRICK_GAP);
            const int y = BRICK_Y + r * (BRICK_H + BRICK_GAP);
            if (r == 0) gfx.fillRoundRect(x, y, BRICK_W, BRICK_H, 1, true);
            else if (r == 1) gfx.fillRoundRect(x, y, BRICK_W, BRICK_H, 1, true);
            else { gfx.fillRoundRect(x, y, BRICK_W, BRICK_H, 1, true); gfx.fillRect(x + 2, y + 2, BRICK_W - 4, 1, false); }
        }
    }

    // Paddle + ball
    gfx.fillRoundRect(static_cast<int>(lroundf(paddleX_)), PADDLE_Y, PADDLE_W, PADDLE_H, 2, true);
    M3eKit::drawCircleFill(gfx, ballX_, ballY_, 1.8f, true);
    if (!launched_ && !gameOver_ && !cleared_) {
        gfx.drawText35(108, 46, "OK FIRE", true, 4);
    }
    if (gameOver_) {
        gfx.fillRect(56, 20, 140, 22, false);
        gfx.drawRect(56, 20, 140, 22, true);
        gfx.drawText35(78, 24, zh ? "GAME OVER" : "GAME OVER", true, 4);
        gfx.drawText35(70, 33, "PRESS OK TO RETRY", true, 4);
    } else if (cleared_) {
        gfx.fillRect(56, 20, 140, 22, false);
        gfx.drawRect(56, 20, 140, 22, true);
        gfx.drawText35(84, 24, "STAGE CLEAR!", true, 4);
        gfx.drawText35(72, 33, "PRESS OK TO PLAY", true, 4);
    }
}

// ============================================================================
// FW-07 independent wake zones for AppMusicBox and AppLabGame (253x63 exact)
// ============================================================================
uint8_t AppMusicBox::getWakeZones(const SensorSnapshot&, const DeviceSettings&,
                                  WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto add = [&](int x, int y, int w, int h, uint8_t s, uint8_t l, uint8_t f, uint8_t g) {
        if (n >= maxZones) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x > 252) x = 252;
        if (y > 62) y = 62;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 253 - x) w = 253 - x;
        if (h > 63 - y) h = 63 - y;
        outZones[n].x = static_cast<uint16_t>(x);
        outZones[n].y = static_cast<uint8_t>(y);
        outZones[n].w = static_cast<uint16_t>(w);
        outZones[n].h = static_cast<uint8_t>(h);
        outZones[n].startPct = s;
        outZones[n].lockPct = l;
        outZones[n].flags = f;
        outZones[n].group = g;
        ++n;
    };
    add(4, 2, 150, 14, 5, 24, WZ_FAST, 0);       // title pill
    add(196, 2, 52, 14, 12, 36, WZ_NO_JITTER, 0); // PLAY/PAUSE pill
    add(8, 19, 180, 10, 18, 44, 0, 1);           // tune info line
    add(8, 44, 70, 15, 26, 58, 0, 2);            // spectrum bars 0..5
    add(78, 40, 70, 19, 32, 66, 0, 2);           // spectrum bars 6..11
    add(148, 42, 72, 17, 38, 74, 0, 2);          // spectrum bars 12..18
    add(226, 20, 24, 30, 48, 82, 0, 3);          // bouncing notes
    add(64, 52, 183, 7, 76, 96, WZ_STUBBORN | WZ_NO_JITTER, 3);
    return n;
}

uint8_t AppLabGame::getWakeZones(const SensorSnapshot&, const DeviceSettings&,
                                 WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto add = [&](int x, int y, int w, int h, uint8_t s, uint8_t l, uint8_t f, uint8_t g) {
        if (n >= maxZones) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x > 252) x = 252;
        if (y > 62) y = 62;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 253 - x) w = 253 - x;
        if (h > 63 - y) h = 63 - y;
        outZones[n].x = static_cast<uint16_t>(x);
        outZones[n].y = static_cast<uint8_t>(y);
        outZones[n].w = static_cast<uint16_t>(w);
        outZones[n].h = static_cast<uint8_t>(h);
        outZones[n].startPct = s;
        outZones[n].lockPct = l;
        outZones[n].flags = f;
        outZones[n].group = g;
        ++n;
    };
    add(4, 2, 110, 9, 4, 22, WZ_FAST, 0);          // SCORE HUD
    add(120, 2, 129, 9, 8, 28, WZ_NO_JITTER, 0);   // controls hint
    add(4, 11, 245, 8, 12, 36, 0, 1);              // brick row 0
    add(4, 18, 245, 8, 16, 42, 0, 1);              // brick row 1
    add(4, 25, 245, 8, 20, 48, 0, 1);              // brick row 2
    add(4, 42, 245, 22, 30, 68, 0, 2);             // paddle + ball lane
    add(56, 20, 140, 22, 62, 92, WZ_STUBBORN, 3);  // GAME OVER / CLEAR overlay
    return n;
}
