#include "ClockApp.h"
#include "MetWeatherIcons.h"
#include "version.h"
#include "net/TlsLock.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <memory>

namespace {
  constexpr uint32_t WEATHER_POLL_OK_MS  = 20UL * 60UL * 1000UL;
  constexpr uint32_t WEATHER_POLL_ERR_MS = 2UL * 60UL * 1000UL;

  struct ColorOption {
    const char* hex;
    StringKey labelKey;
  };

  constexpr ColorOption PALETTE[6] = {
    {"#38bdf8", StringKey::COLOR_SKY},
    {"#f8fafc", StringKey::COLOR_WHITE},
    {"#fbbf24", StringKey::COLOR_AMBER},
    {"#34d399", StringKey::COLOR_EMERALD},
    {"#f43f5e", StringKey::COLOR_RED},
    {"#a78bfa", StringKey::COLOR_VIOLET}
  };

  bool isAllowedColor(const String& hex, String& normalizedOut) {
    for (const auto& c : PALETTE) {
      if (hex.equalsIgnoreCase(c.hex)) {
        normalizedOut = c.hex;
        return true;
      }
    }
    return false;
  }
}

ClockApp::ClockApp() {
  _mutex = xSemaphoreCreateMutex();
}

void ClockApp::beginWorkerIfNeeded() {
  if (_workerTask == nullptr) {
    BaseType_t ok = pdFAIL;
    if (psramFound()) {
      ok = xTaskCreatePinnedToCoreWithCaps(
        weatherTaskEntry,
        "weather_net",
        12288,
        this,
        1,
        &_workerTask,
        0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
      );
    }
    if (ok != pdPASS) {
      xTaskCreatePinnedToCore(
        weatherTaskEntry,
        "weather_net",
        12288,
        this,
        1,
        &_workerTask,
        0
      );
    }
  }
}

void ClockApp::weatherTaskEntry(void* arg) {
  static_cast<ClockApp*>(arg)->weatherWorkerLoop();
}

void ClockApp::weatherWorkerLoop() {
  // Stagger first poll slightly after boot so initial TLS does not contend with flight_net
  vTaskDelay(pdMS_TO_TICKS(2500));

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500));
    if (!_wifiConnected || !_displayVisible) continue;

    bool showWeather = false;
    bool force = false;
    double lat = 41.3874;
    double lon = 2.1686;
    if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      showWeather = _showWeather;
      force = _forceWeatherRefresh;
      lat = _homeLat;
      lon = _homeLon;
      if (force) _forceWeatherRefresh = false;
      xSemaphoreGive(_mutex);
    }
    if (!showWeather) continue;

    uint32_t nowMs = millis();
    if (!force && _lastWeatherPollMs != 0 && (nowMs - _lastWeatherPollMs) < _nextWeatherIntervalMs) {
      continue;
    }

    _lastWeatherPollMs = nowMs;
    WeatherSnapshot snap;
    bool ok = fetchMetNorway(lat, lon, snap);
    if (!ok) {
      Serial.println("[ClockApp] met.no failed, falling back to Open-Meteo");
      ok = fetchOpenMeteo(lat, lon, snap);
    }
    if (ok) {
      _nextWeatherIntervalMs = WEATHER_POLL_OK_MS;
      if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        _weather = snap;
        xSemaphoreGive(_mutex);
      }
      Serial.printf("[ClockApp] Weather updated (%s): %.1f C, WMO %d, day=%d\n",
                    snap.source.c_str(), snap.tempC, snap.wmoCode, snap.isDay ? 1 : 0);
    } else {
      _nextWeatherIntervalMs = WEATHER_POLL_ERR_MS;
      Serial.println("[ClockApp] Weather fetch failed, retrying in 2 min");
    }
  }
}

void ClockApp::mapMetSymbol(const String& symbol, int& wmoOut, bool& isDayOut) {
  String s = symbol;
  s.trim();
  s.toLowerCase();
  isDayOut = !s.endsWith("_night");

  String base = s;
  if (base.endsWith("_day")) base.remove(base.length() - 4);
  else if (base.endsWith("_night")) base.remove(base.length() - 6);
  else if (base.endsWith("_polartwilight")) base.remove(base.length() - 14);

  if (base == "clearsky") wmoOut = 0;
  else if (base == "fair" || base == "partlycloudy") wmoOut = 1;
  else if (base == "cloudy") wmoOut = 3;
  else if (base == "fog") wmoOut = 45;
  else if (base.indexOf("thunder") >= 0) wmoOut = 95;
  else if (base.indexOf("snow") >= 0 || base.indexOf("sleet") >= 0) wmoOut = 71;
  else if (base == "lightrain" || base == "lightrainshowers") wmoOut = 51;
  else if (base.indexOf("rain") >= 0) wmoOut = 61;
  else wmoOut = 3;
}

bool ClockApp::fetchMetNorway(double lat, double lon, WeatherSnapshot& out) {
  auto setErr = [this](const String& e) {
    if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      _lastMetErr = e;
      xSemaphoreGive(_mutex);
    }
  };

  TlsLock::Guard tlsGuard(25000);
  if (!tlsGuard.locked()) {
    setErr("tls_lock_timeout");
    return false;
  }

  String url = "https://api.met.no/weatherapi/locationforecast/2.0/compact?lat=" +
               String(lat, 4) + "&lon=" + String(lon, 4);

  std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
  if (!client) {
    setErr("client_alloc");
    return false;
  }
  client->setInsecure();
  client->setTimeout(8000);

  HTTPClient http;
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(7000);
  if (!http.begin(*client, url)) {
    setErr("http_begin");
    return false;
  }
  http.setUserAgent(MOSAICOS_USER_AGENT);

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[ClockApp] met.no HTTP %d\n", code);
    setErr("http:" + String(code));
    http.end();
    return false;
  }

  // Stream-read the first ~2 KB directly (Stream::readBytes triggers mbedtls_ssl_read)
  WiFiClient* stream = http.getStreamPtr();
  char buf[2049];
  size_t total = 0;
  uint32_t startMs = millis();
  while (total < 1536 && (millis() - startMs) < 5000) {
    size_t toRead = min<size_t>(512, 2048 - total);
    size_t n = stream->readBytes(reinterpret_cast<uint8_t*>(buf + total), toRead);
    if (n == 0) break;
    total += n;
  }
  http.end();
  buf[total] = '\0';

  if (total < 200) {
    setErr("len:" + String(total));
    return false;
  }
  String prefix(buf);

  int tsIdx = prefix.indexOf("\"timeseries\"");
  if (tsIdx < 0) {
    setErr("no_ts");
    return false;
  }

  int tempKeyIdx = prefix.indexOf("\"air_temperature\"", tsIdx);
  if (tempKeyIdx < 0) {
    setErr("no_temp");
    return false;
  }
  int colonIdx = prefix.indexOf(':', tempKeyIdx);
  if (colonIdx < 0) {
    setErr("no_temp_colon");
    return false;
  }
  const char* numStart = buf + colonIdx + 1;
  while (*numStart == ' ' || *numStart == '\t') numStart++;
  char* numEnd = nullptr;
  float tempVal = strtof(numStart, &numEnd);
  if (numEnd == numStart || !isfinite(tempVal)) {
    setErr("bad_temp");
    return false;
  }

  // Prefer next_1_hours symbol_code, fallback to next_6_hours, then next_12_hours
  String symCode;
  const char* horizons[3] = {"\"next_1_hours\"", "\"next_6_hours\"", "\"next_12_hours\""};
  for (const char* hKey : horizons) {
    int hIdx = prefix.indexOf(hKey, tempKeyIdx);
    if (hIdx < 0) continue;
    int sIdx = prefix.indexOf("\"symbol_code\"", hIdx);
    if (sIdx < 0) continue;
    int q1 = prefix.indexOf('"', sIdx + 13);
    if (q1 < 0) continue;
    int q2 = prefix.indexOf('"', q1 + 1);
    if (q2 > q1 + 1) {
      symCode = prefix.substring(q1 + 1, q2);
      break;
    }
  }

  int wmo = 1;
  bool isDay = true;
  if (!symCode.isEmpty()) {
    mapMetSymbol(symCode, wmo, isDay);
  }

  out.valid = true;
  out.tempC = tempVal;
  out.wmoCode = wmo;
  out.isDay = isDay;
  out.source = "met.no";
  setErr("");
  return true;
}

bool ClockApp::fetchOpenMeteo(double lat, double lon, WeatherSnapshot& out) {
  String url = "http://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
               "&longitude=" + String(lon, 4) +
               "&current=temperature_2m,weather_code,is_day&timezone=auto";

  WiFiClient client;
  client.setTimeout(7);

  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(6000);
  if (!http.begin(client, url)) {
    return false;
  }
  http.setUserAgent(MOSAICOS_USER_AGENT);

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[ClockApp] Open-Meteo HTTP %d\n", code);
    http.end();
    return false;
  }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    return false;
  }
  JsonObjectConst cur = doc["current"].as<JsonObjectConst>();
  if (cur.isNull() || cur["temperature_2m"].isNull()) {
    return false;
  }

  out.valid = true;
  out.tempC = cur["temperature_2m"].as<float>();
  out.wmoCode = cur["weather_code"] | 0;
  out.isDay = (cur["is_day"] | 1) != 0;
  out.source = "open-meteo";
  return true;
}

const char* ClockApp::wmoLabel(int code, Language lang) {
  bool ca = (lang == Language::CA);
  if (code == 0) return ca ? "Serè" : "Clear";
  if (code == 1 || code == 2) return ca ? "Núvols" : "Cloudy";
  if (code == 3) return ca ? "Ennuvolat" : "Overcast";
  if (code == 45 || code == 48) return ca ? "Boira" : "Fog";
  if (code >= 51 && code <= 57) return ca ? "Plugim" : "Drizzle";
  if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return ca ? "Pluja" : "Rain";
  if ((code >= 71 && code <= 77) || (code >= 85 && code <= 86)) return ca ? "Neu" : "Snow";
  if (code >= 95 && code <= 99) return ca ? "Tempesta" : "Storm";
  return ca ? "Núvols" : "Cloudy";
}

void ClockApp::drawWeatherIcon(DisplayEngine& display, int16_t x, int16_t y, int code, bool isDay, bool dimmed) {
  const uint16_t* bmp = MET_ICON_CLOUDY;
  if (code == 0) {
    bmp = isDay ? MET_ICON_CLEARSKY_DAY : MET_ICON_CLEARSKY_NIGHT;
  } else if (code == 1 || code == 2) {
    bmp = isDay ? MET_ICON_PARTLYCLOUDY_DAY : MET_ICON_PARTLYCLOUDY_NIGHT;
  } else if (code == 3) {
    bmp = MET_ICON_CLOUDY;
  } else if (code == 45 || code == 48) {
    bmp = MET_ICON_FOG;
  } else if (code >= 51 && code <= 57) {
    bmp = MET_ICON_LIGHTRAIN;
  } else if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) {
    bmp = MET_ICON_RAIN;
  } else if ((code >= 71 && code <= 77) || (code >= 85 && code <= 86)) {
    bmp = MET_ICON_SNOW;
  } else if (code >= 95 && code <= 99) {
    bmp = MET_ICON_RAINANDTHUNDER;
  }

  for (int16_t row = 0; row < MET_WEATHER_ICON_SIZE; row++) {
    for (int16_t col = 0; col < MET_WEATHER_ICON_SIZE; col++) {
      uint16_t px = bmp[row * MET_WEATHER_ICON_SIZE + col];
      if (px == 0) continue;
      if (dimmed) {
        uint8_t r = ((px >> 8) & 0xF8);
        uint8_t g = ((px >> 3) & 0xFC);
        uint8_t b = ((px << 3) & 0xF8);
        r = static_cast<uint8_t>((r * 55) / 100);
        g = static_cast<uint8_t>((g * 55) / 100);
        b = static_cast<uint8_t>((b * 55) / 100);
        px = DisplayEngine::color565(r, g, b);
      }
      display.drawPixel(x + col, y + row, px);
    }
  }
}

void ClockApp::update(uint32_t nowMs, const AppContext& ctx) {
  (void)nowMs;
  _wifiConnected = ctx.wifiConnected;
  _displayVisible = ctx.system.displayPower && !(ctx.isDimmedNightMode && ctx.system.nightBehavior == NightBehavior::OFF);

  bool startWorker = false;
  if (_mutex && xSemaphoreTake(_mutex, 0) == pdTRUE) {
    if (fabs(_homeLat - ctx.system.homeLat) > 0.00005 ||
        fabs(_homeLon - ctx.system.homeLon) > 0.00005) {
      _homeLat = ctx.system.homeLat;
      _homeLon = ctx.system.homeLon;
      _forceWeatherRefresh = true;
    }
    startWorker = _showWeather && _wifiConnected;
    xSemaphoreGive(_mutex);
  }
  if (startWorker) {
    beginWorkerIfNeeded();
  }
}

void ClockApp::render(DisplayEngine& display, const AppContext& ctx) {
  WeatherSnapshot weatherCopy;
  bool showWeather = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(5)) == pdTRUE) {
    weatherCopy = _weather;
    showWeather = _showWeather;
    xSemaphoreGive(_mutex);
  }
  bool drawWeather = showWeather && weatherCopy.valid;

  uint16_t accent = ctx.isDimmedNightMode
    ? DisplayEngine::color565(148, 163, 184)
    : DisplayEngine::colorFromHex(_accentColor);
  uint16_t digitColor = ctx.isDimmedNightMode
    ? DisplayEngine::color565(203, 213, 225)
    : DisplayEngine::color565(255, 255, 255);
  uint16_t weatherTextColor = ctx.isDimmedNightMode
    ? DisplayEngine::color565(148, 163, 184)
    : DisplayEngine::color565(226, 232, 240);

  char hm[8] = "--:--";
  const char* ampm = "";
  if (ctx.time.valid) {
    int hh = ctx.time.hour;
    if (!_use24h) {
      ampm = (hh >= 12) ? "PM" : "AM";
      hh = hh % 12;
      if (hh == 0) hh = 12;
    }
    snprintf(hm, sizeof(hm), "%02d:%02d", hh, ctx.time.minute);
  }

  if (drawWeather) {
    // 2/3 - 1/3 split layout: Time & Date on left (x=0..85), divider at x=87, Weather icon & temp on right (x=88..127)
    int16_t baselineY = _showDate ? 35 : 43;
    if (_showSeconds && ctx.time.valid) {
      int16_t centerX = (*ampm != '\0') ? 33 : 34;
      display.drawTextClock(centerX, baselineY, hm, digitColor, 1);
      char secBuf[6];
      snprintf(secBuf, sizeof(secBuf), ":%02d", ctx.time.second);
      display.drawTextSmall(centerX + 33, baselineY, secBuf, accent, 0);
      if (*ampm != '\0') {
        display.drawTextSmall(centerX + 34, baselineY - 12, ampm, DisplayEngine::color565(148, 163, 184), 0);
      }
    } else {
      int16_t centerX = (*ampm != '\0') ? 37 : 43;
      display.drawTextClock(centerX, baselineY, hm, digitColor, 1);
      if (*ampm != '\0') {
        display.drawTextSmall(71, baselineY, ampm, accent, 0);
      }
    }

    if (_showDate) {
      const String& dateStr = (ctx.lang == Language::CA) ? ctx.time.dateCa : ctx.time.dateEn;
      display.drawTextSmall(43, 51, dateStr.c_str(), accent, 1);
    }

    uint16_t divCol = ctx.isDimmedNightMode
      ? DisplayEngine::color565(22, 30, 44)
      : DisplayEngine::color565(30, 41, 59);
    display.fillRect(87, 10, 1, 44, divCol);

    drawWeatherIcon(display, 98, 12, weatherCopy.wmoCode, weatherCopy.isDay, ctx.isDimmedNightMode);
    char tempBuf[16];
    int tempRounded = static_cast<int>(lroundf(weatherCopy.tempC));
    snprintf(tempBuf, sizeof(tempBuf), "%d°C", tempRounded);
    display.drawTextSmall(108, 51, tempBuf, digitColor, 1);
    return;
  }

  int16_t baselineY = _showDate ? 35 : 43;

  if (_showSeconds && ctx.time.valid) {
    int16_t centerX = (*ampm != '\0') ? 45 : 51;
    display.drawTextClock(centerX, baselineY, hm, digitColor, 1);
    char secBuf[6];
    snprintf(secBuf, sizeof(secBuf), ":%02d", ctx.time.second);
    display.drawTextSmall(centerX + 43, baselineY, secBuf, accent, 0);
    if (*ampm != '\0') {
      display.drawTextSmall(centerX + 44, baselineY - 12, ampm, DisplayEngine::color565(148, 163, 184), 0);
    }
  } else {
    int16_t centerX = (*ampm != '\0') ? 54 : 64;
    display.drawTextClock(centerX, baselineY, hm, digitColor, 1);
    if (*ampm != '\0') {
      display.drawTextSmall(106, baselineY, ampm, accent, 0);
    }
  }

  if (_showDate) {
    const String& dateStr = (ctx.lang == Language::CA) ? ctx.time.dateCa : ctx.time.dateEn;
    display.drawTextSmall(64, 53, dateStr.c_str(), accent, 1);
  }
  (void)weatherTextColor;
}

bool ClockApp::writeWeatherJson(JsonObject& out) const {
  bool ok = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    if (_showWeather && _weather.valid) {
      out["temp_c"] = roundf(_weather.tempC * 10.0f) / 10.0f;
      out["wmo_code"] = _weather.wmoCode;
      out["is_day"] = _weather.isDay;
      out["source"] = _weather.source;
      if (_weather.source != "met.no" && !_lastMetErr.isEmpty()) {
        out["met_err"] = _lastMetErr;
      }
      ok = true;
    }
    xSemaphoreGive(_mutex);
  }
  return ok;
}

void ClockApp::writeConfigSchema(JsonArray& fields) const {
  auto addBool = [&](const char* key, bool defVal, StringKey labelKey) {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = key;
    f["type"] = "boolean";
    f["default"] = defVal;
    JsonObject lbl = f["label"].to<JsonObject>();
    lbl["en"] = I18n::get(Language::EN, labelKey);
    lbl["ca"] = I18n::get(Language::CA, labelKey);
  };

  addBool("use_24h", true, StringKey::CFG_24H);
  addBool("show_seconds", false, StringKey::CFG_SECONDS);
  addBool("show_date", true, StringKey::CFG_DATE);
  addBool("show_weather", true, StringKey::CFG_SHOW_WEATHER);

  JsonObject colorF = fields.add<JsonObject>();
  colorF["key"] = "accent_color";
  colorF["type"] = "color";
  colorF["default"] = "#38bdf8";
  JsonObject cLbl = colorF["label"].to<JsonObject>();
  cLbl["en"] = I18n::get(Language::EN, StringKey::CFG_ACCENT_COLOR);
  cLbl["ca"] = I18n::get(Language::CA, StringKey::CFG_ACCENT_COLOR);
  JsonArray opts = colorF["options"].to<JsonArray>();
  for (const auto& c : PALETTE) {
    JsonObject o = opts.add<JsonObject>();
    o["value"] = c.hex;
    JsonObject oLbl = o["label"].to<JsonObject>();
    oLbl["en"] = I18n::get(Language::EN, c.labelKey);
    oLbl["ca"] = I18n::get(Language::CA, c.labelKey);
  }

  addBool("override_night_mode", false, StringKey::CFG_OVERRIDE_NIGHT);
}

void ClockApp::writeConfig(JsonObject& out) const {
  out["use_24h"] = _use24h;
  out["show_seconds"] = _showSeconds;
  out["show_date"] = _showDate;
  out["show_weather"] = _showWeather;
  out["accent_color"] = _accentColor;
  out["override_night_mode"] = _overrideNightMode;
}

bool ClockApp::applyConfig(JsonObjectConst in) {
  if (in["use_24h"].is<bool>()) _use24h = in["use_24h"].as<bool>();
  if (in["show_seconds"].is<bool>()) _showSeconds = in["show_seconds"].as<bool>();
  if (in["show_date"].is<bool>()) _showDate = in["show_date"].as<bool>();
  if (in["show_weather"].is<bool>()) {
    bool nextShow = in["show_weather"].as<bool>();
    if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      if (nextShow && !_showWeather) _forceWeatherRefresh = true;
      _showWeather = nextShow;
      xSemaphoreGive(_mutex);
    } else {
      _showWeather = nextShow;
    }
  }
  if (in["override_night_mode"].is<bool>()) _overrideNightMode = in["override_night_mode"].as<bool>();

  if (in["accent_color"].is<const char*>()) {
    String candidate = in["accent_color"].as<const char*>();
    String normalized;
    if (!isAllowedColor(candidate, normalized)) {
      return false;
    }
    _accentColor = normalized;
  }
  return true;
}
