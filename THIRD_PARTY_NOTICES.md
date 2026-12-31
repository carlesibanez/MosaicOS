# Third-Party Notices & License Compliance

**MosaicOS** — Copyright (c) 2026 Carles Ibanez  
Licensed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE).

MosaicOS is licensed under GNU AGPL-3.0 primarily because it statically links `ElegantOTA` (AGPL-3.0) and serves a network web interface, as well as linking `AsyncTCP` and `ESPAsyncWebServer` (LGPL-3.0). All other bundled firmware libraries and visual assets are upstream-compatible permissive open-source licenses.

This file reproduces the copyright notices, disclaimers, and data attributions required for source and compiled binary redistribution (`firmware.bin`, `littlefs.bin`, `factory.bin`).

---

## 1. Firmware Frameworks & Libraries

### Arduino Core for ESP32 / ESP-IDF (`pioarduino/platform-espressif32`)
- **Source:** https://github.com/pioarduino/platform-espressif32
- **License:** Apache License 2.0 (Copyright Espressif Systems (Shanghai) CO LTD)

### ElegantOTA (`ayushsharma82/ElegantOTA`)
- **Source:** https://github.com/ayushsharma82/ElegantOTA
- **License:** GNU Affero General Public License v3.0 (AGPL-3.0) — see [LICENSE](LICENSE).

### AsyncTCP & ESPAsyncWebServer (`ESP32Async`)
- **Sources:**
  - https://github.com/ESP32Async/AsyncTCP
  - https://github.com/ESP32Async/ESPAsyncWebServer
- **License:** GNU Lesser General Public License v3.0 (LGPL-3.0)

### ESP32 HUB75 LED MATRIX PANEL DMA Display (`mrfaptastic`)
- **License:** MIT License
- **Copyright:** Copyright (c) 2018-2032 Faptastic

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### Adafruit GFX Library
- **License:** Software License Agreement (BSD License)
- **Copyright:** Copyright (c) 2012 Adafruit Industries. All rights reserved.

> Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
>
> - Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
> - Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

### Adafruit BusIO
- **License:** The MIT License (MIT)
- **Copyright:** Copyright (c) 2017 Adafruit Industries

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### U8g2_for_Adafruit_GFX (`olikraus`)
- **License:** BSD 2-Clause License (code) + X11 / Logisoso font notices
- **Copyright:** Copyright (c) 2018, olikraus. All rights reserved.

> Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
>
> - Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
> - Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

**X11 Fonts (COUR, HELV, NCEN, TIM, SYMB) notice included with `U8g2_for_Adafruit_GFX`:**

> Copyright 1984-1989, 1994 Adobe Systems Incorporated.
> Copyright 1988, 1994 Digital Equipment Corporation.
>
> Adobe is a trademark of Adobe Systems Incorporated which may be registered in certain jurisdictions. Permission to use these trademarks is hereby granted only in association with the images described in this file.
>
> Permission to use, copy, modify, distribute and sell this software and its documentation for any purpose and without fee is hereby granted, provided that the above copyright notices appear in all copies and that both those copyright notices and this permission notice appear in supporting documentation, and that the names of Adobe Systems and Digital Equipment Corporation not be used in advertising or publicity pertaining to distribution of the software without specific, written prior permission. Adobe Systems and Digital Equipment Corporation make no representations about the suitability of this software for any purpose. It is provided "as is" without express or implied warranty.

**Font usage note:** MosaicOS renders with `u8g2_font_6x10_tf` and `u8g2_font_logisoso22_tn` from `U8g2_for_Adafruit_GFX` (Logisoso font family, included via U8g2).

### QRCode (`ricmoo/QRCode`)
- **License:** The MIT License (MIT)
- **Copyright:** Copyright (c) 2017 Richard Moore

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### ArduinoJson (`bblanchon/ArduinoJson`)
- **Source:** https://github.com/bblanchon/ArduinoJson
- **License:** The MIT License (MIT)
- **Copyright:** Copyright (c) 2014-2026, Benoit BLANCHON

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

---

## 2. Embedded Visual Assets

### MET Norway Weather Icons (`src/apps/clock/MetWeatherIcons.h`)
- **Source:** https://github.com/metno/weathericons (rasterized to 20×20 RGB565 via `tools/generate_weather_icons.ps1`)
- **License:** MIT License (MET Norway)

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### Procedural 32×32 Airline Badges (`data/logos/*.bin`)
- **Generated by:** `tools/generate_logos.mjs`
- Low-resolution geometric color badges created procedurally in code solely for informational identification of live aircraft on a personal 128×64 LED matrix display.
- **Trademark Disclaimer:** All airline names, IATA/ICAO designators, color schemes, and trademarks referenced by these badges belong to their respective owners. MosaicOS is an independent open-source project and is not affiliated with, endorsed by, or sponsored by any airline.

---

## 3. External Data APIs & Attribution Compliance

| Service | Endpoint | License / Terms | Usage in MosaicOS |
| :--- | :--- | :--- | :--- |
| **MET Norway (Locationforecast 2.0)** | `api.met.no` | **CC BY 4.0** / **NLOD 2.0** (Meteorologisk institutt) | Primary weather provider; sends identifying `User-Agent` with repo URL and rounds coordinates to 4 decimals |
| **Open-Meteo** | `api.open-meteo.com` | **CC BY 4.0** (non-commercial personal use) | Automatic weather fallback if MET Norway is unavailable |
| **OpenStreetMap** | `tile.openstreetmap.org` | **ODbL 1.0** — © OpenStreetMap contributors (https://www.openstreetmap.org/copyright) | Interactive home location & flight radar radius picker in the web Control Center |
| **adsb.lol** | `api.adsb.lol` | **ODbL 1.0** | Primary free live ADS-B aircraft feed (optional user API key supported) |
| **adsb.fi** | `opendata.adsb.fi` | Open community ADS-B data | Automatic failover live ADS-B aircraft feed |
| **adsb.im** | `adsb.im` | Open community route lookup (non-commercial personal use) | Batch callsign-to-route enrichment |
| **ADSBDB** | `api.adsbdb.com` | Open community aviation database | Route and airline name lookup |
| **hexdb.io** | `hexdb.io` | Open community aviation database | Aircraft metadata, IATA route, and airport coordinate lookup |
| **FlightAware AeroAPI** | `aeroapi.flightaware.com` | Commercial API (user's own FlightAware terms) | Optional user-supplied personal API key; disabled by default |
