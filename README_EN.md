# ESP32-VFD-Terminal — Open-Source GP1247AI Desktop VFD Display

[简体中文](README.md) | **English** | [Build Guide (CN)](docs/BUILD_GUIDE.md) | [Firmware Architecture (CN)](firmware/README.md) | [Developer Guide (CN)](docs/DEVELOPER_GUIDE.md) | [Hardware Demo Video (Bilibili)](https://b23.tv/fMRJmNO)

> **Community & Demo**
>
> - **Real Hardware Video Demo**: [Bilibili — Open-Source Desktop VFD Terminal Full Ecosystem Demo](https://b23.tv/fMRJmNO)
> - **QQ Community Group**: `1108119652`

> **About This Project**
>
> This project started with two goals: building a desktop VFD terminal I genuinely wanted on my own desk, and testing a multi-agent workflow to see whether AI can build and maintain a full hardware + software project from scratch.
>
> It was created collaboratively by me together with **Gemini 4 Neon, Gemini 4 Helium, Gemini 4 Hydrogen, and DeepSeek V4.1 Flash** — I designed and soldered the electronics hardware, while the AI agents built the software and enclosure.
>
> Because this is a personal hobby project driven by curiosity, it may not be perfect and updates/maintenance may not always be timely. Feedback, forks, and discussions are very welcome!

> A 505nm cyan-green Vacuum Fluorescent Display (VFD) desktop terminal powered by ESP32-S3: a crisp desk clock and weather station standalone, a real-time dot-matrix bilingual lyrics & 32-band audio spectrum display when playing music, a live PC performance & network speed monitor while gaming or coding, and a desktop notification screen with buzzer alerts — automatically turning off when you leave your desk and waking instantly when you return.

Everything — schematics/PCB, dual-layer acrylic & 3D-printed enclosure, ESP32-S3 firmware, Windows companion services, and the desktop control app — is open source and ready to build or flash out of the box.

---

## Hardware Photos & Live Render Previews

- **Real Hardware Demo Video**: [Watch on Bilibili](https://b23.tv/fMRJmNO)

### Real Hardware Photos (Without Enclosure Yet)
| Front (Futaba GP1247AI VFD Panel) | Back (PCB1 V2.2 Mainboard) |
| :---: | :---: |
| ![Hardware Front](docs/images/hardware_front_real.jpg) | ![Hardware Back](docs/images/hardware_back_real.jpg) |

### On-Device Emergency WebUI vs. Desktop GP1247AI Studio
![WebUI vs Studio Comparison](docs/images/webui_vs_studio_compare.jpg)

### High-Contrast Industrial Theme (75Hz 4-Level Grayscale)
![Industrial UI Preview](docs/images/industrial_ui_preview.png)

### Clean Modern Theme (75Hz 4-Level Grayscale)
![Modern UI Preview](docs/images/modern_ui_preview.png)

### Bilingual Dot-Matrix Lyrics + Full-Width 32-Band Audio Spectrum
![Lyrics & Spectrum Preview](docs/images/lyrics_spectrum_preview.png)

### Three-Tier Open Plugin Ecosystem (4-Gray Canvas Streaming + 4MB Offline Slot)
![Plugin Ecosystem Preview](docs/images/plugin_ecosystem_preview.png)

### Dual-Layer Acrylic Panels + 15° 3D-Printed Cradle Stand
![Enclosure Blueprint](enclosure/enclosure_preview_sheet.png)

---

## What Can It Do?

### 1. Standalone Features (Works Without a PC)
- **75Hz Native 4-Level Hardware Grayscale**: Uses dual-page GRAM alternation and 2-bit modulation on the GP1247AI for flicker-free four-level shading (`L0`–`L3`), giving crisp visual depth to typography, charts, retro VFD tube ignition, ballast flicker, single-digit lightning strikes, and smooth sleep-fade transitions.
- **Dual-Theme Watch Faces (Power-Loss Memory)**: Syncs over Wi-Fi, backed by an onboard precision RTC (`RX8025T`) with a `CR1220` coin cell:
  - **Clean Modern (4 faces)**: Animated Weather Clock / Minimal 60s Ring Clock / Modern Desk Dashboard / Live Satellite Earth.
  - **High-Contrast Industrial (3 faces)**: Flip Clock / Live Satellite Earth / Industrial Desk Dashboard.
  - The **geostationary real-time Earth horizon face** locks to your timezone meridian with optional live cloud sync from 5 public weather satellites and offline cloud fallback.
- **Live Weather & 6-Day Forecast**: Search cities from Studio or the web interface; saving automatically triggers an immediate refresh with 6-day high/low temperature curves.
- **Indoor Climate & Auto-Brightness**: Onboard `AHT20` temperature/humidity sensor and `GL5528` photoresistor dim the VFD smoothly at night.
- **Presence Detection Auto Sleep/Wake**: Onboard 24GHz mmWave radar (`HLK-LD2410D`) detects stationary presence while typing, sleeps automatically when you step away, and wakes immediately on return.
- **9-Channel Buzzer Event Mask**: Toggle 9 individual buzzer events (wheel click, ignition SFX, thunder, page transition, Pomodoro, sit reminder, notifications, lab game, etc.) with one-click presets.
- **Extras**: Pomodoro focus timer, daily briefing board with 4 custom info cards & to-do list, hardware diagnostics, 3D wireframe demo, 8-bit music box, wide mini-game, and `.vfdv` monochrome video playback.

### 2. Connected Windows PC Features
- **Dot-Matrix Bilingual Lyrics + Full-Width 32-Band Spectrum**: Crisp 10×10 pixel-font rendering prevents glyph ink bleed and clipping across CJK/Latin/Korean/Japanese lyrics. Long lines adapt scroll speed from LRC line duration, and the vinyl view features independent smooth 360° reel rotation.
- **PC Telemetry Monitor**: Displays CPU, GPU, and RAM utilization, real hardware temperatures, fan RPM, history sparklines, and dual upload/download network speed charts.
- **Desktop Notification Forwarding**: Mirrors selected Windows toast notifications or script alerts directly onto the VFD with customizable alert tones.

### 3. Desktop Control App: GP1247AI Studio (`v1.2.1`)
- **Dual-Mode USB / Wi-Fi Connection**: Plug in USB for zero-prompt **60FPS 4-level grayscale live screen mirroring** and mouse remote control, or connect over Wi-Fi with built-in automatic LAN device discovery.
- **All-in-One Control**: Drag-and-drop menu ordering, theme & grayscale/1-bit hot switching, city weather search, custom card & to-do management, 9-channel buzzer switches, companion service toggles, sensor/radar tuning, JSON backup/restore, local MP4-to-`.vfdv` conversion, and **one-click USB firmware flashing** (preserving Wi-Fi & personal settings by default).
- **Three-Tier Open Plugin Ecosystem**:
  1. **Studio Local Card Plugins (`studio/plugins/cards/`)**: Declarative HTTP JSON configs or single-file scripts without recompiling firmware (3 demos included).
  2. **Native 4-Level Canvas Streaming & Input Events (`/v1` Open API)**: Stream `253×63` 4-level grayscale frames over `http://127.0.0.1:41740/v1` while polling wheel/side-key events (includes zero-dependency Python Snake demo `studio/examples/vfd_snake_gray4.py`). See [studio/OPEN_API.md](studio/OPEN_API.md).
  3. **4MB Offline Standalone Plugin Slot (`ota_1` + `firmware_plugins/`)**: Upload and run standalone ESP32-S3 firmware plugins over USB or Wi-Fi with triple brick-prevention safeguards (image header check, first-line boot-partition reset back to `app0`, and 1-second 8KB USB rescue in Studio). Long-press the side key or power-cycle to return home (includes 4-gray Game of Life in `firmware_plugins/life_gray4/`).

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
> **Soldering & Safety**: Always **hand-solder buzzer `BZ1` (`MLT-7525`) last** — never put it on a hotplate/reflow oven. The VFD boost rail runs at `50V–75V DC`; handle powered boards with care.

---

## Future Hardware Roadmap

Planned revisions build directly on PCB1 V2.2 to address two practical desktop power scenarios:

1. **12V DC Barrel Jack Input + Simultaneous USB Serial / Flashing**
   - Add a dedicated 12V DC barrel jack using dual-path anti-backfeed OR-ing power: 12V DC takes priority via a Schottky or ideal diode onto the main bus, while USB-C `VBUS` passes through a back-to-back P-MOS load switch that automatically disconnects USB power when 12V DC is plugged in;
   - This prevents 12V backfeeding into your PC motherboard while keeping `D+/D-/GND` active, enabling **full 12V display power alongside USB 60FPS mirroring, serial logging, and firmware flashing**;
   - Upgrade the HV/filament hardware interlock from a single PD-ready pin to a main-bus `>= 10.5V` UVLO threshold — PC 5V USB alone still locks out high voltage safely, while either 12V DC or 12V PD unlocks the display automatically.
2. **Power-Loss Protection (Safe VFD Shutdown Sequence)**
   - Add a pre-diode voltage-drop detector (threshold `~9.5–10V`) paired with logic-rail holdup capacitance (`30–80ms` reserve);
   - On sudden cable removal, hardware + interrupt trigger the standard safe VFD shutdown sequence: **blank/stop scan → disable LM3478 boost & actively bleed 75V anode / 50V grid capacitors within tens of milliseconds → cut filament power last**;
   - Eliminates residual bright flashing lines when abruptly unplugged and extends cathode lifespan.

---

## Repository Layout

```text
├── hardware/           # EasyEDA Pro project, BOM, datasheets & hardware guide (CC-BY-NC-SA 4.0)
├── enclosure/          # 2mm acrylic laser-cut DXF panels + 15° 3D-printed stand STL (CC-BY-NC-SA 4.0)
├── firmware/           # ESP32-S3 PlatformIO main firmware source code (MIT)
├── firmware_plugins/   # Standalone ota_1 4MB plugin examples incl. 4-gray Game of Life (MIT)
├── companion/          # Windows background companion scripts & helpers (MIT)
├── studio/             # GP1247AI Studio desktop app, card plugins & Open API docs (MIT)
├── docs/               # Guides & preview renders
│   ├── BUILD_GUIDE.md
│   ├── DEVELOPER_GUIDE.md
│   └── images/
├── NOTICE              # Third-party Earth texture, satellite cloud & font attribution
├── LICENSE             # Software license (MIT)
├── README.md           # Chinese README
└── README_EN.md        # English README
```

---

## Quick Start

1. **Build & Solder**: Open [ProPrj_GP1247AI_VFD_V2.2.epro2](hardware/eda/ProPrj_GP1247AI_VFD_V2.2.epro2) to export Gerbers, source parts from [BOM_GP1247AI_PCB1_V2.2.xlsx](hardware/bom/BOM_GP1247AI_PCB1_V2.2.xlsx), and use `Interactive_BOM_PCB1_V2.2.zip` from **Releases** while soldering. Verify all power rails before soldering the GP1247AI glass.
2. **Flash & Launch Studio**: Download **`GP1247AI_Studio_Portable_v1.2.1.zip`** from **Releases**, extract it, and double-click **`GP1247AI_Studio.exe`**.
   - The portable package already bundles `VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin` and `esptool.exe` under `resources/flasher/`. Standalone `VFD_Flasher.exe` is also available in Releases.
   - Choose full write for blank chips; future upgrades preserve Wi-Fi, weather, cards, and 9-channel buzzer settings by default.
3. **Upload Extended CJK Font (Recommended)**: Download **`cn10_gb2312.bin`** (25,000+ pixel glyphs) from **Releases** and upload it from **Flash & Video** in Studio.
4. **Try the Standalone Plugin**: `GP1247AI_Plugin_GameOfLife_4Gray.bin` is bundled under `plugins/ota_apps/`. Flash it to `ota_1` from **Flash & Video**, then launch it on the device via **`MODULES -> PLUGIN: <name>`**. Long-press the side key or power-cycle to return to the main firmware.

---

## Building from Source

- **Main Firmware** (PlatformIO):
  ```bash
  cd firmware
  pio run
  ```
- **Standalone Plugin Example** (see [firmware_plugins/life_gray4/README.md](firmware_plugins/life_gray4/README.md)):
  ```bash
  cd firmware_plugins/life_gray4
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
- **Companion Scripts**: See [companion/README.md](companion/README.md).

---

## Credits & Notice

- Built with open-source libraries & fonts: `React`, `Vite`, `Tauri`, `Tailwind CSS`, `lucide-react`, `sonner`, `cmdk`, `@dnd-kit`, `@number-flow/react`, `react-dropzone`, `@floating-ui/react`, `Montserrat` (SIL OFL), `JetBrains Mono` (SIL OFL), and `LibreHardwareMonitor`.
- **Earth Textures, Satellite Feeds & Fonts**: See [NOTICE](NOTICE) for full attribution, including NASA Blue Marble / Black Marble (Public Domain), **Solar System Scope — 2K Earth Clouds ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), downsampled & quantized to 256×128 2-bit)**, NASA GIBS / EUMETSAT public meteorological imagery, and Fusion Pixel 10×10 (SIL OFL 1.1).
- **Fan-Art Theme Disclaimer**: The built-in high-contrast industrial UI theme is a non-commercial fan tribute; all original trademarks and artistic IP belong to their respective owners.

---

## Licenses

- **Software (`firmware/`, `firmware_plugins/`, `companion/`, `studio/`)**: **[MIT License](LICENSE)** (Copyright © 2026 DfFreee).
- **Hardware & Enclosure (`hardware/`, `enclosure/`)**: **[CC-BY-NC-SA 4.0](hardware/LICENSE)**. Free for personal learning, DIY builds, and non-commercial remixes with attribution; commercial sales without permission are prohibited.
