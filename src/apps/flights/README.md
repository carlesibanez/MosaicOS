# Flights Radar & Tracker (`flights`)

The **Flights Radar & Tracker** app (`FlightApp`, `id: "flights"`) turns your MosaicOS display into a dual-mode aviation board:

1. **Overhead Nearby Radar:** Scans live ADS-B traffic within a configurable radius around your home location and cycles through overhead aircraft with airline badges, routes, telemetry, and route progress.
2. **Tracked Flight Takeover:** Lets you track a specific flight by **Flight #** or **Route** from the Control Center Dashboard, automatically taking over the 128×64 matrix when the flight is **delayed**, **in the air**, or **landed**.

This app is disabled by default and can be toggled on under **Apps** in the MosaicOS Control Center.

---

## Mode 1 — Overhead Nearby Radar

When **Flights** is enabled and active on screen:
- Polls live ADS-B aircraft around the system **Home Location** (radius `2–150 km`, default `15 km`).
- Polling cadence: **15 s** while aircraft are overhead, **30 s** when the sky is empty.
- Slides cycle automatically every `4–30 s` (default `8 s`) with an index badge (`1/3`) in the top-right corner.
- **Empty-Sky Fallback:** When zero aircraft are within range, `FlightApp` renders `ClockApp` seamlessly so the display never sits blank.
- **Card Layout (128×64):**
  - Left `32×32` airline logo loaded from LittleFS (`/logos/<ICAO>.bin`).
  - Flight number (or callsign), `ORIGIN ✈ DEST` IATA codes, and smoothly scrolling localized EN/CA city names (or registration / airline name for private flights).
  - Altitude, ground speed, distance from home, cardinal heading (EN/CA: `SW`/`SO`, `W`/`O`), and aircraft ICAO type code (`A320`, `B738`, etc.) in **metric** (`m`, `km/h`, `km`) or **aviation** (`ft`, `kt`, `nm`) units.
  - Optional 2 px route progress bar along the bottom edge.

### 3-Source Free Route Consensus & Geometric Validation
All background networking runs on a dedicated Core 0 FreeRTOS worker (`flight_net`, 12 KB stack) guarded by `TlsLock::Guard`. To maximize route accuracy without requiring paid APIs, `FlightApp` combines three free sources:

1. **`hexdb.io`** — Primary aircraft metadata (`RegisteredOwners`, `OperatorFlagCode`, `Registration`, `ICAOTypeCode`) and IATA route candidates.
2. **`adsb.im`** (`/api/0/routeset`) — Batched callsign-to-route lookups (every 35 s, cached 30 min) with plausibility filtering.
3. **`api.adsbdb.com`** — Callsign route lookup and airline name fallback.

Every candidate route is validated geometrically against the aircraft's live latitude/longitude and heading (`FlightGeo::isRouteGeometricallyPlausible`, including detection of reversed return-leg database entries). General aviation, helicopters, flight schools, and business jets (`FlightGeo::isGeneralAviationOrBizjet`) are automatically filtered out from optional paid fallback calls. A built-in table provides instant bilingual EN/CA names and coordinates for 39 major airports, falling back to `hexdb.io` for any other IATA code.

---

## Mode 2 — Tracked Flight Takeover

When Flights is enabled, a **Track a Flight** card appears on the Control Center **Dashboard**:
- Search by **Flight #** (e.g., `VY1234`, `SK1585`) or **Route** (`Origin` → `Destination` + date).
- Only one flight is tracked at a time; tap **Finish Tracking** to clear it early.

| Flight Status | Display Takeover | Screen Behavior |
| :--- | :---: | :--- |
| **`SCHEDULED`** | No | Normal active screen stays visible until delay or takeoff |
| **`DELAYED`** | Yes | Live clock + date with amber scrolling banner showing new estimated departure |
| **`IN_AIR`** | Yes | Airline badge, blinking red dot + `LIVE` label, route, altitude, speed, ETA, heading, aircraft type, and route progress bar |
| **`LANDED`** | Yes (15 min) | Emerald arrival card with landing time and destination city; auto-clears after 15 minutes |

---

## API Providers, Failover & Cost Control

**Works out of the box with zero API keys:**
- **Primary live ADS-B:** `api.adsb.lol/v2` ↔ automatic failover to `opendata.adsb.fi/api/v2` (with 30-minute backoff if `adsb.lol` returns `HTTP 429`).
- **Optional `adsb.lol` API Key (`adsblol_api_key`):** Sent as `x-api-key` if you have a personal key.
- **Optional FlightAware AeroAPI (`aeroapi_key`):**
  - Unlocks pre-departure **delay banners**, **route search**, and verified live schedules.
  - Optional nearby enrichment fallback (`aeroapi_nearby_enabled`, off by default) triggers **only** for confirmed commercial airliners seen across at least 2 consecutive polls whose free route consensus is missing or split (1-vs-1 tie).
  - Protected by a **daily call cap** (`aeroapi_daily_limit`, `0–60`, default `20`), persisted across reboots in NVS (`mosaicos_fl`), with live daily/monthly estimated cost shown directly in the settings UI.

---

## Airline Logos (`data/logos/*.bin`)

`FlightApp` renders `32×32` little-endian RGB565 binary icons (`2048` bytes each) from LittleFS with a 2-slot RAM cache. Regional subsidiary callsigns automatically map to parent airline logos (e.g., `RYS`/`MAY`/`LDM`/`RUK` → `RYR`, `EJU`/`EZS` → `EZY`, `ANE` → `IBE`, `CLH`/`OCN`/`VLX` → `DLH`, `HOP` → `AFR`, `KLC` → `KLM`, `TVF` → `TRA`). Unknown airlines fall back cleanly to `GENERIC.bin`.

To regenerate the 40 built-in badges (after editing `tools/generate_logos.mjs`):

```bash
node tools/generate_logos.mjs
```

---

## Configuration Schema

Configurable from **Apps → Flights → Show Settings**:

| Key | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `radius_km` | `number` | `15` | Overhead search radius (`2–150 km`) around system Home Location |
| `units` | `select` | `metric` | `metric` (`m`, `km/h`, `km`) or `aviation` (`ft`, `kt`, `nm`) |
| `cycle_interval_s` | `number` | `8` | Seconds per aircraft slide (`4–30 s`) |
| `show_progress_bar` | `boolean` | `true` | Show 2 px origin-to-destination progress bar on bottom row |
| `override_night_mode_tracking` | `boolean` | `false` | Allow active tracked-flight takeover to wake the display during Night Mode |
| `adsblol_api_key` | `password` | `""` | Optional personal `adsb.lol` API key |
| `aeroapi_key` | `password` | `""` | Optional FlightAware AeroAPI key (enables delays & route search) |
| `aeroapi_nearby_enabled` | `boolean` | `false` | Allow gated AeroAPI fallback for unresolved commercial nearby flights |
| `aeroapi_daily_limit` | `number` | `20` | Hard daily cap (`0–60`) for AeroAPI nearby enrichment calls (NVS persisted) |

### REST Endpoints
- `GET /api/flights/search?mode=flight|route&query=...&origin=...&destination=...&date=YYYY-MM-DD`
- `POST /api/flights/track` (`{ flight_number, date }` or `{ flight_data }`)
- `DELETE /api/flights/track` / `POST /api/flights/track/stop`

---

## Data Attributions & Trademark Disclaimer

- **ADS-B Feeds:** `adsb.lol` (**ODbL 1.0**) and `opendata.adsb.fi`.
- **Route & Metadata Services:** `adsb.im`, `api.adsbdb.com`, and `hexdb.io` (non-commercial personal display use).
- **Optional Paid API:** FlightAware AeroAPI (user-supplied API key under the user's own account terms).
- **Airline Badges:** Procedural low-resolution color emblems created solely for informational aircraft identification; all airline names, marks, and ICAO/IATA designators belong to their respective owners.
- Part of **MosaicOS** — see root [LICENSE](../../../LICENSE) and [THIRD_PARTY_NOTICES.md](../../../THIRD_PARTY_NOTICES.md).
