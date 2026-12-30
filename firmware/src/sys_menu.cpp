#include "sys_state.h"

bool labHasPlugin() {
    return pluginSlot().inspect().installed;
}
uint8_t labActiveCount() {
    // v1.2.2: always append explicit "<- BACK" row at the end of MODULES submenu
    return static_cast<uint8_t>(LAB_BASE_COUNT + (labHasPlugin() ? 1 : 0) + 1);
}

const char* menuLabel(uint8_t idx) {
    static const char* const LABELS_EN[MENU_ITEM_COUNT] = {
        "LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME",
        "WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"
    };
    static const char* const LABELS_CN[MENU_ITEM_COUNT] = {
        "系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量",
        "拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"
    };
    if (idx >= MENU_ITEM_COUNT) return "";
    return (gCfg.language == 1) ? LABELS_CN[idx] : LABELS_EN[idx];
}

const char* labLabel(uint8_t idx) {
    static const char* const LABELS_EN[LAB_BASE_COUNT] = {
        "RETRO VIDEO", "3D WIREFRAME & BAM", "8-BIT MUSIC BOX", "WIDE MINI GAME"
    };
    static const char* const LABELS_CN[LAB_BASE_COUNT] = {
        "复古视频", "3D 线框 & BAM", "8-bit 音乐盒", "宽屏小游戏"
    };
    const uint8_t lc = labActiveCount();
    if (idx == static_cast<uint8_t>(lc - 1)) {
        return (gCfg.language == 1) ? "<- 返回" : "<- BACK";
    }
    if (labHasPlugin() && idx == LAB_PLUGIN) {
        static char pBuf[48];
        const PluginSlotManager::SlotInfo info = pluginSlot().inspect();
        if (gCfg.language == 1) snprintf(pBuf, sizeof(pBuf), "启动插件槽 (%.22s)", info.name[0] ? info.name : "PLUGIN");
        else                    snprintf(pBuf, sizeof(pBuf), "PLUGIN: %.22s", info.name[0] ? info.name : "APP");
        return pBuf;
    }
    if (idx >= LAB_BASE_COUNT) return "";
    return (gCfg.language == 1) ? LABELS_CN[idx] : LABELS_EN[idx];
}


void syncMenuTargets(bool snapNow) {
    const uint8_t count = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
    if (gLabOpen && gMenuLabIdx >= count) {
        gMenuLabIdx = count > 0 ? static_cast<uint8_t>(count - 1) : 0;
        gMenuLabScrollTop = 0;
    }
    const uint8_t idx = gLabOpen ? gMenuLabIdx : gMenuIdx;
    uint8_t& scrollTop = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
    if (idx < scrollTop) scrollTop = idx;
    if (idx >= scrollTop + 4) scrollTop = static_cast<uint8_t>(idx - 3);

    const int relRow = static_cast<int>(idx) - static_cast<int>(scrollTop);
    const float tgtY = (gCfg.uiTheme == 1)
        ? static_cast<float>(2 + relRow * 15)
        : static_cast<float>(7 + relRow * 13);
    const char* lbl = gLabOpen ? labLabel(idx) : menuLabel(idx);
    const int labelW = gCanvas.measureTextMix(lbl);
    const int maxM3eW = gLabOpen ? 175 : 138;
    const float tgtW = (gCfg.uiTheme == 1)
        ? 169.0f
        : static_cast<float>((labelW + 10 > maxM3eW) ? maxM3eW : (labelW + 10));
    const float tgtBar = (gCfg.uiTheme == 1)
        ? static_cast<float>(4 + (count > 1 ? (50 * static_cast<int>(idx)) / (count - 1) : 0))
        : 8.0f + (static_cast<float>(idx) / static_cast<float>(count - 1)) * 37.0f;

    if (snapNow) {
        gMenuSelY.snap(tgtY);
        gMenuSelW.snap(tgtW);
        gMenuBarY.snap(tgtBar);
        gToggleLang.snap(gCfg.language == 1 ? 1.0f : 0.0f);
        gToggleAutoB.snap(gCfg.autoBrightness ? 1.0f : 0.0f);
        gToggleClick.snap(gCfg.buzzer_click ? 1.0f : 0.0f);
        gToggleRadar.snap(gCfg.radarSleepEnabled ? 1.0f : 0.0f);
        gToggleTheme.snap(gCfg.uiTheme == 1 ? 1.0f : 0.0f);
    } else {
        gMenuSelY.setTarget(tgtY);
        gMenuSelW.setTarget(tgtW);
        gMenuBarY.setTarget(tgtBar);
        gToggleLang.setTarget(gCfg.language == 1 ? 1.0f : 0.0f);
        gToggleAutoB.setTarget(gCfg.autoBrightness ? 1.0f : 0.0f);
        gToggleClick.setTarget(gCfg.buzzer_click ? 1.0f : 0.0f);
        gToggleRadar.setTarget(gCfg.radarSleepEnabled ? 1.0f : 0.0f);
        gToggleTheme.setTarget(gCfg.uiTheme == 1 ? 1.0f : 0.0f);
    }
}


void renderAstraQuickMenuStage(float dt) {
    gMenuSelY.step(dt);
    gMenuSelW.step(dt);
    gMenuBarY.step(dt);
    gToggleLang.step(dt);
    gToggleAutoB.step(dt);
    gToggleClick.step(dt);
    gToggleRadar.step(dt);
    gToggleTheme.step(dt);

    if (gCfg.uiTheme == 1) {
        const uint8_t lc = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
        if (gLabOpen && gMenuLabIdx >= lc) {
            gMenuLabIdx = lc > 0 ? static_cast<uint8_t>(lc - 1) : 0;
            gMenuLabScrollTop = 0;
        }
        const uint8_t li = gLabOpen ? gMenuLabIdx : gMenuIdx;
        const uint8_t ls = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
        const char* pluginLbl = (gLabOpen && labHasPlugin()) ? labLabel(LAB_PLUGIN) : nullptr;
        LoneTrailPages::renderAstraMenu(gCanvas, gSnap, gCfg, li % lc, ls, gLabOpen,
            gMenuSelY.val, gMenuSelW.val, gMenuBarY.val, millis(), gMenuEditBri, gMenuEditBuz,
            lc, pluginLbl);
        return;
    }

    gCanvas.clear(false);

    const uint8_t count = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
    if (gLabOpen && gMenuLabIdx >= count) {
        gMenuLabIdx = count > 0 ? static_cast<uint8_t>(count - 1) : 0;
        gMenuLabScrollTop = 0;
    }
    const uint8_t curIdx = gLabOpen ? gMenuLabIdx : gMenuIdx;
    const uint8_t scrollTop = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
    const bool zh = (gCfg.language == 1);

    // 1) Left fixed info rail: 16x16 icon + page meta + clock
    gCanvas.drawIcon16x16(18, 20, AstraIcons::V4_MENU_ICONS_16[gLabOpen ? MITEM_LAB : curIdx], true);
    char meta[16];
    snprintf(meta, sizeof(meta), "%u/%u", static_cast<unsigned>(curIdx + 1), static_cast<unsigned>(count));
    gCanvas.drawText(12, 44, meta, 1, true);
    snprintf(meta, sizeof(meta), "%02u:%02u", gSnap.hour, gSnap.minute);
    gCanvas.drawText(12, 54, meta, 1, true);
    gCanvas.drawVLine(52, 6, 52, true);

    auto drawToggle = [&](int ty, float prog) {
        const int sx = 204;
        const int sy = ty + 1;
        gCanvas.drawRoundRect(sx, sy, 22, 9, 4, true);
        const int knobX = sx + 2 + static_cast<int>(roundf(prog * 12.0f));
        gCanvas.fillRoundRect(knobX, sy + 2, 6, 5, 2, true);
    };

    // 2) Right 4-row scrolling list
    for (int row = 0; row < 4; ++row) {
        const uint8_t idx = static_cast<uint8_t>(scrollTop + row);
        if (idx >= count) break;
        const int ty = 7 + row * 13;
        const char* lbl = gLabOpen ? labLabel(idx) : menuLabel(idx);
        gCanvas.drawTextMixEllipsis(62, ty + 1, 166, lbl, true);

        if (gLabOpen) {
            gCanvas.drawText(236, ty + 2, (idx == static_cast<uint8_t>(count - 1)) ? "<" : ">", 1, true);
        } else if (idx == MITEM_THEME) {
            const char* tt = zh ? (gCfg.uiTheme == 1 ? "莱茵" : "M3E") : (gCfg.uiTheme == 1 ? "RHINE" : "M3E");
            const int tw = gCanvas.measureTextMix(tt);
            gCanvas.drawTextMix(196 - tw, ty + 1, tt, true);
            drawToggle(ty, gToggleTheme.val);
        } else if (idx == MITEM_MANBR) {
            const int lvl = gCfg.autoBrightness
                ? static_cast<int>(constrain((static_cast<int>(gSnap.currentBrightness) * 10 + 250) / 500, 1, 10))
                : static_cast<int>(gCfg.manualBrightLevel);
            for (int c = 0; c < 10; ++c) {
                const int cx = 148 + c * 5;
                if (c < lvl) gCanvas.fillRect(cx, ty + 2, 3, 8, true);
                else         gCanvas.drawRect(cx, ty + 2, 3, 8, true);
            }
            char bbuf[16];
            if (gMenuEditBri) {
                snprintf(bbuf, sizeof(bbuf), "<%u/%u>", static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            } else if (gCfg.autoBrightness) {
                snprintf(bbuf, sizeof(bbuf), "AUTO");
            } else {
                snprintf(bbuf, sizeof(bbuf), "%u/%u", static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            }
            const int bw = gCanvas.measureTextWidth(bbuf, 1);
            gCanvas.drawText(240 - bw, ty + 2, bbuf, 1, true);
            if (gMenuEditBri) gCanvas.invertRoundRect(146, ty, 94, 11, 2);
        } else if (idx == MITEM_BUZZER) {
            const uint8_t vol = (gCfg.buzzer_volume > 8) ? 8 : gCfg.buzzer_volume;
            for (int c = 0; c < 8; ++c) {
                const int cx = 156 + c * 5;
                if (c < vol) gCanvas.fillRect(cx, ty + 2, 3, 8, true);
                else         gCanvas.drawRect(cx, ty + 2, 3, 8, true);
            }
            char bbuf[16];
            if (gMenuEditBuz) {
                snprintf(bbuf, sizeof(bbuf), "<%u/8>", static_cast<unsigned>(vol));
            } else if (vol == 0) {
                snprintf(bbuf, sizeof(bbuf), zh ? "静音" : "MUTE");
            } else {
                snprintf(bbuf, sizeof(bbuf), "%u/8", static_cast<unsigned>(vol));
            }
            const int bw = gCanvas.measureTextMix(bbuf);
            if (zh && vol == 0 && !gMenuEditBuz) gCanvas.drawTextMix(240 - bw, ty + 1, bbuf, true);
            else gCanvas.drawText(240 - bw, ty + 2, bbuf, 1, true);
            if (gMenuEditBuz) gCanvas.invertRoundRect(146, ty, 94, 11, 2);
        } else if (idx == MITEM_WASH || idx == MITEM_LAB) {
            gCanvas.drawText(236, ty + 2, ">", 1, true);
        } else {
            float prog = 0.0f;
            if (idx == MITEM_LANG)       prog = gToggleLang.val;
            else if (idx == MITEM_AUTOB) prog = gToggleAutoB.val;
            else if (idx == MITEM_CLICK) prog = gToggleClick.val;
            else                         prog = gToggleRadar.val;
            if (idx == MITEM_LANG) {
                const char* lt = gCfg.language == 1 ? "中文" : "EN";
                const int lw = gCanvas.measureTextMix(lt);
                gCanvas.drawTextMix(196 - lw, ty + 1, lt, true);
            }
            drawToggle(ty, prog);
        }
    }

    // 3) Spring easing XOR rounded selection capsule
    gCanvas.invertRoundRect(57, gMenuSelY.rounded(), gMenuSelW.rounded(), 11, 2);

    // 4) Right-edge scrollbar
    gCanvas.drawVLine(246, 8, 48, true);
    gCanvas.fillRoundRect(244, gMenuBarY.rounded(), 5, 11, 1, true);
}

void renderAstraQuickMenu(float dt) {
    renderAstraQuickMenuStage(dt);
    // FW-17B Astra menu 220ms crisp micro-displacement entry (gMenuOpenMs)
    if (!gMenuOpen) return;
    const uint32_t el = millis() - gMenuOpenMs;
    if (el >= 220UL) return;
    const float p = static_cast<float>(el) / 220.0f;
    const float e = UiTransitionEngine::easeOutCubic(p);
    const int ox = static_cast<int>(lroundf(8.0f * (1.0f - e)));
    if (ox <= 0) return;
    static uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W];
    static uint8_t tmpLsb[GfxCanvas::BANDS][GfxCanvas::W];
    memcpy(tmp, &gCanvas.raw()[0][0], GfxCanvas::BUF_SIZE);
    const bool g4 = gCanvas.grayEnabled() && (gCanvas.rawLsb() != nullptr);
    if (g4) memcpy(tmpLsb, &(*gCanvas.rawLsb())[0][0], GfxCanvas::BUF_SIZE);
    gCanvas.clear(false);
    for (int y = 0; y < GfxCanvas::H; ++y) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const int sx = x - ox;
            if (sx < 0 || sx >= GfxCanvas::W) continue;
            const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
            const uint8_t msb = (tmp[y >> 3][sx] & mask) ? 2u : 0u;
            const uint8_t lsb = (g4 && (tmpLsb[y >> 3][sx] & mask)) ? 1u : 0u;
            const uint8_t lv = static_cast<uint8_t>(msb | lsb);
            if (lv) gCanvas.setPixelGray(x, y, lv);
        }
    }
}

// V3.8.30-R2: semantic spatial ignition zones for the Astra quick menu.
// Left rail charges first, the 4 rows sputter downward, the XOR capsule locks,
// and the right-edge scrollbar is the stubborn tail element.
uint8_t getAstraMenuWakeZones(WakeZone* out, uint8_t maxZones) {
    if (!out || maxZones == 0) return 0;
    uint8_t n = 0;
    if (gCfg.uiTheme == 1) {
        auto putL = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h, uint8_t s, uint8_t l, uint8_t f) {
            if (n >= maxZones) return;
            WakeZone z{}; z.x = x; z.y = y; z.w = w; z.h = h; z.startPct = s; z.lockPct = l; z.flags = f;
            out[n++] = z;
        };
        const uint8_t cntL = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
        const uint8_t idxL = gLabOpen ? gMenuLabIdx : gMenuIdx;
        const uint8_t topL = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
        putL(2, 0, 245, 9, 4, 22, WZ_FAST | WZ_NO_JITTER);          // header
        putL(2, 12, 48, 50, 8, 40, WZ_NO_JITTER);                    // star-map emblem
        for (uint8_t row = 0; row < 4; ++row) {
            if (static_cast<uint8_t>(topL + row) >= cntL) break;
            putL(54, static_cast<uint8_t>(12 + row * 13), 188, 11,
                 static_cast<uint8_t>(18 + row * 9), static_cast<uint8_t>(44 + row * 12), 0);
        }
        const uint8_t thumb = static_cast<uint8_t>(13 + (cntL > 4 ? (47 * static_cast<int>(idxL)) / (cntL - 1) : 0));
        putL(245, thumb, 6, 9, 82, 100, WZ_STUBBORN | WZ_NO_JITTER); // scrollbar tail
        return n;
    }

    auto put = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h,
                   uint8_t s, uint8_t l, uint8_t f) {
        if (n >= maxZones) return;
        WakeZone z;
        z.x = x;
        z.y = y;
        z.w = w;
        z.h = h;
        z.startPct = s;
        z.lockPct = l;
        z.flags = f;
        z.group = 0;
        out[n++] = z;
    };

    // 1) Left info rail: icon / page counter / clock
    put(14, 20, 24, 22, 5, 28, 0);
    put(8, 42, 34, 10, 8, 34, WZ_NO_JITTER);
    put(8, 52, 34, 11, 11, 38, WZ_NO_JITTER);

    // 2) Fast vertical divider
    put(52, 6, 2, 52, 4, 20, WZ_FAST | WZ_NO_JITTER);

    // 3) Four menu rows (label + toggle knob), staggered top -> bottom
    for (uint8_t row = 0; row < 4; ++row) {
        const uint8_t ty = static_cast<uint8_t>(7 + row * 13);
        const uint8_t s = static_cast<uint8_t>(14 + row * 7);
        put(62, ty, 132, 11, s, static_cast<uint8_t>(s + 22), 0);
        put(202, static_cast<uint8_t>(ty + 1), 26, 10, static_cast<uint8_t>(s + 5),
            static_cast<uint8_t>(s + 27), 0);
    }

    // 4) XOR selection capsule
    put(57, static_cast<uint8_t>(gMenuSelY.rounded()), static_cast<uint16_t>(gMenuSelW.rounded()),
        11, 62, 88, WZ_NO_JITTER);

    // 5) Right-edge scrollbar = stubborn tail
    put(244, 8, 5, 48, 74, 100, WZ_STUBBORN | WZ_NO_JITTER);

    return n;
}

void handleMenuWheel(WheelEvent ev) {
    // ---- two-level edit: manual brightness 1..10 ----
    if (gMenuEditBri) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.manualBrightLevel) - 1, 1, MANUAL_BRIGHT_LEVELS);
            if (nb != static_cast<int>(gCfg.manualBrightLevel)) {
                gCfg.manualBrightLevel = static_cast<uint8_t>(nb);
                applyManualBrightnessNow();
            }
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.manualBrightLevel) + 1, 1, MANUAL_BRIGHT_LEVELS);
            if (nb != static_cast<int>(gCfg.manualBrightLevel)) {
                gCfg.manualBrightLevel = static_cast<uint8_t>(nb);
                applyManualBrightnessNow();
            }
        } else if (ev == WheelEvent::OK_SHORT || ev == WheelEvent::OK_LONG) {
            gMenuEditBri = false;
            saveSettings();
            char msg[28];
            snprintf(msg, sizeof(msg), gCfg.language == 1 ? "手动亮度 %u/%u" : "MANUAL BRI %u/%u",
                     static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            showToast(msg, 900);
            syncMenuTargets(false);
            gVfd.invalidate();
        }
        return;
    }

    // ---- two-level edit: buzzer volume 0/1..8 with live audition tick ----
    if (gMenuEditBuz) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.buzzer_volume) - 1, 0, 8);
            if (nb != static_cast<int>(gCfg.buzzer_volume)) {
                gCfg.buzzer_volume = static_cast<uint8_t>(nb);
                gBuzzer.setVolume(gCfg.buzzer_volume);
                gBuzzer.playLevelPreview();
            }
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.buzzer_volume) + 1, 0, 8);
            if (nb != static_cast<int>(gCfg.buzzer_volume)) {
                gCfg.buzzer_volume = static_cast<uint8_t>(nb);
                gBuzzer.setVolume(gCfg.buzzer_volume);
                gBuzzer.playLevelPreview();
            }
        } else if (ev == WheelEvent::OK_SHORT || ev == WheelEvent::OK_LONG) {
            gMenuEditBuz = false;
            gBuzzer.setVolume(gCfg.buzzer_volume);
            gBuzzer.playLevelPreview();
            saveSettings();
            char msg[28];
            snprintf(msg, sizeof(msg), gCfg.language == 1 ? "蜂鸣器音量 %u/8" : "BUZZER VOL %u/8",
                     static_cast<unsigned>(gCfg.buzzer_volume));
            showToast(msg, 900);
            syncMenuTargets(false);
            gVfd.invalidate();
        }
        return;
    }

    // ---- MODULES / 扩展模块 submenu ----
    if (gLabOpen) {
        const uint8_t lc = labActiveCount();
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            gMenuLabIdx = static_cast<uint8_t>((gMenuLabIdx + lc - 1) % lc);
            syncMenuTargets(false);
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            gMenuLabIdx = static_cast<uint8_t>((gMenuLabIdx + 1) % lc);
            syncMenuTargets(false);
        } else if (ev == WheelEvent::OK_LONG || ev == WheelEvent::OK_DOUBLE) {
            gLabOpen = false;
            gMenuIdx = MITEM_LAB;
            syncMenuTargets(false);
            gVfd.invalidate();
        } else if (ev == WheelEvent::OK_SHORT) {
            const bool zh = (gCfg.language == 1);
            const char* backHint = zh ? "双击或侧键返回" : "2xOK / SW2 BACK";
            if (gMenuLabIdx == static_cast<uint8_t>(lc - 1)) {
                gLabOpen = false;
                gMenuIdx = MITEM_LAB;
                syncMenuTargets(false);
                gVfd.invalidate();
            } else if (gMenuLabIdx == LAB_RETRO) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::BADAPPLE);
                showToast(backHint, 1600);
            } else if (gMenuLabIdx == LAB_BAM) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::LAB3D);
                showToast(backHint, 1600);
            } else if (gMenuLabIdx == LAB_MUSIC) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::MUSICBOX);
                showToast(backHint, 1600);
            } else if (labHasPlugin() && gMenuLabIdx == LAB_PLUGIN) {
                gLabOpen = false;
                gMenuOpen = false;
                PluginSlotManager::SlotInfo info{};
                if (pluginSlot().prepareLaunch(&info)) {
                    showToast(zh ? "正在启动插件槽..." : "LAUNCHING PLUGIN...", 1200);
                    gPendingPluginRestartMs = millis() + 350UL;
                } else {
                    showToast(zh ? "插件槽为空或无效" : "PLUGIN SLOT INVALID", 1000);
                }
            } else {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::LABGAME);
                showToast(backHint, 1600);
            }
        }
        return;
    }

    // ---- main Astra menu ----
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        gMenuIdx = static_cast<uint8_t>((gMenuIdx + MENU_ITEM_COUNT - 1) % MENU_ITEM_COUNT);
        syncMenuTargets(false);
    } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        gMenuIdx = static_cast<uint8_t>((gMenuIdx + 1) % MENU_ITEM_COUNT);
        syncMenuTargets(false);
    } else if (ev == WheelEvent::OK_LONG || ev == WheelEvent::OK_DOUBLE) {
        gMenuOpen = false;
        gMenuEditBri = false;
        gMenuEditBuz = false;
        gLabOpen = false;
        gVfd.invalidate();
    } else if (ev == WheelEvent::OK_SHORT) {
        const bool zh = (gCfg.language == 1);
        if (gMenuIdx == MITEM_LANG) {
            gCfg.language = (gCfg.language == 1) ? 0 : 1;
            saveSettings();
            syncMenuTargets(false);
            gVfd.invalidate();
            showToast(gCfg.language == 1 ? "语言: 简体中文" : "LANG: ENGLISH", 1000);
        } else if (gMenuIdx == MITEM_THEME) {
            triggerThemeSwitch(gCfg.uiTheme == 1 ? 0 : 1, millis());
            syncMenuTargets(false);
            showToast(gCfg.uiTheme == 1 ? "主题: 莱茵 RHINE" : "主题: M3E 现代圆润", 1100);
        } else if (gMenuIdx == MITEM_MANBR) {
            gMenuEditBri = true;
            if (gCfg.autoBrightness) {
                gCfg.autoBrightness = false;
                gCfg.manualBrightLevel = brightnessValueToLevel(gSnap.currentBrightness);
                applyManualBrightnessNow();
                syncMenuTargets(false);
            }
        } else if (gMenuIdx == MITEM_AUTOB) {
            gCfg.autoBrightness = !gCfg.autoBrightness;
            if (!gCfg.autoBrightness) applyManualBrightnessNow();
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.autoBrightness ? "自动亮度: 开" : "自动亮度: 关")
                         : (gCfg.autoBrightness ? "AUTO BRIGHT: ON" : "AUTO BRIGHT: OFF"), 1000);
        } else if (gMenuIdx == MITEM_BUZZER) {
            gMenuEditBuz = true;
            gBuzzer.setVolume(gCfg.buzzer_volume);
            gBuzzer.playLevelPreview();
            syncMenuTargets(false);
        } else if (gMenuIdx == MITEM_CLICK) {
            gCfg.buzzer_click = !gCfg.buzzer_click;
            gCfg.setBuzzerMask(gCfg.buzzer_click ? (gCfg.buzzerMask() | BZM_WHEEL_CLICK) : (gCfg.buzzerMask() & ~BZM_WHEEL_CLICK));
            gBuzzer.setClickEnabled(gCfg.buzzer_click && gCfg.buzzerEnabled(BZM_WHEEL_CLICK));
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.buzzer_click ? "按键音: 开" : "按键音: 关")
                         : (gCfg.buzzer_click ? "CLICK SOUND: ON" : "CLICK SOUND: OFF"), 1000);
        } else if (gMenuIdx == MITEM_RADAR) {
            gCfg.radarSleepEnabled = !gCfg.radarSleepEnabled;
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.radarSleepEnabled ? "雷达息屏: 开" : "雷达息屏: 关")
                         : (gCfg.radarSleepEnabled ? "RADAR SLEEP: ON" : "RADAR SLEEP: OFF"), 1000);
        } else if (gMenuIdx == MITEM_WASH) {
            gMenuOpen = false;
            gMenuEditBri = false;
            gMenuEditBuz = false;
            gLabOpen = false;
            switchApp(AppId::PIXEL_WASH);
        } else if (gMenuIdx == MITEM_LAB) {
            gLabOpen = true;
            gMenuLabIdx = 0;
            gMenuLabScrollTop = 0;
            syncMenuTargets(false);
        }
    }
}
