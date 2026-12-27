#pragma once
#include <stdint.h>

// ============================================================================
// GP1247AI V4.0 — Frozen PCB1 V2.2 Pinout & Electrical Constants (FW-01)
// Hardware: ESP32-S3-WROOM-1-N16R8 + Futaba GP1247AI (253x63 VFD, SPI2)
// Verified against GP1247AI_Netlist_v1.2.net (2026-12-15)
// ============================================================================

namespace BoardPins {

// --- GP1247AI VFD (SPI2, 180 deg inverted mounting, 253x63) ---
constexpr int VFD_RST      = 9;      // active LOW (10k pull-up)
constexpr int VFD_CS       = 10;     // active LOW (10k pull-up)
constexpr int VFD_DIO      = 11;     // SPI2 MOSI (LSB-First driver in FW-02)
constexpr int VFD_CLK      = 12;     // SPI2 SCK (target 4 MHz)
constexpr int VFD_INT      = 13;     // frame-sync interrupt input
constexpr int VFD_FIL_EN   = 14;     // active HIGH: filament isolated supply AND-gate enable
constexpr int VFD_HV_EN    = 15;     // active HIGH: 75V/50V boost AND-gate enable
constexpr uint32_t VFD_SPI_HZ = 4000000;

// --- VFD Geometry (253 x 63; 8 byte-bands x 253 columns = 2024 B framebuffer) ---
constexpr int VFD_WIDTH       = 253;
constexpr int VFD_HEIGHT      = 63;
constexpr int VFD_BANDS       = 8;    // rows 0..63, row 63 is off-panel padding
constexpr int VFD_FB_BYTES    = VFD_BANDS * VFD_WIDTH; // 2024 B (8 x 253 band layout)

// --- Passive Buzzer (MLT-7525 + AO3400A low-side driver) ---
constexpr int BUZZER_PWM      = 16;   // MUST be driven LOW at boot / idle

// --- I2C Bus (100 kHz) ---
constexpr int I2C_SCL         = 7;
constexpr int I2C_SDA         = 8;
constexpr uint32_t I2C_FREQ   = 100000;

constexpr uint8_t ADDR_AHT20   = 0x38; // U10: Temp & Humidity (RC filtered VDD)
constexpr uint8_t ADDR_RX8025T = 0x32; // U11: TCXO RTC + CR1220 backup

// --- Millimeter-Wave Human Presence Radar (HLK-LD2410D, 115200 bps dual-duplex) ---
constexpr int LD2410_RX       = 4;
constexpr int LD2410_TX       = 5;
constexpr int LD2410_OUT      = 6;     // digital presence (HIGH = present)
constexpr uint32_t LD2410_BAUD = 115200; // LD2410D default (legacy 256000/9600 probes retained)

// --- Three-Way Navigation Wheel (SW3: WS-001, active LOW, 10k + 100nF RC) ---
constexpr int WHEEL_LEFT      = 18;
constexpr int WHEEL_OK        = 2;
constexpr int WHEEL_RIGHT     = 21;

// --- Ambient Light Sensor (GL5528, 10k pull-up; brighter -> lower voltage) ---
constexpr int ADC_LDR         = 1;     // ADC1_CH0

// --- Boot Button & Debug UART0 (J2 3-pin bent header, no VCC) ---
constexpr int KEY_BOOT        = 0;     // SW2
constexpr int U0_TX           = 43;
constexpr int U0_RX           = 44;

// --- Network & Companion Ports ---
constexpr uint16_t HTTP_PORT      = 80;
constexpr uint16_t PCMON_UDP_PORT = 4210;

} // namespace BoardPins
