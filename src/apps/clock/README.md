# Digital Clock & Weather (`clock`)

The built-in **Digital Clock & Weather** app (`ClockApp`, `id: "clock"`) is the default, always-enabled application in MosaicOS. In addition to acting as the primary screen, it is injected into `FlightApp` as the seamless fallback view whenever no aircraft are currently detected overhead.

---

## Display Layouts (128×64)

### 1. Full-Width Centered Layout
Used when **Show Weather** is disabled or before the first weather forecast has been fetched:
- Large clock digits (`u8g2_font_logisoso22_tn`), supporting **24-hour** (`HH:MM`) or **12-hour** (`HH:MM AM/PM`) formats.
- Optional live seconds (`:SS`) in the selected accent color.
- Optional localized short date line underneath (`English` or `Catalan`, via `TimeManager`).

### 2. Split Clock + Weather Layout (`2/3 + 1/3`)
Activated automatically when weather is enabled and a valid forecast is available:
- **Left Panel (`x = 0..85`):** Clock digits (`HH:MM`, optional `:SS` / `AM`/`PM`) and localized date centered at `x = 43`.
- **Divider (`x = 87`):** Subtle 1 px vertical slate rule (`y = 10..53`).
- **Right Panel (`x = 88..127`):** `20×20` RGB565 weather icon (`x = 98, y = 12`) above rounded temperature (`°C`, centered at `x = 108`).

### Night Mode Palette
When MosaicOS Night Mode is active (and not overridden by this app):
- Clock digits shift to muted slate (`rgb(203, 213, 225)`).
- Accent color shifts to subdued slate-blue (`rgb(148, 163, 184)`).
- Weather icon pixel luminance is scaled down to **55%** for comfortable bedroom viewing behind smoked acrylic.

---

## Weather Architecture (`weather_net` Worker)

Weather fetching runs exclusively on a dedicated **Core 0 FreeRTOS task** (`weather_net`, 12 KB stack) so the ~25 FPS display loop and `AsyncTCP` web server never block on TLS handshakes:

- **Zero API Keys Required:** Uses the system **Home Location** configured in **Settings → Location** (coordinates rounded to 4 decimal places in accordance with MET Norway guidelines).
- **Primary Provider — MET Norway Locationforecast 2.0 (`api.met.no`):**
  - Sends an identifying `User-Agent` pointing to `https://github.com/carlesibanez/MosaicOS` (`MOSAICOS_USER_AGENT`).
  - Guarded by `TlsLock::Guard` to avoid concurrent mbedTLS heap contention with `FlightApp`.
  - Uses a lightweight **2 KB streaming prefix parser** (`HTTP/1.0`) to extract `air_temperature` and the best available `symbol_code` (`next_1_hours` → `next_6_hours` → `next_12_hours`) without buffering the full ~40 KB forecast JSON in RAM.
- **Automatic Fallback — Open-Meteo (`api.open-meteo.com`):**
  - Automatically queried if MET Norway fails or returns non-200 HTTP status.
- **Polling & Power Awareness:**
  - Successful refresh cadence: every **20 minutes**.
  - Error retry cadence: every **2 minutes**.
  - Immediately refreshes when Home Location coordinates change or when **Show Weather** is toggled back on.
  - Pauses polling while the display is turned off (or Night Mode `OFF` behavior is active).
  - Exposes live weather JSON under `weather` in `GET /api/status` (including `source` and `met_err` diagnostics when falling back).

---

## Configuration Schema

Configurable from the Control Center PWA under **Apps → Digital Clock → Show Settings**:

| Key | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `use_24h` | `boolean` | `true` | Toggle between 24-hour (`14:30`) and 12-hour (`02:30 PM`) display |
| `show_seconds` | `boolean` | `false` | Show `:SS` seconds next to the main time |
| `show_date` | `boolean` | `true` | Display localized EN/CA date below the clock |
| `show_weather` | `boolean` | `true` | Enable the 2/3–1/3 split weather panel |
| `accent_color` | `color` | `#38bdf8` | Discrete 6-color palette (`#38bdf8`, `#f8fafc`, `#fbbf24`, `#34d399`, `#f43f5e`, `#a78bfa`) |
| `override_night_mode` | `boolean` | `false` | Keep the clock awake during Night Mode (when global override permission is enabled) |

---

## Weather Icons & Regeneration

The 10 embedded `20×20` RGB565 weather icons (`clearsky_day`, `clearsky_night`, `partlycloudy_day`, `partlycloudy_night`, `cloudy`, `fog`, `lightrain`, `rain`, `snow`, `rainandthunder`) live in `MetWeatherIcons.h` and are tuned specifically for high contrast on dark LEDs behind smoked acrylic.

To regenerate `MetWeatherIcons.h` from upstream PNGs:

```powershell
.\tools\generate_weather_icons.ps1
```

Pass `-PreviewOut path\to\sheet.png` to also save a visual contact sheet for inspection.

---

## Credits & License Notes

- **Weather Icons:** Rasterized from [metno/weathericons](https://github.com/metno/weathericons) (**MIT License**).
- **Weather Data:** Provided by **MET Norway** (`api.met.no`, **CC BY 4.0 / NLOD 2.0**) and **Open-Meteo** (`api.open-meteo.com`, **CC BY 4.0**).
- Part of **MosaicOS** — see root [LICENSE](../../../LICENSE) and [THIRD_PARTY_NOTICES.md](../../../THIRD_PARTY_NOTICES.md).
