# MosaicOS

**MosaicOS** is an open-source, bilingual (**English** / **Catalan**) modular display OS for **Adafruit Matrix Portal S3 (ESP32-S3)** driving a **128×64 P2 HUB75 RGB LED matrix** behind 2 mm smoked acrylic.

It includes a self-hosted mobile/desktop web Control Center (`http://mosaicos.local`), QR-based first-boot Wi-Fi provisioning, modular apps with live display takeover and Night Mode overrides, and automated **GitHub Releases Pull-OTA** with hardware A/B rollback protection.

---

## Key Features

- **Smooth 128×64 HUB75 DMA Rendering:** Double-buffered ESP32-S3 I2S DMA engine (`240+ Hz` minimum refresh rate), 6-bit color depth, gamma-tuned brightness curve for smoked acrylic, live RGB/BRG channel remapping, and selectable panel driver ICs (`GENERIC`, `FM6126A`, `ICN2038S`, `FM6124`).
- **Zero-Friction First-Boot Setup:** 2-step QR code Wi-Fi Captive Portal (`MosaicOS-Setup` → `http://192.168.4.1`) with network scanning and configurable `.local` mDNS hostname.
- **Self-Hosted Control Center PWA:** Served directly from LittleFS (`data/www/`), fully bilingual (**EN / CA**), with live display power/brightness controls, interactive OpenStreetMap location picker, Night Mode scheduling, per-app configuration forms rendered dynamically from C++ JSON schemas, and OTA management.
- **Modular App Architecture:** Built-in apps implement a clean `App` interface supporting independent settings, background Core 0 FreeRTOS network workers (synchronized via `TlsLock`), urgent display takeover, and two-tier Night Mode overrides.
- **Wireless OTA Updates & Rollback:** One-click updates from official GitHub Releases (`carlesibanez/MosaicOS`) with MD5 verification, smart LittleFS delta skipping, and automatic 30-second boot rollback if a new firmware fails to start cleanly.

---

## Built-in Apps

| App | ID | Default | Summary | Documentation |
| :--- | :--- | :---: | :--- | :--- |
| **Digital Clock & Weather** | `clock` | Enabled *(always on)* | 24h/12h clock, localized EN/CA date, optional seconds, 6-color accent palette, and live MET Norway / Open-Meteo weather split view | [src/apps/clock/README.md](src/apps/clock/README.md) |
| **Flights Radar & Tracker** | `flights` | Disabled | Live overhead ADS-B aircraft radar with 3-source route consensus + specific flight tracking takeover (delayed, airborne, landed) | [src/apps/flights/README.md](src/apps/flights/README.md) |

---

## System Architecture

```text
MosaicOS/
├── include/
│   ├── version.h              # MOSAICOS_VERSION, fixed GitHub repo & OTA URLs, User-Agent
│   └── hardware_config.h      # Matrix Portal S3 HUB75 pinout & USB-C power safety limits
├── src/
│   ├── main.cpp               # Setup, button handling, ~25 FPS render loop, Night Mode logic
│   ├── core/                  # ConfigManager (NVS), TimeManager (NTP/POSIX TZ), I18n, Buttons, StateBus
│   ├── display/               # DisplayEngine (HUB75 DMA + U8g2 + QR) & OverlayManager
│   ├── net/                   # WifiProvisioning, WebApiServer, OtaManager, TlsLock
│   └── apps/
│       ├── App.h              # Base interface for modular apps
│       ├── AppManager.*       # Registration, persistence, switching, takeover, night overrides
│       ├── clock/             # ClockApp + MetWeatherIcons.h + README.md
│       └── flights/           # FlightApp + FlightTypes.h + README.md
├── data/
│   ├── www/                   # Control Center & Captive Portal PWA (packed into littlefs.bin)
│   └── logos/                 # 40 × 32×32 RGB565 airline icons (packed into littlefs.bin)
├── tools/
│   ├── generate_logos.mjs     # Regenerates data/logos/*.bin
│   └── generate_weather_icons.ps1 # Regenerates src/apps/clock/MetWeatherIcons.h
├── .github/workflows/
│   ├── ci.yml                 # Build check on pushes/PRs to main
│   └── release.yml            # Automated build, factory.bin, manifest.json & GitHub Release
├── platformio.ini             # pioarduino ESP32-S3 build configuration & dependencies
├── partitions_8mb_ota.csv     # 8 MB Flash dual-OTA + LittleFS partition layout
├── LICENSE                    # GNU AGPL-3.0
└── THIRD_PARTY_NOTICES.md     # Library, asset & API license attributions
```

### 8 MB Flash Partition Layout (`partitions_8mb_ota.csv`)

| Partition | Type / SubType | Offset | Size | Purpose |
| :--- | :--- | :--- | ---: | :--- |
| `nvs` | `data` / `nvs` | `0x9000` | 32 KB | Wi-Fi credentials, system/app settings, `fs_md5`, AeroAPI daily budget |
| `otadata` | `data` / `ota` | `0x11000` | 8 KB | Active boot slot selector (`app0` / `app1`) |
| `app0` | `app` / `ota_0` | `0x20000` | 2.50 MB | Firmware slot A |
| `app1` | `app` / `ota_1` | `0x2A0000` | 2.50 MB | Firmware slot B |
| `spiffs` | `data` / `spiffs` | `0x520000` | 2.81 MB | LittleFS filesystem (`data/www/` + `data/logos/`) |
| `coredump` | `data` / `coredump` | `0x7F0000` | 64 KB | Crash diagnostics |

---

## Hardware Setup & Power Safety

### Pre-Power Checklist
1. **Address `E` Line Jumper (1/32 Scan):** Check the HUB75 silkscreen on the back of your 128×64 P2 panel.
   - Address `E` on **Pin 8**: no board modification required (Adafruit default).
   - Address `E` on **Pin 16**: cut the Pin 8 trace on the back of the Matrix Portal S3 and solder-bridge to **Pin 16**.
2. **Driver IC & Color Order:** Shift-register driver (`GENERIC`, `FM6126A`, `ICN2038S`, `FM6124`) and RGB channel order (`BRG` default, plus `RGB`/`RBG`/`GRB`/`GBR`/`BGR`) are configurable live in **Settings → Hardware & Panel**.
3. **Power Supply:** Connect the Matrix Portal S3 `5V` / `GND` screw terminals to the panel power harness (double-check polarity) and power via USB-C using a **5 V / 3 A** supply. Default brightness is **35%** with a **45%** safety ceiling (adjustable up to **60%** max).

### Onboard Physical Buttons
| Button | Press | Action |
| :--- | :--- | :--- |
| **UP** (GPIO 6) | Short press | Increase brightness by 5% (up to ceiling) + show OSD |
| **DOWN** (GPIO 7) | Short press | Decrease brightness by 5% (down to 0%) + show OSD |
| **UP** (GPIO 6) | Long press (2 s) | Cycle to the next enabled app |
| **DOWN** (GPIO 7) | Long press (2 s) | Enter Wi-Fi Setup AP mode (`MosaicOS-Setup`) |

---

## Installation & First-Boot Setup

### Option A — Flash Prebuilt GitHub Release (`factory.bin`)
Download `factory.bin` from the [latest GitHub Release](https://github.com/carlesibanez/MosaicOS/releases/latest). Hold **BOOT**, tap **RESET**, release **BOOT** if no COM port appears, then run:

```bash
esptool.py --chip esp32s3 --baud 921600 write_flash 0x0 factory.bin
```

`factory.bin` already merges `bootloader.bin` (`0x0`), `partitions.bin` (`0x8000`), `boot_app0.bin` (`0x11000`), `firmware.bin` (`0x20000`), and `littlefs.bin` (`0x520000`).

### Option B — Build & Flash from Source (PlatformIO)
```powershell
# 1. Build & flash firmware
pio run --target upload

# 2. Build & flash LittleFS (data/www/ + data/logos/)
pio run --target uploadfs

# Optional: serial logs at 115200 baud
pio device monitor
```

### First-Boot Wi-Fi Provisioning
1. On power-up, MosaicOS shows the boot splash, then **Step 1/2** (`MosaicOS-Setup` + Wi-Fi QR code).
2. Scan the QR code (or join the open `MosaicOS-Setup` AP manually).
3. The panel switches to **Step 2/2** (`http://192.168.4.1` + URL QR code) and opens the Captive Portal.
4. Tap **Scan Wi-Fi Networks**, select your **2.4 GHz** network, enter your password, optionally adjust the `.local` hostname, and tap **Save & Connect**.
5. Once connected, the matrix displays `http://mosaicos.local` and its DHCP IP for 5 seconds, then launches the **Digital Clock**.

---

## Wireless Updates (OTA) & Release Pipeline

### Updating on Your Device
1. Open `http://mosaicos.local` → **Settings → Updates & New Apps (OTA)**.
2. Tap **Check for Updates**. The ESP32-S3 fetches the fixed official release manifest:
   `https://github.com/carlesibanez/MosaicOS/releases/latest/download/manifest.json`
3. If a newer SemVer release is available, tap **Install Update**.
   - HUB75 DMA pauses automatically before SPI flash writes.
   - If `littlefs_md5` changed since the previous install, `littlefs.bin` is downloaded and flashed first (`0–45%`); otherwise it is skipped so code-only updates finish faster.
   - `firmware.bin` is streamed into the **inactive** OTA slot (`app0` or `app1`), verified by MD5, activated, and booted automatically.
   - **30-Second Auto-Rollback:** After reboot, `OtaManager` waits 30 seconds of healthy uptime before calling `esp_ota_mark_app_valid_cancel_rollback()`. A broken firmware automatically reverts to the previous working slot.
4. For offline/LAN recovery, **Local LAN Upload** at `http://mosaicos.local/update` (`ElegantOTA`) stays available directly from firmware flash.

### Cutting a New Release (Maintainers)
`MOSAICOS_VERSION` in [include/version.h](include/version.h) is the single source of truth (`MAJOR.MINOR.PATCH`). Release tags use a matching `v` prefix (`vX.Y.Z`).

- **Method 1 — One-Click GitHub Action (Recommended):**
  Open **Actions → Build & Publish Release → Run workflow**, enter the new version (e.g. `0.1.1`) and an optional one-line summary. The workflow bumps `include/version.h`, commits `chore(release): v0.1.1`, pushes tag `v0.1.1`, compiles `firmware.bin` + `littlefs.bin` + `factory.bin`, computes MD5s, generates `manifest.json`, and publishes the GitHub Release.
- **Method 2 — Tag Push:**
  Update `MOSAICOS_VERSION` in `include/version.h`, commit to `main`, and push an annotated tag:
  ```bash
  git tag -a v0.1.1 -m "Short one-line release summary"
  git push origin main v0.1.1
  ```
  CI aborts if the tag version does not match `MOSAICOS_VERSION` to prevent infinite OTA update loops.

Every release attaches `manifest.json`, `firmware.bin`, `littlefs.bin`, `factory.bin`, `LICENSE`, and `THIRD_PARTY_NOTICES.md`.

---

## Extending MosaicOS & Regenerating Assets

### Adding a New App
1. Create a folder under `src/apps/<your_app>/` implementing the `App` base class in [src/apps/App.h](src/apps/App.h) (`id`, `version`, `update`, `render`, optional `writeConfigSchema` / `writeConfig` / `applyConfig`, `wantsDisplayTakeover`, and `inhibitsNightMode`).
2. Add localized name, description, and config labels in `src/core/I18n.h` / `I18n.cpp`.
3. Instantiate and register your app in `src/main.cpp` via `gApps.registerApp(&gYourApp)`.
4. Add a `README.md` inside `src/apps/<your_app>/`.

### Regenerating Visual Assets
- **Airline Logos (`data/logos/*.bin`):**
  ```bash
  node tools/generate_logos.mjs
  ```
- **Weather Icons (`src/apps/clock/MetWeatherIcons.h`):**
  ```powershell
  .\tools\generate_weather_icons.ps1
  ```

---

## License & Data Attributions

**MosaicOS** is licensed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE). Full copyright notices, font licenses, and compliance details are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

- **Weather Data:** [MET Norway Locationforecast 2.0](https://api.met.no/) & [Open-Meteo](https://open-meteo.com/) (CC BY 4.0)
- **Weather Icons:** [metno/weathericons](https://github.com/metno/weathericons) (MIT License)
- **Map Tiles:** © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors (ODbL 1.0)
- **Live Flight Data:** [adsb.lol](https://adsb.lol/) (ODbL 1.0), [adsb.fi](https://opendata.adsb.fi/), [adsb.im](https://adsb.im/), [ADSBDB](https://www.adsbdb.com/), [hexdb.io](https://hexdb.io/), and optional user-supplied [FlightAware AeroAPI](https://www.flightaware.com/commercial/aeroapi/) key.
