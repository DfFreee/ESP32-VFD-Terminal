# ESP32-VFD-Terminal — Open-Source GP1247AI Desktop VFD Display

[简体中文](README.md) | **English** | [Build Guide (CN)](docs/BUILD_GUIDE.md) | [Firmware Architecture (CN)](firmware/README.md) | [Developer Guide (CN)](docs/DEVELOPER_GUIDE.md)

> **About This Project**
>
> This project started with two goals: building a desktop VFD terminal I genuinely wanted on my own desk, and testing a multi-agent workflow to see whether AI can build and maintain a full hardware + software project from scratch.
>
> It was created collaboratively by me together with **Gemini 4 Neon, Gemini 4 Helium, Gemini 4 Hydrogen, and DeepSeek V4.1 Flash** — I designed and soldered the electronics hardware, while the AI agents built the software and enclosure.
>
> Because this is a personal hobby project driven by curiosity, it may not be perfect and updates/maintenance may not always be timely. Feedback, forks, and discussions are very welcome!

> A 505nm cyan-green Vacuum Fluorescent Display (VFD) desktop terminal powered by ESP32-S3: a crisp desk clock and weather station when standalone, a real-time bilingual lyrics & 32-band audio spectrum display when playing music, a live PC performance & network speed monitor while gaming or coding, and a desktop notification screen with buzzer alerts — automatically turning off when you leave your desk and waking up the moment you return.

Everything — schematics/PCB, dual-layer acrylic & 3D-printed enclosure, ESP32-S3 firmware, Windows companion services, and the desktop control app — is open source and ready to build or flash out of the box.

---

## Live Hardware Previews

### High-Contrast Industrial Theme Overview
![Industrial UI Preview](docs/images/industrial_ui_preview.png)

### Real-Time Bilingual Lyrics + Full-Width 32-Band Audio Spectrum
![Lyrics & Spectrum Preview](docs/images/lyrics_spectrum_preview.png)

### Smooth Page Indicator Animations & Clean Modern Theme
| Smooth Page Indicator | Modern Theme Overview |
| :---: | :---: |
| ![Page Indicator Animation](docs/images/page_indicator_anim.png) | ![Modern UI Preview](docs/images/modern_ui_preview.png) |

### Dual-Layer Acrylic Panels + 15° 3D-Printed Cradle Stand
![Enclosure Blueprint](enclosure/enclosure_preview_sheet.png)

---

## What Can It Do?

### 1. Standalone Features (Works Without a PC)
- **75Hz Native 4-Level Hardware Grayscale**: Uses dual-page GRAM alternation and 2-bit modulation on the GP1247AI for flicker-free four-level shading (`L0`–`L3`), giving crisp visual depth to typography, charts, stipple patterns, and retro VFD tube ignition / sleep-fade transitions.
- **Dual-Theme Watch Faces**: Syncs automatically over Wi-Fi, backed by an onboard precision RTC (`RX8025T`) with a `CR1220` coin cell so time is never lost when unplugged. Includes an animated weather clock, a **geostationary real-time Earth horizon face** (locked to your timezone meridian with optional live cloud sync from 5 public weather satellites and offline cloud fallback), and a compact music/PC telemetry dashboard.
- **Live Weather & 6-Day Forecast**: Search and switch cities directly from the desktop app or web interface, showing live temperature, weather conditions, and a 6-day high/low temperature curve.
- **Indoor Climate & Auto-Brightness**: Onboard temperature/humidity sensor (`AHT20`) and photoresistor (`GL5528`) display room climate and automatically dim the VFD at night.
- **Presence Detection Auto Sleep/Wake**: Onboard 24GHz mmWave radar (`HLK-LD2410D`) reliably detects even stationary presence while you type, turning off the VFD when you step away to preserve phosphor lifespan and waking instantly when you sit back down.
- **Pomodoro Focus Timer**: Configure focus duration and rounds directly with the jog wheel, with gentle buzzer melodies when a session completes.
- **Daily Briefing & Custom Info Cards**: Combines weather, media controls, 6-day forecast, room climate, 4 customizable info cards (Bilibili followers, GitHub stats, countdowns, PC metrics, or custom JSON endpoints), and a to-do list.
- **Extras**: Hardware diagnostics page, 3D wireframe demo, 8-bit music box, wide mini-game, and monochrome `.vfdv` video playback.

### 2. Connected Windows PC Features
- **Bilingual Lyrics + Live 32-Band Audio Spectrum**: Automatically captures currently playing media on Windows with real-time 32-band audio spectrum and CJK/Latin/Korean/Japanese mixed lyrics. Long lines automatically calculate scroll speed from the LRC line duration so you always finish reading before the line ends.
- **PC Telemetry Monitor**: Displays CPU, GPU, and RAM utilization, real hardware temperatures, fan RPM, history sparklines, and live upload/download network speed charts.
- **Desktop Notification Forwarding**: Mirrors selected Windows toast notifications or script alerts directly onto the VFD with customizable alert tones.

### 3. Desktop Control App: GP1247AI Studio
- **Portable Native Windows App**: Built with React + TypeScript + Tauri (Rust), minimizes to the system tray to keep background services running cleanly.
- **Dual-Mode USB / Wi-Fi Connection**: Plug in USB for zero-prompt 60FPS live screen mirroring and mouse remote control, or connect over Wi-Fi with built-in automatic LAN device discovery.
- **All-in-One Control**: Drag-and-drop menu ordering, theme switching (Industrial / Modern), city weather search, custom card & to-do management, background companion toggles, sensor/radar tuning, JSON config backup/restore, local MP4-to-`.vfdv` video conversion, and **one-click USB firmware flashing** (preserving your Wi-Fi & personal settings by default).
- **Three-Tier Open Plugin Ecosystem**:
  1. **Studio Local Card Plugins (`studio/plugins/cards/`)**: Add custom cards with declarative HTTP JSON configs or local scripts without recompiling firmware (3 demo plugins included).
  2. **Native 4-Level Canvas Streaming & Input Events (`/v1` Open API)**: Stream `253×63` 4-level grayscale frames directly from Python, Node.js, or any language over `http://127.0.0.1:41740/v1` while polling wheel/side-key input events (includes zero-dependency Python demo `studio/examples/vfd_snake_gray4.py`). See [studio/OPEN_API.md](studio/OPEN_API.md).
  3. **4MB Offline Standalone Plugin Slot (`ota_1` + `firmware_plugins/`)**: Upload and run large standalone ESP32-S3 firmware plugins over USB or Wi-Fi with triple brick-prevention safeguards (strict header verification, first-line boot-partition reset back to `app0` inside the plugin, and 1-second 8KB USB rescue in Studio). Long-press the side key or power-cycle anytime to return home (includes 4-level grayscale Game of Life example in `firmware_plugins/life_gray4/`).

---

## Hardware Summary (PCB1 V2.2)

| Component | Part Number | Role |
| --- | --- | --- |
| MCU | **ESP32-S3-WROOM-1-N16R8** | 16MB Flash + 8MB PSRAM, Wi-Fi & native USB |
| VFD Glass | **Futaba GP1247AI** | 253×63 monochrome 505nm Vacuum Fluorescent Display |
| Power Architecture | **CH224A + TPS54302 + WRB1205S-3WR3 + LM3478** | USB-C PD trigger + buck + isolated filament supply + VFD HV boost |
| Presence Radar | **HLK-LD2410D** | 24GHz mmWave human presence detection |
| Climate & RTC | **AHT20 + RX8025T (CR1220)** | Room temperature/humidity & battery-backed RTC |
| Light & Controls | **GL5528 + WS-001 3-way wheel + side key + MLT-7525** | Auto-brightness, one-handed navigation, passive buzzer |

> Full EasyEDA Pro project, BOM, interactive BOM guide, datasheets, and soldering tips are in [hardware/README.md](hardware/README.md).
> **Important Soldering & Safety Notes**: Always **hand-solder buzzer `BZ1` (`MLT-7525`) last** — never put it on a hotplate/reflow oven or the heat will damage it. The VFD boost rail operates around `50V–75V DC`; avoid touching exposed high-voltage pins while powered.

---

## Repository Layout

```text
├── hardware/           # EasyEDA Pro project, BOM, datasheets & hardware guide (CC-BY-NC-SA 4.0)
├── enclosure/          # 2mm acrylic laser-cut DXF panels + 15° 3D-printed stand STL (CC-BY-NC-SA 4.0)
├── firmware/           # ESP32-S3 PlatformIO main firmware source code (MIT)
├── firmware_plugins/   # Standalone ota_1 4MB plugin examples incl. 4-gray Game of Life (MIT)
├── companion/          # Windows background companion scripts & helpers (MIT)
├── studio/             # GP1247AI Studio desktop app, card plugins & Open API docs (MIT)
├── docs/               # Preview images & developer guide
├── NOTICE              # Third-party Earth texture, satellite cloud & font attribution
├── LICENSE             # Software license (MIT)
├── README.md           # Chinese README
└── README_EN.md        # English README
```

---

## Quick Start

### 1. Build & Solder Hardware
1. Open [hardware/eda/ProPrj_GP1247AI_VFD_V2.2.epro2](hardware/eda/ProPrj_GP1247AI_VFD_V2.2.epro2) in EasyEDA Pro to export Gerbers, and source parts from [BOM_GP1247AI_PCB1_V2.2.xlsx](hardware/bom/BOM_GP1247AI_PCB1_V2.2.xlsx).
2. Download `Interactive_BOM_PCB1_V2.2.zip` from **Releases**, extract it, and open the HTML file in any browser to highlight component pads interactively while soldering.
3. Verify power rails (3.3V, filament supply, and HV boost) before soldering the GP1247AI glass.

### 2. Flash Firmware
1. Download `VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin` and `VFD_Flasher.exe` (or use the built-in flasher inside **GP1247AI Studio**) from **Releases**.
2. Connect the board over USB, pick the serial port, and flash.

### 3. Launch GP1247AI Studio
1. Download and extract `GP1247AI_Studio_Portable_v1.2.0.zip` from **Releases**.
2. Double-click **`GP1247AI_Studio.exe`**.
3. Connect directly over USB for instant 60FPS live mirroring, configure Wi-Fi & weather city, and toggle lyrics / PC monitoring services.
4. To try an offline standalone plugin, flash `GP1247AI_Plugin_GameOfLife_4Gray.bin` (also bundled under `plugins/ota_apps/`) to the `ota_1` slot from the **Flash & Video** view, then launch it from the device menu (`Modules -> Launch Plugin Slot`).

---

## Building from Source

- **Firmware** (PlatformIO):
  ```bash
  cd firmware
  pio run
  ```
- **Desktop Studio** (Node.js 20+ & Rust):
  ```bash
  cd studio
  npm install
  npm run build
  cd src-tauri
  cargo build --release
  ```

---

## Credits & Notice

- Built with open-source libraries & fonts: `React`, `Vite`, `Tauri`, `Tailwind CSS`, `lucide-react`, `sonner`, `cmdk`, `@dnd-kit`, `@number-flow/react`, `react-dropzone`, `@floating-ui/react`, `Montserrat` (SIL OFL), `JetBrains Mono` (SIL OFL), and `LibreHardwareMonitor`.
- **Earth Textures, Satellite Feeds & Fonts**: See [NOTICE](NOTICE) for full attribution, including NASA Blue Marble / Black Marble (Public Domain), **Solar System Scope — 2K Earth Clouds ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), downsampled & quantized to 256×128 2-bit)**, NASA GIBS / EUMETSAT public meteorological imagery, and Fusion Pixel 10×10 (SIL OFL 1.1).
- **Fan-Art Theme Disclaimer**: The built-in high-contrast industrial UI theme is a non-commercial fan tribute; all original trademarks and artistic IP belong to their respective owners.

---

## Licenses

This repository uses a **dual software / hardware license**:

- **Software (`firmware/`, `firmware_plugins/`, `companion/`, `studio/`)**: **[MIT License](LICENSE)** (Copyright © 2026 DfFreee).
- **Hardware & Enclosure (`hardware/`, `enclosure/`)**: **[CC-BY-NC-SA 4.0 (Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International)](hardware/LICENSE)**. Free for personal learning, DIY builds, and non-commercial remixes with attribution; commercial sales without permission are prohibited.
