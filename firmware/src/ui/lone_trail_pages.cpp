#include "ui/lone_trail_pages.h"
#include "ui/lone_trail_kit.h"
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

namespace {
// Must stay in sync with main.cpp menu item order (9 items: LANG=0, THEME=1, MANBR=2 ...)
static const char* const kMenuEn[9] = {
    "LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME",
    "WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"
};
static const char* const kMenuCn[9] = {
    "系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量",
    "拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"
};
static const char* const kLabEn[4] = { "RETRO VIDEO", "3D WIREFRAME & BAM", "8-BIT MUSIC BOX", "WIDE MINI GAME" };
static const char* const kLabCn[4] = { "复古视频", "3D 线框 & BAM", "8-bit 音乐盒", "宽屏小游戏" };
} // namespace

namespace LoneTrailPages {

void renderAstraMenu(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
uint8_t curIdx, uint8_t scrollTop, bool labOpen,
float selY, float selW, float barY, uint32_t nowMs, bool editBri, bool editBuz,
uint8_t labCount, const char* pluginLabel) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const uint8_t effLabCount = (labCount < 4) ? 4 : ((labCount > 6) ? 6 : labCount);
    const uint8_t count = labOpen ? effLabCount : 9;
    if (curIdx >= count) curIdx = count > 0 ? static_cast<uint8_t>(count - 1) : 0;
    if (curIdx < scrollTop) scrollTop = curIdx;
    if (curIdx >= scrollTop + 4) scrollTop = static_cast<uint8_t>(curIdx - 3);
    static uint8_t s_lastCurIdx = 255;
    static uint8_t s_prevCurIdx = 255;
    static bool s_lastLab = false;
    static int8_t s_rollDir = 1;
    static uint32_t s_rollStartMs = 0;

    // ---- RL-12 Rhine archive config screen (fixed structure) ----
    // Left rail x=0..58: balanced vertical spacing (∞ cy=17 / page y=31 / clock y=48)
    LoneTrailKit::drawRhineInfinityLogo(gfx, 29, 17, 0.48f, 1.0f, true, false);
    if (nowMs == 0) {
        s_lastCurIdx = curIdx;
        s_prevCurIdx = curIdx;
        s_lastLab = labOpen;
        s_rollStartMs = 0;
        char pageBuf[16];
        snprintf(pageBuf, sizeof(pageBuf), "%02u / %02u", static_cast<unsigned>(curIdx + 1), static_cast<unsigned>(count));
        LoneTrailKit::drawOflTextCentered(gfx, RH_MB12, pageBuf, 29, 31, true);
    } else {
        // FW-22: left 02/09 page number rolls with direction (180ms) as curIdx changes.
        if (s_lastCurIdx == 255) {
            s_lastCurIdx = curIdx;
            s_prevCurIdx = curIdx;
            s_lastLab = labOpen;
            s_rollDir = 1;
            s_rollStartMs = nowMs - 1000UL;
        } else if (curIdx != s_lastCurIdx || labOpen != s_lastLab) {
            s_prevCurIdx = s_lastCurIdx;
            s_lastCurIdx = curIdx;
            s_lastLab = labOpen;
            s_rollDir = (curIdx >= s_prevCurIdx) ? 1 : -1;
            s_rollStartMs = nowMs;
        }
        float prog = 1.0f;
        const int32_t el = static_cast<int32_t>(nowMs - s_rollStartMs);
        if (el <= 0) prog = 0.0f;
        else if (el >= 180) prog = 1.0f;
        else prog = static_cast<float>(el) / 180.0f;
        char suffix[12];
        snprintf(suffix, sizeof(suffix), " / %02u", static_cast<unsigned>(count));
        const uint8_t curNum = static_cast<uint8_t>(curIdx + 1);
        const uint8_t oldNum = static_cast<uint8_t>(s_prevCurIdx + 1);
        const char c0 = static_cast<char>('0' + (curNum / 10)), c1 = static_cast<char>('0' + (curNum % 10));
        const char o0 = static_cast<char>('0' + (oldNum / 10)), o1 = static_cast<char>('0' + (oldNum % 10));
        const int a0 = LoneTrailKit::measureOflChar(RH_MB12, c0);
        const int a1 = LoneTrailKit::measureOflChar(RH_MB12, c1);
        const int suffW = LoneTrailKit::measureOflText(RH_MB12, suffix);
        const int sx = 29 - (a0 + a1 + suffW) / 2;
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_MB12, o0, c0, prog, sx, 31, s_rollDir, true, false);
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_MB12, o1, c1, prog, sx + a0, 31, s_rollDir, true, false);
        LoneTrailKit::drawOflText(gfx, RH_MB12, suffix, sx + a0 + a1, 31, true);
    }
    char clk[8];
    snprintf(clk, sizeof(clk), "%02u:%02u", static_cast<unsigned>(snap.hour), static_cast<unsigned>(snap.minute));
    const int cw = gfx.measureTextWidth(clk, 1);
    gfx.drawText(29 - cw / 2, 48, clk, 1, true);
    // FW-27: 13px inverse bar at barTop=2,17,32,47 (2px black gap between rows), text ry=barTop+2 (symmetric centering)
    const int rowTops[4] = {4, 19, 34, 49};
    // FW-22: Swiss axis x=60 3x7 slider follows the spring selected-row bar (barTop+2).
    int barTop;
    int barW;
    if (selY < 0.0f) {
        const int rel = constrain(static_cast<int>(curIdx) - static_cast<int>(scrollTop), 0, 3);
        barTop = rowTops[rel] - 2;
        barW = 169;
    } else {
        barTop = static_cast<int>(lroundf(selY));
        barW = static_cast<int>(lroundf(selW));
    }
    barTop = constrain(barTop, 0, GfxCanvas::H - 13);
    barW = constrain(barW, 4, 169);
    LoneTrailKit::drawRhineRail(gfx, 60, constrain(barTop + 2, 4, 52), 7);

    // #FW-29 Direction A: 25% Bayer vertical scroll track on right (x=244..248) + solid thumb
    LoneTrailKit::drawBayer25Rect(gfx, 244, 4, 5, 55, true);
    if (barY < 0.0f) {
        barY = (count > 1) ? (4.0f + (50.0f * static_cast<float>(curIdx)) / static_cast<float>(count - 1)) : 4.0f;
    }
    const int thumbTop = constrain(static_cast<int>(lroundf(barY)), 4, 50);
    gfx.fillRect(244, thumbTop, 5, 9, true);

    // Draw ALL four rows (white on black) first. The selected inverse bar is applied
    // afterwards with XOR invertRect, exactly like the old project's elastic capsule:
    // labels never disappear during spring transitions or when index/scroll changes.
    for (int row = 0; row < 4; ++row) {
        const int idx = static_cast<int>(scrollTop) + row;
        if (idx >= count) break;
        const int ry = rowTops[row];
        const char* lbl = "";
        if (labOpen) {
            if (idx < 4) lbl = zh ? kLabCn[idx] : kLabEn[idx];
            else if (effLabCount >= 5 && idx == effLabCount - 1) lbl = zh ? "<- 返回" : "<- BACK";
            else lbl = (pluginLabel && pluginLabel[0]) ? pluginLabel : (zh ? "启动插件槽" : "PLUGIN SLOT");
        } else {
            lbl = zh ? kMenuCn[idx] : kMenuEn[idx];
        }
        char tgl[32];
        tgl[0] = '\0';
        if (labOpen) {
            snprintf(tgl, sizeof(tgl), (effLabCount >= 5 && idx == effLabCount - 1) ? "<" : ">");
        } else if (idx == 0) {
            snprintf(tgl, sizeof(tgl), zh ? "[%s]" : "[%s]", cfg.language == 1 ? "CN" : "EN");
        } else if (idx == 1) {
            snprintf(tgl, sizeof(tgl), zh ? "[莱茵]" : "[RHINE]");
        } else if (idx == 2) {
            const int lvl = cfg.autoBrightness
                ? static_cast<int>(constrain((static_cast<int>(snap.currentBrightness) * 10 + 250) / 500, 1, 10))
                : static_cast<int>(cfg.manualBrightLevel);
            if (editBri && idx == curIdx) snprintf(tgl, sizeof(tgl), "<%u/%u>", static_cast<unsigned>(cfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            else snprintf(tgl, sizeof(tgl), "[%u/%u]", static_cast<unsigned>(lvl), MANUAL_BRIGHT_LEVELS);
        } else if (idx == 3) {
            snprintf(tgl, sizeof(tgl), cfg.autoBrightness ? "[ON]" : "[OFF]");
        } else if (idx == 4) {
            if (editBuz && idx == curIdx) snprintf(tgl, sizeof(tgl), "<%u/8>", static_cast<unsigned>(cfg.buzzer_volume > 8 ? 8 : cfg.buzzer_volume));
            else snprintf(tgl, sizeof(tgl), "[%u/8]", static_cast<unsigned>(cfg.buzzer_volume > 8 ? 8 : cfg.buzzer_volume));
        } else if (idx == 5) {
            snprintf(tgl, sizeof(tgl), cfg.buzzer_click ? "[ON]" : "[OFF]");
        } else if (idx == 6) {
            snprintf(tgl, sizeof(tgl), cfg.radarSleepEnabled ? "[ON]" : "[OFF]");
        } else {
            snprintf(tgl, sizeof(tgl), ">");
        }
        int tw = 0;
        if (tgl[0]) tw = gfx.measureTextMix(tgl);
        int maxLbl = 232 - tw - 6 - 70;
        if (maxLbl < 40) maxLbl = 40;
        if (maxLbl > 140) maxLbl = 140;
        gfx.drawTextMixEllipsis(70, ry, maxLbl, lbl, true);
        if (tgl[0]) gfx.drawTextMix(232 - tw, ry, tgl, true);
    }

    // Elastic selected-row inverse bar (x=67..235, h=13; target y = rowTop - 2 for symmetric text centering).
    gfx.invertRect(67, barTop, barW, 13);
    // #FW-38A: crisp inline edit-state highlight chip on right value for MANBR / BUZZER VOLUME
    const bool inEdit = !labOpen && ((editBri && curIdx == 2) || (editBuz && curIdx == 4));
    if (inEdit) {
        gfx.drawHLineGray(67, barTop, barW, GfxCanvas::GRAY_3);
        gfx.drawHLineGray(67, barTop + 12, barW, GfxCanvas::GRAY_3);
        gfx.fillRect(233, barTop + 3, 2, 7, false);
    }
}

void renderLaunchFrame(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                       uint32_t nowMs) {
    (void)snap; (void)nowMs;
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    LoneTrailKit::drawRhineInfinityLogo(gfx, 126, 24, 0.86f, 1.0f, true, false);
    const char* sub = zh ? "莱茵生命 · 分析系统" : "RHINE LAB · ANALYSIS OS";
    const int sw = gfx.measureTextMix(sub);
    gfx.drawTextMix(126 - sw / 2, 43, sub, true);
    gfx.drawHLine(42, 55, 169, true);
    LoneTrailKit::drawRhineNodes(gfx, 214, 59, 4, 0);
}

} // namespace LoneTrailPages
