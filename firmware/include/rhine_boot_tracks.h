// ============================================================================
// FW-18 RhineLabUI original boot data (auto-generated, read-only PROGMEM)
// Generator: firmware/tools/gen_rhine_boot_tracks.py
// Exact PCHIP key tables extracted from LBEILC/RhineLabUI reference:
//   boot-tracks.ts / boot-logo-tracks.ts / boot-orbit-tracks.ts / boot-motion.ts
// Original 1920x1080 @25 fps frame axis: f=170..673 (20.12s); handheld runs 1.8x (~11.18s).
// ============================================================================
#pragma once
#include <stdint.h>
#ifndef PROGMEM
#define PROGMEM
#endif
struct RhineBootKey { int16_t f; float v; };
struct RhineBootRow { int16_t f; float v[9]; };
struct RhineBootOrbit { int16_t f; float x; float y; };

static const float RBT_BRAND_X[24] PROGMEM = {
    234.0f, 216.0f, 181.0f, 143.0f, 115.0f, 94.0f, 78.0f, 65.0f, 54.0f, 45.0f, 38.0f, 31.0f, 26.0f, 21.0f, 17.0f,
    13.0f, 10.0f, 8.0f, 6.0f, 4.0f, 3.0f, 2.0f, 1.0f, 0.0f,
};

static const RhineBootKey RBT_HIGHLIGHT[22] PROGMEM = {
    {588, 4.0f}, {589, 39.0f}, {592, 225.0f}, {593, 261.0f}, {594, 288.0f}, {595, 310.0f}, {596, 328.0f},
    {597, 343.0f}, {598, 356.0f}, {599, 366.0f}, {600, 375.0f}, {601, 382.0f}, {602, 389.0f}, {603, 394.0f},
    {604, 398.0f}, {605, 402.0f}, {606, 405.0f}, {607, 407.0f}, {608, 408.0f}, {609, 409.0f}, {610, 410.0f},
    {611, 410.0f},
};
static constexpr int RBT_HIGHLIGHT_N = 22;

static const RhineBootKey RBT_SCAN_RADIUS[18] PROGMEM = {
    {487, 2000.0f}, {492, 1540.0f}, {497, 1095.0f}, {500, 895.5f}, {505, 650.0f}, {510, 492.0f}, {515, 385.5f},
    {520, 320.5f}, {524, 287.5f}, {527, 275.0f}, {530, 270.0f}, {535, 265.5f}, {540, 262.0f}, {545, 258.0f},
    {550, 255.0f}, {555, 252.5f}, {560, 250.0f}, {568, 246.0f},
};
static constexpr int RBT_SCAN_RADIUS_N = 18;

static const RhineBootKey RBT_SCAN_WHITE_R[24] PROGMEM = {
    {487, 1500.0f}, {492, 1011.0f}, {493, 955.0f}, {494, 893.0f}, {495, 834.0f}, {496, 783.0f}, {497, 737.0f},
    {498, 693.5f}, {499, 655.0f}, {500, 619.0f}, {505, 470.5f}, {510, 374.0f}, {515, 310.5f}, {520, 272.0f},
    {524, 253.5f}, {527, 248.0f}, {530, 246.0f}, {535, 242.0f}, {540, 238.0f}, {545, 235.0f}, {550, 232.5f},
    {555, 230.0f}, {560, 227.5f}, {568, 224.0f},
};
static constexpr int RBT_SCAN_WHITE_R_N = 24;

static const RhineBootKey RBT_SCAN_OUTER_START[17] PROGMEM = {
    {487, 470.0f}, {492, 364.0f}, {497, 276.0f}, {500, 226.0f}, {505, 159.75f}, {510, 98.75f}, {515, 49.25f},
    {520, 13.25f}, {524, -9.0f}, {527, -23.0f}, {530, -36.25f}, {535, -53.0f}, {540, -66.25f}, {545, -75.75f},
    {550, -82.75f}, {560, -89.0f}, {568, -90.0f},
};
static constexpr int RBT_SCAN_OUTER_START_N = 17;

static const RhineBootKey RBT_SCAN_OUTER_SWEEP[16] PROGMEM = {
    {487, 30.0f}, {492, 105.0f}, {497, 170.0f}, {500, 199.0f}, {505, 241.5f}, {510, 270.25f}, {515, 295.75f},
    {520, 313.25f}, {527, 331.0f}, {530, 336.75f}, {535, 344.5f}, {540, 350.75f}, {545, 355.0f}, {550, 358.0f},
    {560, 360.0f}, {568, 360.0f},
};
static constexpr int RBT_SCAN_OUTER_SWEEP_N = 16;

static const RhineBootKey RBT_SCAN_WHITE_START[16] PROGMEM = {
    {487, -100.0f}, {492, -30.0f}, {497, 72.0f}, {500, 107.0f}, {505, 140.0f}, {510, 172.0f}, {515, 196.0f},
    {520, 213.75f}, {527, 234.5f}, {530, 241.0f}, {535, 249.75f}, {540, 256.75f}, {545, 262.25f}, {550, 265.75f},
    {560, 269.5f}, {568, 270.0f},
};
static constexpr int RBT_SCAN_WHITE_START_N = 16;

static const RhineBootKey RBT_SCAN_WHITE_SWEEP[16] PROGMEM = {
    {487, 30.0f}, {492, 105.0f}, {497, 170.0f}, {500, 200.0f}, {505, 241.25f}, {510, 272.75f}, {515, 295.5f},
    {520, 313.75f}, {527, 330.5f}, {530, 335.5f}, {535, 343.5f}, {540, 349.5f}, {545, 354.0f}, {550, 357.0f},
    {560, 360.0f}, {568, 360.0f},
};
static constexpr int RBT_SCAN_WHITE_SWEEP_N = 16;

static const RhineBootKey RBT_SCAN_INNER_R[13] PROGMEM = {
    {487, 124.5f}, {492, 123.0f}, {495, 121.0f}, {500, 117.5f}, {505, 112.0f}, {510, 107.5f}, {515, 104.0f},
    {520, 101.5f}, {530, 97.0f}, {540, 94.0f}, {550, 91.5f}, {560, 90.0f}, {568, 88.5f},
};
static constexpr int RBT_SCAN_INNER_R_N = 13;

static const RhineBootKey RBT_SCAN_INNER_START[19] PROGMEM = {
    {487, -20.0f}, {490, -4.25f}, {492, 14.0f}, {495, 48.75f}, {497, 69.25f}, {500, 93.25f}, {505, 121.25f},
    {510, 141.0f}, {515, 155.5f}, {520, 166.5f}, {527, 178.0f}, {530, 181.0f}, {535, 187.75f}, {540, 192.0f},
    {545, 195.25f}, {550, 197.75f}, {555, 199.75f}, {560, 200.75f}, {568, 201.5f},
};
static constexpr int RBT_SCAN_INNER_START_N = 19;

static const RhineBootKey RBT_SCAN_INNER_SWEEP[14] PROGMEM = {
    {487, 0.0f}, {492, 22.5f}, {497, 55.75f}, {500, 70.25f}, {505, 87.25f}, {510, 99.0f}, {515, 108.0f},
    {520, 115.0f}, {527, 123.5f}, {530, 127.0f}, {535, 128.0f}, {540, 131.0f}, {550, 134.0f}, {568, 136.0f},
};
static constexpr int RBT_SCAN_INNER_SWEEP_N = 14;

static const RhineBootKey RBT_SCAN_ORBIT[23] PROGMEM = {
    {487, 70.0f}, {492, 33.0f}, {493, 13.2f}, {494, -5.8f}, {495, -24.2f}, {496, -41.4f}, {497, -57.2f},
    {498, -71.4f}, {499, -84.2f}, {500, -96.0f}, {505, -140.8f}, {510, -172.3f}, {515, -195.5f}, {520, -213.5f},
    {527, -234.0f}, {530, -238.8f}, {535, -247.7f}, {540, -254.7f}, {545, -260.1f}, {550, -264.0f}, {555, -266.9f},
    {560, -268.8f}, {568, -270.0f},
};
static constexpr int RBT_SCAN_ORBIT_N = 23;

static const RhineBootKey RBT_SCAN_ORBIT_R[12] PROGMEM = {
    {487, 270.0f}, {495, 236.0f}, {500, 224.0f}, {505, 214.0f}, {510, 206.0f}, {515, 199.0f}, {520, 193.0f},
    {530, 185.0f}, {540, 179.5f}, {550, 174.5f}, {560, 171.5f}, {568, 169.0f},
};
static constexpr int RBT_SCAN_ORBIT_R_N = 12;

static const RhineBootKey RBT_SCAN_DOT_R[7] PROGMEM = {
    {487, 0.0f}, {492, 1.0f}, {500, 5.6f}, {510, 7.0f}, {520, 7.8f}, {530, 8.0f}, {568, 8.0f},
};
static constexpr int RBT_SCAN_DOT_R_N = 7;

static const RhineBootKey RBT_SCAN_BLACK_CAP[9] PROGMEM = {
    {487, 45.0f}, {504, 35.0f}, {510, 20.0f}, {515, 10.0f}, {520, 5.0f}, {525, 2.5f}, {535, 2.0f}, {550, 0.0f},
    {568, 0.0f},
};
static constexpr int RBT_SCAN_BLACK_CAP_N = 9;

static const RhineBootKey RBT_SCAN_WHITE_CAP[9] PROGMEM = {
    {487, 40.0f}, {492, 30.0f}, {497, 22.0f}, {502, 16.0f}, {507, 10.0f}, {512, 5.0f}, {520, 1.5f}, {540, 0.0f},
    {568, 0.0f},
};
static constexpr int RBT_SCAN_WHITE_CAP_N = 9;

static const RhineBootKey RBT_LOGO_START[34] PROGMEM = {
    {229, -0.02f}, {230, -0.0195f}, {231, -0.016f}, {232, -0.0095f}, {233, 0.0025f}, {234, 0.0215f}, {235, 0.048f},
    {236, 0.0735f}, {237, 0.094f}, {238, 0.109f}, {239, 0.122f}, {240, 0.133f}, {241, 0.1425f}, {242, 0.1505f},
    {243, 0.1575f}, {244, 0.164f}, {245, 0.1695f}, {246, 0.1745f}, {247, 0.1785f}, {248, 0.183f}, {249, 0.187f},
    {250, 0.19f}, {251, 0.1935f}, {252, 0.196f}, {253, 0.1985f}, {254, 0.201f}, {255, 0.203f}, {256, 0.205f},
    {257, 0.2065f}, {258, 0.208f}, {259, 0.2095f}, {260, 0.2105f}, {261, 0.2115f}, {264, 0.211f},
};
static const RhineBootKey RBT_LOGO_END[34] PROGMEM = {
    {229, -0.0198f}, {230, -0.011f}, {231, 0.009f}, {232, 0.047f}, {233, 0.1135f}, {234, 0.2205f}, {235, 0.365f},
    {236, 0.504f}, {237, 0.6155f}, {238, 0.7045f}, {239, 0.7755f}, {240, 0.835f}, {241, 0.884f}, {242, 0.927f},
    {243, 0.964f}, {244, 0.996f}, {245, 1.023f}, {246, 1.0475f}, {247, 1.0685f}, {248, 1.087f}, {249, 1.103f},
    {250, 1.1175f}, {251, 1.13f}, {252, 1.1405f}, {253, 1.15f}, {254, 1.1575f}, {255, 1.1645f}, {256, 1.17f},
    {257, 1.1745f}, {258, 1.1785f}, {259, 1.181f}, {260, 1.183f}, {261, 1.184f}, {264, 1.1835f},
};
static constexpr int RBT_LOGO_DRAW_N = 34;

static const RhineBootKey RBT_MOVING_CUT[14] PROGMEM = {
    {420, 0.1835f}, {425, 0.184f}, {430, 0.1885f}, {435, 0.2f}, {440, 0.2205f}, {450, 0.2925f}, {455, 0.3485f},
    {460, 0.421f}, {465, 0.5095f}, {470, 0.614f}, {475, 0.722f}, {480, 0.827f}, {485, 0.9195f}, {486, 0.9365f},
};
static constexpr int RBT_MOVING_CUT_N = 14;

static const RhineBootKey RBT_LEFT_EDGE[34] PROGMEM = {
    {260, 814.0f}, {261, 813.0f}, {262, 812.0f}, {263, 808.0f}, {264, 803.0f}, {265, 794.0f}, {266, 781.0f},
    {267, 763.0f}, {268, 740.0f}, {269, 716.0f}, {270, 691.0f}, {271, 668.0f}, {272, 648.0f}, {273, 630.0f},
    {274, 615.0f}, {275, 601.0f}, {276, 590.0f}, {277, 580.0f}, {278, 571.0f}, {279, 563.0f}, {280, 556.0f},
    {281, 550.0f}, {282, 545.0f}, {283, 540.0f}, {284, 536.0f}, {285, 533.0f}, {286, 530.0f}, {287, 527.0f},
    {288, 525.0f}, {289, 523.0f}, {290, 521.0f}, {291, 520.0f}, {292, 519.0f}, {294, 518.0f},
};
static constexpr int RBT_LEFT_EDGE_N = 34;

static const RhineBootKey RBT_STROKE_WIDTH[6] PROGMEM = {
    {229, 0.25f}, {230, 2.8f}, {231, 8.0f}, {232, 16.0f}, {233, 23.5f}, {234, 26.0f},
};
static constexpr int RBT_STROKE_WIDTH_N = 6;

static const RhineBootKey RBT_SYMBOL_SCALE[9] PROGMEM = {
    {246, 0.0f}, {247, 0.4f}, {248, 0.63f}, {249, 0.75f}, {250, 0.83f}, {251, 0.89f}, {252, 0.94f}, {254, 0.985f},
    {256, 1.0f},
};
static constexpr int RBT_SYMBOL_SCALE_N = 9;

static const RhineBootKey RBT_PLUS_X[10] PROGMEM = {
    {246, 155.0f}, {247, 123.3f}, {248, 104.0f}, {249, 93.53f}, {250, 86.52f}, {251, 81.78f}, {252, 78.48f},
    {254, 74.26f}, {256, 72.96f}, {260, 72.6f},
};
static constexpr int RBT_PLUS_X_N = 10;

static const RhineBootKey RBT_MINUS_X[10] PROGMEM = {
    {246, 155.0f}, {247, 186.82f}, {248, 206.14f}, {249, 216.66f}, {250, 223.47f}, {251, 228.21f}, {252, 231.77f},
    {254, 236.06f}, {256, 237.57f}, {260, 237.1f},
};
static constexpr int RBT_MINUS_X_N = 10;

static const RhineBootKey RBT_MINUS_WIDTH[9] PROGMEM = {
    {246, 15.0f}, {256, 15.0f}, {257, 23.0f}, {258, 31.0f}, {259, 35.5f}, {260, 38.0f}, {262, 42.0f}, {264, 44.0f},
    {268, 46.0f},
};
static constexpr int RBT_MINUS_WIDTH_N = 9;

static const RhineBootKey RBT_PLUS_ANGLE[9] PROGMEM = {
    {255, 0.0f}, {256, -3.0f}, {257, -22.0f}, {258, -45.0f}, {259, -62.0f}, {260, -70.0f}, {262, -80.0f},
    {265, -87.0f}, {270, -90.0f},
};
static constexpr int RBT_PLUS_ANGLE_N = 9;

static const RhineBootRow RBT_ORBIT_SIDES[26] PROGMEM = {
    {543, {827.5f, 561.0f, 1091.0f, 518.0f, 38.7f, 260.0f, 250.0f, 0.0f, 0.0f}},
    {544, {827.5f, 561.0f, 1091.0f, 518.0f, 38.7f, 260.0f, 250.0f, 3.0f, 3.0f}},
    {545, {827.5f, 560.5f, 1091.0f, 518.5f, 38.6f, 265.0f, 236.0f, 17.0f, 17.0f}},
    {546, {827.5f, 559.5f, 1091.0f, 519.5f, 38.5f, 274.0f, 190.0f, 44.0f, 44.0f}},
    {547, {827.6f, 558.2f, 1090.6f, 520.8f, 38.5f, 296.0f, 121.0f, 79.0f, 81.0f}},
    {548, {828.06f, 556.76f, 1090.35f, 522.58f, 38.38f, 332.38f, 50.99f, 111.73f, 113.42f}},
    {549, {827.84f, 555.13f, 1090.42f, 524.39f, 38.34f, 367.27f, -14.03f, 141.56f, 145.66f}},
    {550, {827.89f, 553.28f, 1090.2f, 525.89f, 38.44f, 396.14f, -68.97f, 168.88f, 172.89f}},
    {551, {828.0f, 551.68f, 1090.21f, 527.44f, 38.28f, 421.62f, -113.84f, 191.68f, 195.3f}},
    {552, {828.19f, 550.24f, 1089.94f, 528.85f, 38.25f, 444.24f, -152.25f, 208.55f, 215.7f}},
    {553, {828.42f, 548.83f, 1089.7f, 530.24f, 38.18f, 462.76f, -184.19f, 225.92f, 230.73f}},
    {554, {828.61f, 547.64f, 1089.53f, 531.44f, 38.12f, 479.15f, -212.29f, 239.9f, 244.63f}},
    {555, {828.8f, 546.47f, 1089.37f, 532.55f, 38.03f, 494.23f, -237.06f, 251.56f, 257.75f}},
    {556, {829.06f, 545.41f, 1089.16f, 533.53f, 37.91f, 508.57f, -259.19f, 261.49f, 267.63f}},
    {557, {829.25f, 544.49f, 1088.93f, 534.52f, 37.87f, 520.46f, -279.2f, 271.23f, 278.42f}},
    {558, {829.47f, 543.66f, 1088.7f, 535.37f, 37.79f, 530.39f, -295.86f, 280.34f, 286.17f}},
    {559, {829.75f, 542.88f, 1088.46f, 536.12f, 37.72f, 541.33f, -312.5f, 287.17f, 295.12f}},
    {560, {829.95f, 542.16f, 1088.26f, 536.88f, 37.65f, 549.47f, -326.37f, 295.98f, 301.16f}},
    {561, {830.16f, 541.63f, 1088.02f, 537.41f, 37.57f, 557.82f, -338.78f, 302.29f, 307.52f}},
    {562, {830.33f, 541.08f, 1087.81f, 537.94f, 37.52f, 565.1f, -350.74f, 307.99f, 312.58f}},
    {563, {830.59f, 540.65f, 1087.61f, 538.36f, 37.43f, 571.89f, -362.08f, 313.78f, 319.28f}},
    {564, {830.83f, 540.28f, 1087.38f, 538.74f, 37.37f, 578.93f, -371.93f, 316.97f, 323.53f}},
    {565, {831.04f, 539.97f, 1087.14f, 539.04f, 37.35f, 583.85f, -380.51f, 322.27f, 327.78f}},
    {566, {831.25f, 539.74f, 1086.93f, 539.28f, 37.27f, 589.84f, -388.93f, 325.61f, 331.62f}},
    {567, {831.48f, 539.56f, 1086.73f, 539.4f, 37.19f, 594.0f, -396.5f, 330.93f, 335.92f}},
    {568, {831.61f, 539.51f, 1086.55f, 539.48f, 37.15f, 599.44f, -403.94f, 332.25f, 338.7f}},
};
static constexpr int RBT_ORBIT_SIDES_N = 26;
static const RhineBootOrbit RBT_ORBIT_KEYS[8] PROGMEM = {
    {548, 926.33f, 554.33f}, {551, 944.38f, 572.15f}, {553, 954.92f, 575.05f}, {555, 963.0f, 575.0f}, {558, 971.63f, 572.85f}, {561, 977.53f, 569.78f}, {564, 981.5f, 566.86f}, {568, 984.71f, 563.5f}
};
static constexpr int RBT_ORBIT_KEYS_N = 8;
static const RhineBootKey RBT_DOT_GROWTH[11] PROGMEM = {
    {-1, 0.0f}, {0, 0.8f}, {1, 1.7f}, {2, 2.35f}, {3, 2.85f}, {4, 3.15f}, {5, 3.45f}, {7, 3.8f}, {10, 4.1f},
    {15, 4.25f}, {20, 4.25f},
};
static constexpr int RBT_DOT_GROWTH_N = 11;
static const uint8_t RBT_ACCESS_COUNTS[18] PROGMEM = {1, 1, 3, 4, 5, 6, 9, 11, 12, 14, 17, 18, 19, 20, 22, 23, 25, 26};
static constexpr int RBT_ACCESS_COUNTS_N = 18;
static const uint16_t RBT_IDENTITY_FRAMES[26] PROGMEM = {281, 283, 286, 286, 287, 288, 289, 290, 292, 293, 294, 295, 299, 299, 320, 320, 322, 324, 325, 327, 331, 331, 333, 334, 336, 338};
static constexpr int RBT_IDENTITY_N = 26;
static const uint16_t RBT_REQUEST_FRAMES[16] PROGMEM = {367, 369, 371, 372, 373, 374, 375, 377, 377, 378, 379, 380, 381, 382, 384, 386};
static constexpr int RBT_REQUEST_N = 16;
static const RhineBootKey RBT_SCAN_TRACKING[10] PROGMEM = {
    {487, 40.0f}, {492, 28.0f}, {497, 18.0f}, {500, 14.0f}, {505, 8.0f}, {510, 4.0f}, {515, 1.7f}, {520, 0.5f},
    {527, 0.0f}, {568, 0.0f},
};
static constexpr int RBT_SCAN_TRACKING_N = 10;
static const RhineBootKey RBT_PERMISSION_OUT[7] PROGMEM = {
    {545, 1.0f}, {546, 0.4f}, {547, 0.3f}, {548, 0.25f}, {549, 0.1f}, {550, 0.04f}, {551, 0.0f},
};
static constexpr int RBT_PERMISSION_OUT_N = 7;
static const float RBT_WELCOME_INTRO[7] PROGMEM = {
    1.0f, 0.0f, 0.28f, 0.0f, 1.0f, 0.0f, 0.0f,
};

