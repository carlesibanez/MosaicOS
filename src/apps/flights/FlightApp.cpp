#include "FlightApp.h"
#include "version.h"
#include "net/TlsLock.h"
#include <HTTPClient.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <algorithm>
#include <memory>
#include <tuple>

namespace {
  constexpr uint32_t LANDED_DISPLAY_MS = 15UL * 60UL * 1000UL;
  constexpr uint32_t NEARBY_POLL_INTERVAL_MS = 15000UL;
  constexpr uint32_t NEARBY_EMPTY_POLL_INTERVAL_MS = 30000UL;
  constexpr uint32_t ADSBIM_BATCH_INTERVAL_MS = 35000UL;
  constexpr uint32_t ADSBIM_CACHE_TTL_MS = 30UL * 60UL * 1000UL;
  constexpr size_t ADSBIM_CACHE_MAX = 48;
  constexpr size_t ROUTE_CACHE_MAX = 48;
  constexpr uint32_t AERO_CACHE_TTL_MS = 60UL * 60UL * 1000UL;
  constexpr uint32_t AERO_BACKOFF_MS = 30UL * 60UL * 1000UL;
  constexpr uint32_t ADSBLOL_BACKOFF_MS = 30UL * 60UL * 1000UL;
  constexpr size_t AIRPORT_CACHE_MAX = 32;
  constexpr size_t AIRLINE_CACHE_MAX = 24;
  constexpr const char* NVS_FLIGHTS_NS = "mosaicos_fl";

  uint32_t currentLocalDateInt() {
    time_t now = time(nullptr);
    if (now < 1700000000) return 0; // NTP not synced yet
    struct tm t{};
    localtime_r(&now, &t);
    return static_cast<uint32_t>((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
  }

  String urlEncode(const String& s) {
    String out;
    out.reserve(s.length() * 3);
    const char* hex = "0123456789ABCDEF";
    for (size_t i = 0; i < s.length(); i++) {
      uint8_t c = static_cast<uint8_t>(s[i]);
      if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
        out += static_cast<char>(c);
      } else {
        out += '%';
        out += hex[(c >> 4) & 0xF];
        out += hex[c & 0xF];
      }
    }
    return out;
  }

  String cleanAirportCityName(String name) {
    name.trim();
    const char* suffixes[] = {" International Airport", " international airport", " Airport", " airport"};
    for (const char* sfx : suffixes) {
      int idx = name.lastIndexOf(sfx);
      if (idx > 0 && static_cast<size_t>(idx) + strlen(sfx) == name.length()) {
        name = name.substring(0, idx);
        break;
      }
    }
    name.trim();
    return name;
  }

  String statusToString(TrackedStatus s) {
    switch (s) {
      case TrackedStatus::SCHEDULED: return "scheduled";
      case TrackedStatus::DELAYED:   return "delayed";
      case TrackedStatus::IN_AIR:    return "in_air";
      case TrackedStatus::LANDED:    return "landed";
    }
    return "scheduled";
  }

  TrackedStatus statusFromString(const String& s) {
    if (s == "delayed") return TrackedStatus::DELAYED;
    if (s == "in_air") return TrackedStatus::IN_AIR;
    if (s == "landed") return TrackedStatus::LANDED;
    return TrackedStatus::SCHEDULED;
  }
}

FlightApp::FlightApp() {
  _mutex = xSemaphoreCreateMutex();
  _cmdMutex = xSemaphoreCreateMutex();
  _cmdReqSem = xSemaphoreCreateBinary();
  _cmdDoneSem = xSemaphoreCreateBinary();
}

void FlightApp::beginWorkerIfNeeded() {
  if (_workerTask == nullptr) {
    xTaskCreatePinnedToCore(
      workerTaskEntry,
      "flight_net",
      12288,
      this,
      1,
      &_workerTask,
      0
    );
  }
}

void FlightApp::workerTaskEntry(void* arg) {
  static_cast<FlightApp*>(arg)->workerLoop();
}

void FlightApp::onEnable() {
  ensureAeroDailyBudgetLoaded();
  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _enabled = true;
    _forceNearbyRefresh = true;
    xSemaphoreGive(_mutex);
  }
  beginWorkerIfNeeded();
}

void FlightApp::onDisable() {
  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _enabled = false;
    _isActiveScreen = false;
    _tracked = TrackedFlight{};
    _nearby.clear();
    _pendingNearby.clear();
    _hasPendingNearby = false;
    _nearbyIndex = 0;
    _nearbySlideStartMs = 0;
    _cycleEndPollRequested = false;
    xSemaphoreGive(_mutex);
  }
}

void FlightApp::onEnter() {
  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _isActiveScreen = true;
    _forceNearbyRefresh = true;
    if (_hasPendingNearby) {
      _nearby = std::move(_pendingNearby);
      _hasPendingNearby = false;
    }
    _nearbyIndex = 0;
    _nearbySlideStartMs = millis();
    xSemaphoreGive(_mutex);
  }
  beginWorkerIfNeeded();
}

void FlightApp::onExit() {
  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _isActiveScreen = false;
    xSemaphoreGive(_mutex);
  }
}

void FlightApp::update(uint32_t nowMs, const AppContext& ctx) {
  _wifiConnected = ctx.wifiConnected;
  _displayVisible = ctx.system.displayPower && !(ctx.isDimmedNightMode && ctx.system.nightBehavior == NightBehavior::OFF);
  if (xSemaphoreTake(_mutex, 0) == pdTRUE) {
    if (fabs(_cfg.homeLat - ctx.system.homeLat) > 0.00005 ||
        fabs(_cfg.homeLon - ctx.system.homeLon) > 0.00005) {
      _cfg.homeLat = ctx.system.homeLat;
      _cfg.homeLon = ctx.system.homeLon;
      _forceNearbyRefresh = true;
    }
    if (_tracked.active && _tracked.status == TrackedStatus::LANDED) {
      if (_tracked.landedAtMs == 0) {
        _tracked.landedAtMs = nowMs;
      } else if ((nowMs - _tracked.landedAtMs) >= LANDED_DISPLAY_MS) {
        _tracked = TrackedFlight{};
      }
    }
    xSemaphoreGive(_mutex);
  }
}

bool FlightApp::wantsDisplayTakeover(uint32_t nowMs) const {
  bool takeover = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    if (_enabled && _tracked.active) {
      if (_tracked.status == TrackedStatus::DELAYED || _tracked.status == TrackedStatus::IN_AIR) {
        takeover = true;
      } else if (_tracked.status == TrackedStatus::LANDED) {
        if (_tracked.landedAtMs == 0 || (nowMs - _tracked.landedAtMs) < LANDED_DISPLAY_MS) {
          takeover = true;
        }
      }
    }
    xSemaphoreGive(_mutex);
  }
  return takeover;
}

bool FlightApp::takeoverInhibitsNightMode(uint32_t nowMs) const {
  if (!wantsDisplayTakeover(nowMs)) return false;
  bool inh = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    inh = _cfg.overrideNightModeTracking;
    xSemaphoreGive(_mutex);
  }
  return inh;
}

bool FlightApp::hasTrackedFlight(uint32_t nowMs) const {
  bool has = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    has = _enabled && _tracked.active;
    if (has && _tracked.status == TrackedStatus::LANDED &&
        _tracked.landedAtMs > 0 && (nowMs - _tracked.landedAtMs) >= LANDED_DISPLAY_MS) {
      has = false;
    }
    xSemaphoreGive(_mutex);
  }
  return has;
}

bool FlightApp::isAeroApiConfigured() const {
  bool configured = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    configured = !_cfg.aeroApiKey.isEmpty();
    xSemaphoreGive(_mutex);
  }
  return configured;
}

String FlightApp::unitsString() const {
  bool aviation = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    aviation = _cfg.useAviationUnits;
    xSemaphoreGive(_mutex);
  }
  return aviation ? "aviation" : "metric";
}

void FlightApp::writeConfigSchema(JsonArray& fields) const {
  auto addLoc = [](JsonObject& obj, const char* prop, StringKey key) {
    JsonObject lbl = obj[prop].to<JsonObject>();
    lbl["en"] = I18n::get(Language::EN, key);
    lbl["ca"] = I18n::get(Language::CA, key);
  };
  auto addLabel = [&addLoc](JsonObject& obj, StringKey key) {
    addLoc(obj, "label", key);
  };

  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "radius_km";
    f["type"] = "number";
    f["min"] = 2;
    f["max"] = 150;
    f["default"] = 15;
    addLabel(f, StringKey::CFG_SEARCH_RADIUS);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "units";
    f["type"] = "select";
    f["default"] = "metric";
    addLabel(f, StringKey::CFG_UNITS);
    JsonArray opts = f["options"].to<JsonArray>();
    JsonObject m = opts.add<JsonObject>();
    m["value"] = "metric";
    JsonObject mLbl = m["label"].to<JsonObject>();
    mLbl["en"] = I18n::get(Language::EN, StringKey::UNITS_METRIC);
    mLbl["ca"] = I18n::get(Language::CA, StringKey::UNITS_METRIC);
    JsonObject a = opts.add<JsonObject>();
    a["value"] = "aviation";
    JsonObject aLbl = a["label"].to<JsonObject>();
    aLbl["en"] = I18n::get(Language::EN, StringKey::UNITS_AVIATION);
    aLbl["ca"] = I18n::get(Language::CA, StringKey::UNITS_AVIATION);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "cycle_interval_s";
    f["type"] = "number";
    f["min"] = 4;
    f["max"] = 30;
    f["default"] = 8;
    addLabel(f, StringKey::CFG_CYCLE_INTERVAL);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "show_progress_bar";
    f["type"] = "boolean";
    f["default"] = true;
    addLabel(f, StringKey::CFG_PROGRESS_BAR);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "override_night_mode_tracking";
    f["type"] = "boolean";
    f["default"] = false;
    addLabel(f, StringKey::CFG_OVERRIDE_NIGHT_TRACK);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "adsblol_api_key";
    f["type"] = "password";
    f["default"] = "";
    addLoc(f, "section", StringKey::CFG_SECTION_APIS);
    addLabel(f, StringKey::CFG_ADSBLOL_KEY);
    addLoc(f, "hint", StringKey::CFG_HINT_ADSBLOL);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "aeroapi_key";
    f["type"] = "password";
    f["default"] = "";
    addLabel(f, StringKey::CFG_AEROAPI_KEY);
    addLoc(f, "hint", StringKey::CFG_HINT_AEROAPI);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "aeroapi_nearby_enabled";
    f["type"] = "boolean";
    f["default"] = false;
    addLabel(f, StringKey::CFG_AEROAPI_NEARBY);
    addLoc(f, "hint", StringKey::CFG_HINT_AERO_NEARBY);
  }
  {
    JsonObject f = fields.add<JsonObject>();
    f["key"] = "aeroapi_daily_limit";
    f["type"] = "number";
    f["min"] = 0;
    f["max"] = 60;
    f["default"] = 20;
    f["depends_on"] = "aeroapi_nearby_enabled";
    addLabel(f, StringKey::CFG_AEROAPI_DAILY_LIMIT);
    addLoc(f, "hint", StringKey::CFG_HINT_AERO_LIMIT);
  }
}

void FlightApp::writeConfig(JsonObject& out) const {
  FlightAppConfig cfgCopy;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    cfgCopy = _cfg;
    xSemaphoreGive(_mutex);
  }
  out["home_lat"] = cfgCopy.homeLat;
  out["home_lon"] = cfgCopy.homeLon;
  out["radius_km"] = cfgCopy.radiusKm;
  out["units"] = cfgCopy.useAviationUnits ? "aviation" : "metric";
  out["cycle_interval_s"] = cfgCopy.cycleIntervalS;
  out["show_progress_bar"] = cfgCopy.showProgressBar;
  out["override_night_mode_tracking"] = cfgCopy.overrideNightModeTracking;
  out["aeroapi_key"] = cfgCopy.aeroApiKey;
  out["adsblol_api_key"] = cfgCopy.adsbLolApiKey;
  out["aeroapi_nearby_enabled"] = cfgCopy.aeroApiNearbyEnabled;
  out["aeroapi_daily_limit"] = cfgCopy.aeroApiDailyLimit;
  out["aeroapi_daily_used"] = getAeroDailyUsed();
}

bool FlightApp::applyConfig(JsonObjectConst in) {
  if (in["units"].is<const char*>()) {
    String u = in["units"].as<const char*>();
    if (!u.equalsIgnoreCase("metric") && !u.equalsIgnoreCase("aviation")) {
      return false;
    }
  }

  if (_mutex && xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    if (!in["home_lat"].isNull()) {
      double lat = in["home_lat"].as<double>();
      if (isfinite(lat)) _cfg.homeLat = constrain(lat, -90.0, 90.0);
    }
    if (!in["home_lon"].isNull()) {
      double lon = in["home_lon"].as<double>();
      if (isfinite(lon)) _cfg.homeLon = constrain(lon, -180.0, 180.0);
    }
    if (!in["radius_km"].isNull()) {
      long r = lround(in["radius_km"].as<double>());
      _cfg.radiusKm = static_cast<uint16_t>(constrain(r, 2L, 150L));
    }
    if (in["units"].is<const char*>()) {
      _cfg.useAviationUnits = String(in["units"].as<const char*>()).equalsIgnoreCase("aviation");
    }
    if (!in["cycle_interval_s"].isNull()) {
      long c = in["cycle_interval_s"].as<long>();
      _cfg.cycleIntervalS = static_cast<uint8_t>(constrain(c, 4L, 30L));
    }
    if (in["show_progress_bar"].is<bool>()) {
      _cfg.showProgressBar = in["show_progress_bar"].as<bool>();
    }
    if (in["override_night_mode_tracking"].is<bool>()) {
      _cfg.overrideNightModeTracking = in["override_night_mode_tracking"].as<bool>();
    }
    if (in["aeroapi_key"].is<const char*>()) {
      String newKey = in["aeroapi_key"].as<const char*>();
      newKey.trim();
      if (newKey != _cfg.aeroApiKey) {
        _cfg.aeroApiKey = newKey;
        _clearRouteCache = true;
      }
    }
    if (in["adsblol_api_key"].is<const char*>()) {
      String newLolKey = in["adsblol_api_key"].as<const char*>();
      newLolKey.trim();
      if (newLolKey != _cfg.adsbLolApiKey) {
        _cfg.adsbLolApiKey = newLolKey;
        _adsbLolBackoffUntilMs = 0;
      }
    }
    if (in["aeroapi_nearby_enabled"].is<bool>()) {
      bool en = in["aeroapi_nearby_enabled"].as<bool>();
      if (en != _cfg.aeroApiNearbyEnabled) {
        _cfg.aeroApiNearbyEnabled = en;
        _clearRouteCache = true;
      }
    }
    if (!in["aeroapi_daily_limit"].isNull()) {
      long lim = lround(in["aeroapi_daily_limit"].as<double>());
      _cfg.aeroApiDailyLimit = static_cast<uint16_t>(constrain(lim, 0L, 60L));
    }
    _forceNearbyRefresh = true;
    xSemaphoreGive(_mutex);
  }
  return true;
}

bool FlightApp::writeTrackedFlightJson(JsonObject& out, uint32_t nowMs) const {
  TrackedFlight tf;
  bool valid = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
    if (_enabled && _tracked.active) {
      if (_tracked.status != TrackedStatus::LANDED ||
          _tracked.landedAtMs == 0 ||
          (nowMs - _tracked.landedAtMs) < LANDED_DISPLAY_MS) {
        tf = _tracked;
        valid = true;
      }
    }
    xSemaphoreGive(_mutex);
  }
  if (!valid) return false;

  out["flight"] = tf.flight;
  out["callsign"] = tf.callsign;
  out["airline_icao"] = tf.airlineIcao;
  out["airline_name"] = tf.airlineName;
  out["aircraft_type"] = tf.aircraftType;
  out["registration"] = tf.registration;
  out["origin_iata"] = tf.originIata;
  out["dest_iata"] = tf.destIata;
  if (!tf.originCity.en.isEmpty()) {
    JsonObject oc = out["origin_city"].to<JsonObject>();
    oc["en"] = tf.originCity.en;
    oc["ca"] = tf.originCity.ca;
  }
  if (!tf.destCity.en.isEmpty()) {
    JsonObject dc = out["dest_city"].to<JsonObject>();
    dc["en"] = tf.destCity.en;
    dc["ca"] = tf.destCity.ca;
  }
  out["flight_date"] = tf.flightDate;
  out["status"] = statusToString(tf.status);
  out["scheduled_dep_hhmm"] = tf.scheduledDepHhmm;
  out["estimated_dep_hhmm"] = tf.estimatedDepHhmm;
  out["eta_hhmm"] = tf.etaHhmm;
  out["landed_hhmm"] = tf.landedHhmm;
  out["alt_m"] = tf.altM;
  out["speed_kmh"] = tf.speedKmh;
  if (tf.trackDeg >= 0) out["track_deg"] = tf.trackDeg;
  if (tf.progress >= 0.0f) out["progress"] = tf.progress;
  out["source"] = (tf.source == TrackedSource::AEROAPI) ? "aeroapi" : "open_live";
  if (tf.status == TrackedStatus::LANDED && tf.landedAtMs > 0) {
    uint32_t elapsed = nowMs - tf.landedAtMs;
    out["landed_remaining_s"] = (elapsed < LANDED_DISPLAY_MS) ? ((LANDED_DISPLAY_MS - elapsed + 999UL) / 1000UL) : 0;
  }
  out["takeover"] = (tf.status != TrackedStatus::SCHEDULED);
  return true;
}

FlightSearchResponse FlightApp::searchFlights(const FlightSearchParams& params) {
  FlightSearchResponse errRes;
  if (!_wifiConnected) {
    errRes.httpCode = 503;
    errRes.error = "Wi-Fi not connected";
    return errRes;
  }
  beginWorkerIfNeeded();
  if (xSemaphoreTake(_cmdMutex, pdMS_TO_TICKS(15000)) != pdTRUE) {
    errRes.httpCode = 503;
    errRes.error = "Flight search busy";
    return errRes;
  }
  _cmd.type = WorkerCommand::CMD_SEARCH;
  _cmd.params = params;
  _cmd.response = FlightSearchResponse{};
  xSemaphoreTake(_cmdDoneSem, 0);
  xSemaphoreGive(_cmdReqSem);

  FlightSearchResponse result;
  if (xSemaphoreTake(_cmdDoneSem, pdMS_TO_TICKS(15000)) == pdTRUE) {
    result = _cmd.response;
  } else {
    result.ok = false;
    result.httpCode = 504;
    result.error = "Flight search timed out";
  }
  _cmd.type = WorkerCommand::CMD_NONE;
  xSemaphoreGive(_cmdMutex);
  return result;
}

bool FlightApp::startTrackingByNumber(const String& flightNumber, const String& date, String& errOut, int& httpCodeOut) {
  if (hasTrackedFlight(millis())) {
    httpCodeOut = 409;
    errOut = "Already tracking a flight. Finish current tracking first.";
    return false;
  }

  String clean = FlightGeo::normalizeIdent(flightNumber);
  if (clean.isEmpty()) {
    httpCodeOut = 400;
    errOut = "Flight number is required";
    return false;
  }

  FlightSearchParams params;
  params.byRoute = false;
  params.query = clean;
  params.date = date;

  FlightSearchResponse sr = searchFlights(params);
  if (!sr.ok || sr.flights.empty()) {
    httpCodeOut = (sr.httpCode >= 400) ? sr.httpCode : 404;
    errOut = sr.error.isEmpty() ? "Flight not found for this date" : sr.error;
    return false;
  }

  TrackedFlight chosen = sr.flights[0];
  chosen.active = true;
  if (chosen.status == TrackedStatus::LANDED && chosen.landedAtMs == 0) {
    chosen.landedAtMs = millis();
  }
  if (chosen.source == TrackedSource::AEROAPI) {
    chosen.lastAeroApiPollMs = millis();
  }

  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _tracked = chosen;
    _lastTrackedAdsbPollMs = millis();
    xSemaphoreGive(_mutex);
  }
  httpCodeOut = 200;
  return true;
}

bool FlightApp::startTrackingFromJson(JsonObjectConst fd, String& errOut, int& httpCodeOut) {
  if (hasTrackedFlight(millis())) {
    httpCodeOut = 409;
    errOut = "Already tracking a flight. Finish current tracking first.";
    return false;
  }

  String flight = fd["flight"] | "";
  String orig = fd["origin_iata"] | "";
  String dest = fd["dest_iata"] | "";
  flight.trim();
  orig.trim();
  dest.trim();
  if (flight.isEmpty() || orig.isEmpty() || dest.isEmpty()) {
    httpCodeOut = 400;
    errOut = "Invalid flight selection payload";
    return false;
  }

  TrackedFlight tf;
  tf.active = true;
  tf.flight = flight;
  tf.callsign = fd["callsign"] | flight;
  tf.airlineIcao = fd["airline_icao"] | FlightGeo::resolveLogoIcao(tf.callsign.substring(0, 3));
  tf.airlineName = fd["airline_name"] | tf.airlineIcao;
  tf.aircraftType = fd["aircraft_type"] | "";
  tf.registration = fd["registration"] | "";
  tf.originIata = orig;
  tf.destIata = dest;
  if (fd["origin_city"].is<JsonObjectConst>()) {
    tf.originCity.en = fd["origin_city"]["en"] | orig;
    tf.originCity.ca = fd["origin_city"]["ca"] | tf.originCity.en;
  } else {
    tf.originCity = {orig, orig};
  }
  if (fd["dest_city"].is<JsonObjectConst>()) {
    tf.destCity.en = fd["dest_city"]["en"] | dest;
    tf.destCity.ca = fd["dest_city"]["ca"] | tf.destCity.en;
  } else {
    tf.destCity = {dest, dest};
  }

  double latTmp = NAN, lonTmp = NAN;
  LocalizedCity unusedCity;
  if (FlightGeo::lookupBuiltInAirport(orig, unusedCity, latTmp, lonTmp)) {
    tf.origLat = latTmp;
    tf.origLon = lonTmp;
  }
  if (FlightGeo::lookupBuiltInAirport(dest, unusedCity, latTmp, lonTmp)) {
    tf.destLat = latTmp;
    tf.destLon = lonTmp;
  }

  tf.faFlightId = fd["fa_flight_id"] | "";
  tf.flightDate = fd["flight_date"] | FlightGeo::todayIsoDate();
  tf.scheduledDepHhmm = fd["scheduled_dep_hhmm"] | "--:--";
  tf.estimatedDepHhmm = fd["estimated_dep_hhmm"] | tf.scheduledDepHhmm;
  tf.etaHhmm = fd["eta_hhmm"] | "--:--";
  tf.status = statusFromString(fd["status"] | "scheduled");
  if (tf.status == TrackedStatus::LANDED) {
    tf.landedAtMs = millis();
  }
  tf.source = (String(fd["source"] | "") == "aeroapi") ? TrackedSource::AEROAPI : TrackedSource::OPEN_LIVE;

  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _tracked = tf;
    _lastTrackedAdsbPollMs = 0;
    xSemaphoreGive(_mutex);
  }
  httpCodeOut = 200;
  return true;
}

void FlightApp::stopTracking() {
  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    _tracked = TrackedFlight{};
    xSemaphoreGive(_mutex);
  }
}

void FlightApp::workerLoop() {
  for (;;) {
    // 1. Service synchronous search command from WebApiServer (with priority)
    if (xSemaphoreTake(_cmdReqSem, pdMS_TO_TICKS(500)) == pdTRUE) {
      if (_cmd.type == WorkerCommand::CMD_SEARCH) {
        _cmd.response = executeSearchOnWorker(_cmd.params);
      }
      xSemaphoreGive(_cmdDoneSem);
      continue;
    }

    if (!_wifiConnected) continue;

    bool enabled = false;
    bool active = false;
    bool forceRefresh = false;
    bool cycleEndPoll = false;
    bool trackedActive = false;
    bool skyEmpty = true;
    if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      enabled = _enabled;
      active = _isActiveScreen;
      forceRefresh = _forceNearbyRefresh;
      cycleEndPoll = _cycleEndPollRequested;
      _cycleEndPollRequested = false;
      trackedActive = _tracked.active;
      skyEmpty = _nearby.empty();
      if (forceRefresh && active) _forceNearbyRefresh = false;
      xSemaphoreGive(_mutex);
    }

    if (!enabled) continue;

    uint32_t nowMs = millis();
    if (trackedActive) {
      refreshTrackedFlightOnWorker(nowMs);
    }

    uint32_t targetPollMs = skyEmpty ? NEARBY_EMPTY_POLL_INTERVAL_MS : NEARBY_POLL_INTERVAL_MS;
    bool pollDue = (forceRefresh ||
                    _lastNearbyPollMs == 0 ||
                    (nowMs - _lastNearbyPollMs) >= targetPollMs ||
                    (cycleEndPoll && (nowMs - _lastNearbyPollMs) >= 6000UL));
    if (active && _displayVisible && pollDue) {
      _lastNearbyPollMs = nowMs;
      pollNearbyFlights();
    }
  }
}

bool FlightApp::httpGetJson(
  const String& url,
  String& bodyOut,
  int& httpCodeOut,
  const char* apiKey,
  const char* /*jsonFilter*/,
  uint32_t timeoutMs,
  const char* extraHeaderName,
  const char* extraHeaderVal
) {
  bodyOut = "";
  httpCodeOut = 0;

  TlsLock::Guard tlsGuard(15000);
  if (!tlsGuard.locked()) return false;

  std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
  if (!client) return false;
  client->setInsecure();
  client->setTimeout(timeoutMs);

  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(timeoutMs);
  if (!http.begin(*client, url)) {
    return false;
  }
  http.setUserAgent(MOSAICOS_USER_AGENT);
  if (apiKey && apiKey[0] != '\0') {
    http.addHeader("x-apikey", apiKey);
  }
  if (extraHeaderName && extraHeaderName[0] != '\0' && extraHeaderVal && extraHeaderVal[0] != '\0') {
    http.addHeader(extraHeaderName, extraHeaderVal);
  }

  httpCodeOut = http.GET();
  if (httpCodeOut <= 0) {
    http.end();
    return false;
  }

  bodyOut = http.getString();
  http.end();
  return httpCodeOut >= 200 && httpCodeOut < 300;
}

bool FlightApp::httpPostPlainJson(
  const String& url,
  const String& payload,
  const char* userAgent,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs
) {
  bodyOut = "";
  httpCodeOut = 0;

  WiFiClient client;
  client.setTimeout(timeoutMs);

  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(timeoutMs);
  if (!http.begin(client, url)) {
    return false;
  }
  if (userAgent && userAgent[0] != '\0') {
    http.setUserAgent(userAgent);
  }
  http.addHeader("Content-Type", "application/json");
  httpCodeOut = http.POST(payload);
  if (httpCodeOut <= 0) {
    http.end();
    return false;
  }
  bodyOut = http.getString();
  http.end();
  return httpCodeOut >= 200 && httpCodeOut < 300;
}

void FlightApp::ensureAeroDailyBudgetLoaded() {
  if (_aeroBudgetLoaded) return;
  _aeroBudgetLoaded = true;
  _aeroBudgetFallbackStartMs = millis();
  Preferences prefs;
  if (prefs.begin(NVS_FLIGHTS_NS, true)) {
    _aeroBudgetDay = prefs.getUInt("aero_day", 0);
    _aeroBudgetCount = prefs.getUShort("aero_cnt", 0);
    prefs.end();
  }
}

bool FlightApp::consumeAeroDailyBudget(uint16_t dailyLimit) {
  if (dailyLimit == 0) return false;
  ensureAeroDailyBudgetLoaded();

  uint32_t today = currentLocalDateInt();
  bool reset = false;
  if (today > 0) {
    if (_aeroBudgetDay != today) {
      _aeroBudgetDay = today;
      _aeroBudgetCount = 0;
      reset = true;
    }
  } else {
    uint32_t nowMs = millis();
    if ((nowMs - _aeroBudgetFallbackStartMs) >= 86400000UL) {
      _aeroBudgetFallbackStartMs = nowMs;
      _aeroBudgetCount = 0;
      reset = true;
    }
  }

  if (_aeroBudgetCount >= dailyLimit) {
    if (reset) {
      Preferences prefs;
      if (prefs.begin(NVS_FLIGHTS_NS, false)) {
        prefs.putUInt("aero_day", _aeroBudgetDay);
        prefs.putUShort("aero_cnt", _aeroBudgetCount);
        prefs.end();
      }
    }
    Serial.printf("[FlightApp] AeroAPI daily cap reached (%u/%u)\n", _aeroBudgetCount, dailyLimit);
    return false;
  }

  _aeroBudgetCount += 1;
  Preferences prefs;
  if (prefs.begin(NVS_FLIGHTS_NS, false)) {
    prefs.putUInt("aero_day", _aeroBudgetDay);
    prefs.putUShort("aero_cnt", _aeroBudgetCount);
    prefs.end();
  }
  Serial.printf("[FlightApp] AeroAPI daily budget used: %u/%u\n", _aeroBudgetCount, dailyLimit);
  return true;
}

uint16_t FlightApp::getAeroDailyUsed() const {
  uint32_t today = currentLocalDateInt();
  if (_aeroBudgetLoaded) {
    if (today > 0 && _aeroBudgetDay != today) return 0;
    return _aeroBudgetCount;
  }
  Preferences prefs;
  if (!prefs.begin(NVS_FLIGHTS_NS, true)) return 0;
  uint32_t savedDay = prefs.getUInt("aero_day", 0);
  uint16_t savedCnt = prefs.getUShort("aero_cnt", 0);
  prefs.end();
  if (today > 0 && savedDay != today) return 0;
  return savedCnt;
}

bool FlightApp::lookupAdsbImCache(const String& callsign, AdsbImCacheEntry& out, uint32_t nowMs) const {
  for (const auto& e : _adsbImCache) {
    if (e.callsign == callsign && nowMs < e.expiresAtMs) {
      out = e;
      return true;
    }
  }
  return false;
}

void FlightApp::refreshAdsbImBatch(const std::vector<std::tuple<String, double, double>>& planes, uint32_t nowMs) {
  if (planes.empty()) return;
  if (_lastAdsbImBatchMs > 0 && (nowMs - _lastAdsbImBatchMs) < ADSBIM_BATCH_INTERVAL_MS) return;

  JsonDocument reqDoc;
  JsonArray arr = reqDoc["planes"].to<JsonArray>();
  for (const auto& p : planes) {
    JsonObject obj = arr.add<JsonObject>();
    obj["callsign"] = std::get<0>(p);
    obj["lat"] = std::get<1>(p);
    obj["lng"] = std::get<2>(p);
  }
  String payload;
  serializeJson(reqDoc, payload);

  _lastAdsbImBatchMs = nowMs;
  String body;
  int code = 0;
  bool ok = httpPostPlainJson(
    "http://adsb.im/api/0/routeset",
    payload,
    "MosaicOS/" MOSAICOS_VERSION " (+" MOSAICOS_GITHUB_REPO_URL "; non-commercial personal display)",
    body,
    code,
    7000
  );
  if (!ok || body.isEmpty()) {
    Serial.printf("[FlightApp] adsb.im batch HTTP %d\n", code);
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok || !doc.is<JsonArray>()) return;

  for (JsonObjectConst item : doc.as<JsonArrayConst>()) {
    String cs = item["callsign"] | "";
    cs.trim(); cs.toUpperCase();
    if (cs.isEmpty()) continue;

    AdsbImCacheEntry entry;
    entry.callsign = cs;
    entry.apiPlausible = item["plausible"] | false;
    entry.expiresAtMs = nowMs + ADSBIM_CACHE_TTL_MS;

    String rawIata = item["_airport_codes_iata"] | "";
    rawIata.trim(); rawIata.toUpperCase();
    int dashIdx = rawIata.indexOf('-');
    if (dashIdx > 0 && rawIata != "UNKNOWN") {
      String orig = rawIata.substring(0, dashIdx);
      int lastDash = rawIata.lastIndexOf('-');
      String dest = rawIata.substring(lastDash + 1);
      orig.trim(); dest.trim();
      if (!orig.isEmpty() && !dest.isEmpty()) {
        RouteCandidate rc;
        rc.originIata = orig;
        rc.destIata = dest;
        JsonArrayConst airports = item["_airports"].as<JsonArrayConst>();
        if (!airports.isNull() && airports.size() >= 2) {
          JsonObjectConst a0 = airports[0];
          JsonObjectConst a1 = airports[airports.size() - 1];
          rc.origLat = a0["lat"] | NAN;
          rc.origLon = a0["lon"] | NAN;
          rc.destLat = a1["lat"] | NAN;
          rc.destLon = a1["lon"] | NAN;
          String c0 = a0["location"] | (a0["name"] | orig);
          String c1 = a1["location"] | (a1["name"] | dest);
          c0.trim(); c1.trim();
          LocalizedCity dummy; double dlat = NAN, dlon = NAN;
          if (!FlightGeo::lookupBuiltInAirport(orig, rc.originCity, dlat, dlon)) rc.originCity = {c0, c0};
          if (!FlightGeo::lookupBuiltInAirport(dest, rc.destCity, dlat, dlon)) rc.destCity = {c1, c1};
          (void)dummy;
        } else {
          resolveAirportMeta(orig, rc.originCity, rc.origLat, rc.origLon);
          resolveAirportMeta(dest, rc.destCity, rc.destLat, rc.destLon);
        }
        entry.route = rc;
        entry.hasRoute = true;
      }
    }

    // Update existing cache entry or append
    bool replaced = false;
    for (auto& existing : _adsbImCache) {
      if (existing.callsign == cs) {
        existing = entry;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      if (_adsbImCache.size() >= ADSBIM_CACHE_MAX) _adsbImCache.erase(_adsbImCache.begin());
      _adsbImCache.push_back(entry);
    }
  }
}

uint8_t FlightApp::updateSeenPollCount(const String& hex, const String& callsign, uint32_t nowMs) {
  String key = hex + ":" + callsign;
  key.toUpperCase();
  // Prune stale entries older than 5 min
  _seenTracker.erase(
    std::remove_if(_seenTracker.begin(), _seenTracker.end(), [nowMs](const SeenTracker& s) {
      return (nowMs - s.lastSeenMs) > 300000UL;
    }),
    _seenTracker.end()
  );
  for (auto& s : _seenTracker) {
    if (s.key == key) {
      if (s.polls < 250) s.polls += 1;
      s.lastSeenMs = nowMs;
      return s.polls;
    }
  }
  if (_seenTracker.size() >= 32) _seenTracker.erase(_seenTracker.begin());
  SeenTracker st{key, 1, nowMs};
  _seenTracker.push_back(st);
  return 1;
}

bool FlightApp::fetchLiveCallsignAdsb(const String& callsign, JsonDocument& acOut) {
  String cs = FlightGeo::normalizeIdent(callsign);
  if (cs.isEmpty()) return false;

  String adsbLolKey;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    adsbLolKey = _cfg.adsbLolApiKey;
    xSemaphoreGive(_mutex);
  }
  uint32_t nowMs = millis();
  bool lolFirst = (nowMs >= _adsbLolBackoffUntilMs);
  String urls[2] = {
    lolFirst
      ? ("https://api.adsb.lol/v2/callsign/" + urlEncode(cs))
      : ("https://opendata.adsb.fi/api/v2/callsign/" + urlEncode(cs)),
    lolFirst
      ? ("https://opendata.adsb.fi/api/v2/callsign/" + urlEncode(cs))
      : ("https://api.adsb.lol/v2/callsign/" + urlEncode(cs))
  };

  for (const String& url : urls) {
    bool isLol = url.indexOf("api.adsb.lol") >= 0;
    String body;
    int code = 0;
    bool ok = httpGetJson(
      url, body, code, nullptr, nullptr, 4500,
      (isLol && !adsbLolKey.isEmpty()) ? "x-api-key" : nullptr,
      (isLol && !adsbLolKey.isEmpty()) ? adsbLolKey.c_str() : nullptr
    );
    if (isLol && code == 429) _adsbLolBackoffUntilMs = nowMs + ADSBLOL_BACKOFF_MS;
    if (!ok) continue;

    JsonDocument filter;
    filter["ac"][0]["hex"] = true;
    filter["ac"][0]["flight"] = true;
    filter["ac"][0]["r"] = true;
    filter["ac"][0]["t"] = true;
    filter["ac"][0]["lat"] = true;
    filter["ac"][0]["lon"] = true;
    filter["ac"][0]["alt_baro"] = true;
    filter["ac"][0]["alt_geom"] = true;
    filter["ac"][0]["gs"] = true;
    filter["ac"][0]["track"] = true;
    filter["aircraft"] = filter["ac"];

    JsonDocument doc;
    if (deserializeJson(doc, body, DeserializationOption::Filter(filter)) != DeserializationError::Ok) {
      continue;
    }

    JsonArray arr = doc["ac"].is<JsonArray>() ? doc["ac"].as<JsonArray>() : doc["aircraft"].as<JsonArray>();
    if (!arr.isNull() && arr.size() > 0) {
      acOut.set(arr[0]);
      return true;
    }
  }
  return false;
}

bool FlightApp::fetchLiveRegAdsb(const String& registration, JsonDocument& acOut) {
  String reg = registration;
  reg.trim();
  reg.toUpperCase();
  if (reg.isEmpty()) return false;

  String adsbLolKey;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    adsbLolKey = _cfg.adsbLolApiKey;
    xSemaphoreGive(_mutex);
  }
  uint32_t nowMs = millis();
  bool lolFirst = (nowMs >= _adsbLolBackoffUntilMs);
  String urls[2] = {
    lolFirst
      ? ("https://api.adsb.lol/v2/reg/" + urlEncode(reg))
      : ("https://opendata.adsb.fi/api/v2/registration/" + urlEncode(reg)),
    lolFirst
      ? ("https://opendata.adsb.fi/api/v2/registration/" + urlEncode(reg))
      : ("https://api.adsb.lol/v2/reg/" + urlEncode(reg))
  };

  for (const String& url : urls) {
    bool isLol = url.indexOf("api.adsb.lol") >= 0;
    String body;
    int code = 0;
    bool ok = httpGetJson(
      url, body, code, nullptr, nullptr, 4500,
      (isLol && !adsbLolKey.isEmpty()) ? "x-api-key" : nullptr,
      (isLol && !adsbLolKey.isEmpty()) ? adsbLolKey.c_str() : nullptr
    );
    if (isLol && code == 429) _adsbLolBackoffUntilMs = nowMs + ADSBLOL_BACKOFF_MS;
    if (!ok) continue;

    JsonDocument filter;
    filter["ac"][0]["hex"] = true;
    filter["ac"][0]["flight"] = true;
    filter["ac"][0]["r"] = true;
    filter["ac"][0]["t"] = true;
    filter["ac"][0]["lat"] = true;
    filter["ac"][0]["lon"] = true;
    filter["ac"][0]["alt_baro"] = true;
    filter["ac"][0]["alt_geom"] = true;
    filter["ac"][0]["gs"] = true;
    filter["ac"][0]["track"] = true;
    filter["aircraft"] = filter["ac"];

    JsonDocument doc;
    if (deserializeJson(doc, body, DeserializationOption::Filter(filter)) != DeserializationError::Ok) {
      continue;
    }

    JsonArray arr = doc["ac"].is<JsonArray>() ? doc["ac"].as<JsonArray>() : doc["aircraft"].as<JsonArray>();
    if (!arr.isNull() && arr.size() > 0) {
      acOut.set(arr[0]);
      return true;
    }
  }
  return false;
}

bool FlightApp::fetchLiveTrackedAdsb(const String& liveCallsign, const String& callsign, const String& registration, JsonDocument& acOut) {
  if (!liveCallsign.isEmpty() && fetchLiveCallsignAdsb(liveCallsign, acOut)) {
    return true;
  }
  if (!callsign.isEmpty() && !callsign.equalsIgnoreCase(liveCallsign) && fetchLiveCallsignAdsb(callsign, acOut)) {
    return true;
  }
  if (!registration.isEmpty() && fetchLiveRegAdsb(registration, acOut)) {
    return true;
  }
  return false;
}

bool FlightApp::resolveAirportMeta(const String& iata, LocalizedCity& cityOut, double& latOut, double& lonOut) {
  String code = iata;
  code.trim();
  code.toUpperCase();
  if (code.isEmpty()) return false;

  if (FlightGeo::lookupBuiltInAirport(code, cityOut, latOut, lonOut)) {
    return true;
  }

  uint32_t nowMs = millis();
  for (const auto& entry : _airportCache) {
    if (entry.iata == code && nowMs < entry.expiresAtMs) {
      cityOut = entry.city;
      latOut = entry.lat;
      lonOut = entry.lon;
      return isfinite(latOut) && isfinite(lonOut);
    }
  }

  String body;
  int codeHttp = 0;
  bool ok = httpGetJson("https://hexdb.io/api/v1/airport/iata/" + urlEncode(code), body, codeHttp, nullptr, nullptr, 4000);
  AirportCacheEntry entry;
  entry.iata = code;
  if (ok) {
    JsonDocument doc;
    if (deserializeJson(doc, body) == DeserializationError::Ok) {
      double lat = doc["latitude"] | NAN;
      double lon = doc["longitude"] | NAN;
      String rawName = doc["airport"] | (doc["region_name"] | code);
      String clean = cleanAirportCityName(rawName);
      if (clean.isEmpty()) clean = code;
      entry.city = {clean, clean};
      entry.lat = lat;
      entry.lon = lon;
      entry.expiresAtMs = nowMs + 24UL * 3600UL * 1000UL;
    } else {
      entry.city = {code, code};
      entry.expiresAtMs = nowMs + 15UL * 60UL * 1000UL;
    }
  } else {
    entry.city = {code, code};
    entry.expiresAtMs = nowMs + 15UL * 60UL * 1000UL;
  }

  if (_airportCache.size() >= AIRPORT_CACHE_MAX) {
    _airportCache.erase(_airportCache.begin());
  }
  _airportCache.push_back(entry);

  cityOut = entry.city;
  latOut = entry.lat;
  lonOut = entry.lon;
  return isfinite(latOut) && isfinite(lonOut);
}

String FlightApp::resolveAirlineNameByIcao(const String& icao3) {
  String code = icao3;
  code.trim();
  code.toUpperCase();
  if (code.length() != 3) return "";

  uint32_t nowMs = millis();
  for (const auto& entry : _airlineCache) {
    if (entry.icao3 == code && nowMs < entry.expiresAtMs) {
      return entry.name;
    }
  }

  String body;
  int httpCode = 0;
  String name;
  if (httpGetJson("https://api.adsbdb.com/v0/airline/" + urlEncode(code), body, httpCode, nullptr, nullptr, 3500)) {
    JsonDocument doc;
    if (deserializeJson(doc, body) == DeserializationError::Ok && doc["response"].is<JsonArray>()) {
      JsonArray arr = doc["response"].as<JsonArray>();
      if (arr.size() > 0) {
        name = arr[0]["name"] | "";
        name.trim();
      }
    }
  }

  AirlineCacheEntry entry{code, name, nowMs + (name.isEmpty() ? 15UL * 60UL * 1000UL : 24UL * 3600UL * 1000UL)};
  if (_airlineCache.size() >= AIRLINE_CACHE_MAX) {
    _airlineCache.erase(_airlineCache.begin());
  }
  _airlineCache.push_back(entry);
  return name;
}

bool FlightApp::pickBestRouteForPosition(
  const std::vector<RouteCandidate>& candidates,
  double acLat, double acLon, int16_t trackDeg,
  RouteCandidate& bestOut
) {
  if (candidates.empty()) return false;
  if (!isfinite(acLat) || !isfinite(acLon)) {
    bestOut = candidates[0];
    return true;
  }
  for (const auto& r : candidates) {
    if (FlightGeo::isRouteGeometricallyPlausible(r.origLat, r.origLon, r.destLat, r.destLon, acLat, acLon, trackDeg)) {
      bestOut = r;
      return true;
    }
  }
  // Handle reversed database route legs (e.g. adsbdb storing return CPH->VIE while plane flies VIE->CPH)
  for (const auto& r : candidates) {
    if (FlightGeo::isRouteGeometricallyPlausible(r.destLat, r.destLon, r.origLat, r.origLon, acLat, acLon, trackDeg)) {
      bestOut.originIata = r.destIata;
      bestOut.destIata = r.originIata;
      bestOut.originCity = r.destCity;
      bestOut.destCity = r.originCity;
      bestOut.origLat = r.destLat;
      bestOut.origLon = r.destLon;
      bestOut.destLat = r.origLat;
      bestOut.destLon = r.origLon;
      return true;
    }
  }
  return false;
}

static bool isPureNumericIataFlight(const String& s) {
  if (s.length() < 3 || s.length() > 6) return false;
  unsigned char c0 = static_cast<unsigned char>(s[0]);
  unsigned char c1 = static_cast<unsigned char>(s[1]);
  if (!isalnum(c0) || !isalnum(c1)) return false;
  if (!isalpha(c0) && !isalpha(c1)) return false;
  for (size_t i = 2; i < s.length(); i++) {
    if (!isdigit(static_cast<unsigned char>(s[i]))) return false;
  }
  return true;
}

static bool isCommercialCallsign(const String& s) {
  if (s.length() < 4 || s.length() > 8) return false;
  for (size_t i = 0; i < 3; i++) {
    if (!isalpha(static_cast<unsigned char>(s[i]))) return false;
  }
  for (size_t i = 3; i < s.length(); i++) {
    if (isdigit(static_cast<unsigned char>(s[i]))) return true;
  }
  return false;
}

void FlightApp::enrichNearbyAircraft(const String& hex, const String& callsign, double acLat, double acLon, int16_t trackDeg, const FlightAppConfig& cfgCopy, uint8_t seenPolls, NearbyAircraft& out) {
  String key = hex + ":" + callsign;
  key.toUpperCase();
  uint32_t nowMs = millis();

  AdsbImCacheEntry imEntry;
  bool hasImCache = lookupAdsbImCache(callsign, imEntry, nowMs);

  const RouteCacheEntry* found = nullptr;
  int foundIdx = -1;
  for (size_t i = 0; i < _routeCache.size(); i++) {
    if (_routeCache[i].key == key && nowMs < _routeCache[i].expiresAtMs) {
      found = &_routeCache[i];
      foundIdx = static_cast<int>(i);
      break;
    }
  }

  // Re-evaluate unresolved entry once adsb.im arrives OR when dwell reaches >= 2 polls for AeroAPI fallback
  if (found && found->unresolved && !found->aeroAttempted) {
    String cachedOrLiveType = !out.aircraftType.isEmpty() ? out.aircraftType : found->aircraftType;
    bool canTryAero = cfgCopy.aeroApiNearbyEnabled && !cfgCopy.aeroApiKey.isEmpty() && seenPolls >= 2 &&
                      nowMs >= _aeroNearbyBackoffUntilMs && isCommercialCallsign(callsign) &&
                      !cachedOrLiveType.isEmpty() &&
                      !FlightGeo::isGeneralAviationOrBizjet(cachedOrLiveType, found->airlineName, callsign);
    if (hasImCache || canTryAero) {
      _routeCache.erase(_routeCache.begin() + foundIdx);
      found = nullptr;
    }
  }

  RouteCacheEntry populated;
  if (!found) {
    populated.key = key;
    if (callsign.length() >= 3 && isalpha(static_cast<unsigned char>(callsign[0])) &&
        isalpha(static_cast<unsigned char>(callsign[1])) && isalpha(static_cast<unsigned char>(callsign[2]))) {
      populated.airlineIcao = callsign.substring(0, 3);
    } else {
      populated.airlineIcao = "GENERIC";
    }

    String body;
    int httpCode = 0;

    // 1. Primary aircraft metadata from hexdb.io (98.7% hit rate, ~89 ms) so type/owner are known before paid gating
    if (!hex.isEmpty()) {
      if (httpGetJson("https://hexdb.io/api/v1/aircraft/" + urlEncode(hex), body, httpCode, nullptr, nullptr, 3500)) {
        JsonDocument doc;
        if (deserializeJson(doc, body) == DeserializationError::Ok) {
          populated.airlineName = doc["RegisteredOwners"] | "";
          populated.airlineName.trim();
          populated.operatorFlagCode = doc["OperatorFlagCode"] | "";
          populated.operatorFlagCode.trim();
          populated.operatorFlagCode.toUpperCase();
          populated.registration = doc["Registration"] | "";
          populated.registration.trim();
          populated.registration.toUpperCase();
          populated.aircraftType = doc["ICAOTypeCode"] | "";
          populated.aircraftType.trim();
          populated.aircraftType.toUpperCase();
        }
      }
    }

    // 2. Gather free route candidates from all 3 sources
    std::vector<RouteCandidate> hexCandidates;
    if (httpGetJson("https://hexdb.io/api/v1/route/iata/" + urlEncode(callsign), body, httpCode, nullptr, nullptr, 4000)) {
      JsonDocument doc;
      if (deserializeJson(doc, body) == DeserializationError::Ok) {
        String rawRoute = doc["route"] | "";
        rawRoute.trim();
        rawRoute.toUpperCase();
        int dashIdx = rawRoute.indexOf('-');
        if (dashIdx > 0) {
          std::vector<String> codes;
          int start = 0;
          while (start < static_cast<int>(rawRoute.length())) {
            int next = rawRoute.indexOf('-', start);
            if (next < 0) next = rawRoute.length();
            String part = rawRoute.substring(start, next);
            part.trim();
            if (!part.isEmpty()) codes.push_back(part);
            start = next + 1;
          }
          for (size_t i = 0; i + 1 < codes.size(); i++) {
            RouteCandidate rc;
            rc.originIata = codes[i];
            rc.destIata = codes[i + 1];
            resolveAirportMeta(rc.originIata, rc.originCity, rc.origLat, rc.origLon);
            resolveAirportMeta(rc.destIata, rc.destCity, rc.destLat, rc.destLon);
            hexCandidates.push_back(rc);
          }
        }
      }
    }

    RouteCandidate dbRoute;
    bool hasDbRoute = false;
    if (httpGetJson("https://api.adsbdb.com/v0/callsign/" + urlEncode(callsign), body, httpCode, nullptr, nullptr, 4500)) {
      JsonDocument doc;
      if (deserializeJson(doc, body) == DeserializationError::Ok) {
        JsonObjectConst route = doc["response"]["flightroute"].as<JsonObjectConst>();
        if (!route.isNull()) {
          String icao = route["airline"]["icao"] | "";
          String name = route["airline"]["name"] | "";
          String ciata = route["callsign_iata"] | "";
          if (!icao.isEmpty()) { icao.trim(); icao.toUpperCase(); populated.airlineIcao = icao; }
          if (!name.isEmpty()) { name.trim(); populated.airlineName = name; }
          if (!ciata.isEmpty()) {
            ciata.trim();
            ciata.toUpperCase();
            if (isPureNumericIataFlight(ciata)) populated.callsignIata = ciata;
          }

          String orig = route["origin"]["iata_code"] | "";
          String dest = route["destination"]["iata_code"] | "";
          orig.trim(); orig.toUpperCase();
          dest.trim(); dest.toUpperCase();
          if (!orig.isEmpty() && !dest.isEmpty()) {
            dbRoute.originIata = orig;
            dbRoute.destIata = dest;
            if (!FlightGeo::lookupBuiltInAirport(orig, dbRoute.originCity, dbRoute.origLat, dbRoute.origLon)) {
              String muni = route["origin"]["municipality"] | orig;
              muni.trim();
              dbRoute.originCity = {muni, muni};
              dbRoute.origLat = route["origin"]["latitude"] | NAN;
              dbRoute.origLon = route["origin"]["longitude"] | NAN;
            } else {
              if (!route["origin"]["latitude"].isNull()) dbRoute.origLat = route["origin"]["latitude"].as<double>();
              if (!route["origin"]["longitude"].isNull()) dbRoute.origLon = route["origin"]["longitude"].as<double>();
            }
            if (!FlightGeo::lookupBuiltInAirport(dest, dbRoute.destCity, dbRoute.destLat, dbRoute.destLon)) {
              String muni = route["destination"]["municipality"] | dest;
              muni.trim();
              dbRoute.destCity = {muni, muni};
              dbRoute.destLat = route["destination"]["latitude"] | NAN;
              dbRoute.destLon = route["destination"]["longitude"] | NAN;
            } else {
              if (!route["destination"]["latitude"].isNull()) dbRoute.destLat = route["destination"]["latitude"].as<double>();
              if (!route["destination"]["longitude"].isNull()) dbRoute.destLon = route["destination"]["longitude"].as<double>();
            }
            hasDbRoute = true;
          }
        }
      }
    }

    // 3. 3-Source Free Consensus (respecting adsb.im apiPlausible & discrediting bad routes)
    auto routeId = [](const RouteCandidate& r) { return r.originIata + "-" + r.destIata; };
    String discredited = (hasImCache && imEntry.hasRoute && !imEntry.apiPlausible)
      ? routeId(imEntry.route)
      : String("");

    RouteCandidate hexVote;
    bool hasHexVote = false;
    for (const auto& r : hexCandidates) {
      if (FlightGeo::isRouteGeometricallyPlausible(r.origLat, r.origLon, r.destLat, r.destLon, acLat, acLon, trackDeg)) {
        hexVote = r;
        hasHexVote = true;
        break;
      }
    }

    bool hasImVote = hasImCache && imEntry.hasRoute && imEntry.apiPlausible &&
                     FlightGeo::isRouteGeometricallyPlausible(
                       imEntry.route.origLat, imEntry.route.origLon,
                       imEntry.route.destLat, imEntry.route.destLon,
                       acLat, acLon, trackDeg
                     );

    bool hasDbVote = hasDbRoute &&
                     FlightGeo::isRouteGeometricallyPlausible(
                       dbRoute.origLat, dbRoute.origLon,
                       dbRoute.destLat, dbRoute.destLon,
                       acLat, acLon, trackDeg
                     ) &&
                     (discredited.isEmpty() || routeId(dbRoute) != discredited);

    String votes[3];
    RouteCandidate voteCands[3];
    int voteCount = 0;
    if (hasHexVote) { votes[voteCount] = routeId(hexVote); voteCands[voteCount] = hexVote; voteCount++; }
    if (hasImVote)  { votes[voteCount] = routeId(imEntry.route); voteCands[voteCount] = imEntry.route; voteCount++; }
    if (hasDbVote)  { votes[voteCount] = routeId(dbRoute); voteCands[voteCount] = dbRoute; voteCount++; }

    RouteCandidate chosen;
    bool hasChosen = false;
    bool isSplit = false;
    uint8_t topVotes = 0;

    if (voteCount > 0) {
      int bestIdx = 0;
      for (int i = 0; i < voteCount; i++) {
        int c = 0;
        for (int j = 0; j < voteCount; j++) {
          if (votes[j] == votes[i]) c++;
        }
        if (c > topVotes) {
          topVotes = static_cast<uint8_t>(c);
          bestIdx = i;
        }
      }
      chosen = voteCands[bestIdx];
      hasChosen = true;
      if (voteCount >= 2 && topVotes < 2) {
        isSplit = true; // 1-vs-1 tie (bestIdx = 0 preserves priority hexdb -> adsb.im -> adsbdb)
      }
    }

    if (hasChosen) {
      populated.candidates.push_back(chosen);
    }
    populated.consensusLevel = topVotes;
    populated.unresolved = (!hasChosen || isSplit);

    // 4. Strictly gated AeroAPI fallback (missing route OR 1-vs-1 split ONLY, never just for alphanumeric callsigns)
    String effType = !out.aircraftType.isEmpty() ? out.aircraftType : populated.aircraftType;
    bool isAirliner = !effType.isEmpty() && isCommercialCallsign(callsign) &&
                      !FlightGeo::isGeneralAviationOrBizjet(effType, populated.airlineName, callsign);
    bool aeroAttempted = false;
    if (cfgCopy.aeroApiNearbyEnabled && !cfgCopy.aeroApiKey.isEmpty() &&
        nowMs >= _aeroNearbyBackoffUntilMs &&
        isAirliner &&
        populated.unresolved &&
        seenPolls >= 2 &&
        consumeAeroDailyBudget(cfgCopy.aeroApiDailyLimit)) {
      aeroAttempted = true;
      String aeroUrl = "https://aeroapi.flightaware.com/aeroapi/flights/" + urlEncode(callsign) + "?max_pages=1";
      String aeroBody;
      int aeroCode = 0;
      bool aeroOk = httpGetJson(aeroUrl, aeroBody, aeroCode, cfgCopy.aeroApiKey.c_str(), nullptr, 6000);
      if (aeroCode == 401 || aeroCode == 402 || aeroCode == 403 || aeroCode == 429) {
        _aeroNearbyBackoffUntilMs = nowMs + AERO_BACKOFF_MS;
        Serial.printf("[FlightApp] AeroAPI nearby HTTP %d — backing off for 30 min\n", aeroCode);
      } else if (aeroOk && !aeroBody.isEmpty()) {
        JsonDocument filter;
        JsonObject f0 = filter["flights"][0].to<JsonObject>();
        f0["ident"] = true;
        f0["ident_iata"] = true;
        f0["ident_icao"] = true;
        f0["operator_icao"] = true;
        f0["operator"] = true;
        f0["aircraft_type"] = true;
        f0["registration"] = true;
        f0["actual_off"] = true;
        f0["actual_on"] = true;
        f0["origin"]["code_iata"] = true;
        f0["origin"]["code_icao"] = true;
        f0["origin"]["city"] = true;
        f0["destination"]["code_iata"] = true;
        f0["destination"]["code_icao"] = true;
        f0["destination"]["city"] = true;

        JsonDocument aeroDoc;
        if (deserializeJson(aeroDoc, aeroBody, DeserializationOption::Filter(filter)) == DeserializationError::Ok) {
          JsonArrayConst arr = aeroDoc["flights"].as<JsonArrayConst>();
          if (!arr.isNull() && arr.size() > 0) {
            JsonObjectConst best;
            for (JsonObjectConst f : arr) {
              String off = f["actual_off"] | "";
              String on = f["actual_on"] | "";
              if (!off.isEmpty() && on.isEmpty()) {
                best = f;
                break;
              }
            }
            if (best.isNull()) {
              for (JsonObjectConst f : arr) {
                String oi = f["origin"]["code_iata"] | (f["origin"]["code_icao"] | "");
                String di = f["destination"]["code_iata"] | (f["destination"]["code_icao"] | "");
                if (!oi.isEmpty() && !di.isEmpty()) {
                  best = f;
                  break;
                }
              }
            }
            if (best.isNull()) best = arr[0].as<JsonObjectConst>();

            if (!best.isNull()) {
              String identIata = best["ident_iata"] | "";
              identIata.trim();
              identIata.toUpperCase();
              if (isPureNumericIataFlight(identIata)) {
                populated.callsignIata = identIata;
              }

              String opIcao = best["operator_icao"] | "";
              opIcao.trim();
              opIcao.toUpperCase();
              if (!opIcao.isEmpty()) populated.airlineIcao = opIcao;

              String reg = best["registration"] | "";
              reg.trim();
              reg.toUpperCase();
              if (!reg.isEmpty() && populated.registration.isEmpty()) populated.registration = reg;

              String actType = best["aircraft_type"] | "";
              actType.trim();
              actType.toUpperCase();
              if (!actType.isEmpty() && populated.aircraftType.isEmpty()) populated.aircraftType = actType;

              String orig = best["origin"]["code_iata"] | (best["origin"]["code_icao"] | "");
              String dest = best["destination"]["code_iata"] | (best["destination"]["code_icao"] | "");
              orig.trim(); orig.toUpperCase();
              dest.trim(); dest.toUpperCase();
              if (!orig.isEmpty() && !dest.isEmpty()) {
                RouteCandidate rc;
                rc.originIata = orig;
                rc.destIata = dest;
                rc.verifiedLive = true;
                String origCityFallback = best["origin"]["city"] | orig;
                String destCityFallback = best["destination"]["city"] | dest;
                origCityFallback.trim();
                destCityFallback.trim();
                if (!resolveAirportMeta(orig, rc.originCity, rc.origLat, rc.origLon)) {
                  rc.originCity = {origCityFallback, origCityFallback};
                }
                if (!resolveAirportMeta(dest, rc.destCity, rc.destLat, rc.destLon)) {
                  rc.destCity = {destCityFallback, destCityFallback};
                }
                populated.candidates.insert(populated.candidates.begin(), rc);
                populated.unresolved = false;
                Serial.printf("[FlightApp] AeroAPI enriched %s -> %s (%s-%s)\n",
                  callsign.c_str(),
                  populated.callsignIata.isEmpty() ? callsign.c_str() : populated.callsignIata.c_str(),
                  orig.c_str(),
                  dest.c_str());
              }
            }
          }
        }
      }
    }
    populated.aeroAttempted = aeroAttempted;

    // 5. Airline name fallback if still empty
    if (populated.airlineName.isEmpty() && callsign.length() >= 4 && isdigit(static_cast<unsigned char>(callsign[3]))) {
      populated.airlineName = resolveAirlineNameByIcao(populated.airlineIcao);
    }

    uint32_t ttlMs = aeroAttempted
      ? AERO_CACHE_TTL_MS
      : (populated.candidates.empty() ? (20UL * 60UL * 1000UL) : (6UL * 3600UL * 1000UL));
    populated.expiresAtMs = nowMs + ttlMs;
    if (_routeCache.size() >= ROUTE_CACHE_MAX) {
      _routeCache.erase(_routeCache.begin());
    }
    _routeCache.push_back(populated);
    found = &_routeCache.back();
  }

  out.airlineIcao = FlightGeo::resolveLogoIcao(found->airlineIcao, found->operatorFlagCode);
  out.airlineName = found->airlineName;
  if (out.aircraftType.isEmpty()) out.aircraftType = found->aircraftType;
  if (out.registration.isEmpty()) out.registration = found->registration;

  RouteCandidate accepted;
  bool plausible = false;
  for (const auto& r : found->candidates) {
    if (r.verifiedLive || FlightGeo::isRouteGeometricallyPlausible(r.origLat, r.origLon, r.destLat, r.destLon, acLat, acLon, trackDeg)) {
      accepted = r;
      plausible = true;
      break;
    }
  }

  if (plausible) {
    out.flight = found->callsignIata.isEmpty() ? callsign : found->callsignIata;
    out.originIata = accepted.originIata;
    out.destIata = accepted.destIata;
    out.originCity = accepted.originCity;
    out.destCity = accepted.destCity;
    out.progress = FlightGeo::computeProgress(accepted.origLat, accepted.origLon, accepted.destLat, accepted.destLon, acLat, acLon);
  } else {
    out.flight = callsign;
    out.originIata = "";
    out.destIata = "";
    out.progress = -1.0f;
  }
}

void FlightApp::pollNearbyFlights() {
  FlightAppConfig cfgCopy;
  bool clearCache = false;
  if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    cfgCopy = _cfg;
    clearCache = _clearRouteCache;
    _clearRouteCache = false;
    xSemaphoreGive(_mutex);
  }
  if (clearCache) {
    _routeCache.clear();
    _aeroNearbyBackoffUntilMs = 0;
  }

  long radiusNm = constrain(lround(static_cast<double>(cfgCopy.radiusKm) / 1.852), 2L, 200L);
  uint32_t nowPollMs = millis();
  bool lolFirst = (nowPollMs >= _adsbLolBackoffUntilMs);
  String urls[2] = {
    lolFirst
      ? ("https://api.adsb.lol/v2/lat/" + String(cfgCopy.homeLat, 4) + "/lon/" + String(cfgCopy.homeLon, 4) + "/dist/" + String(radiusNm))
      : ("https://opendata.adsb.fi/api/v2/lat/" + String(cfgCopy.homeLat, 4) + "/lon/" + String(cfgCopy.homeLon, 4) + "/dist/" + String(radiusNm)),
    lolFirst
      ? ("https://opendata.adsb.fi/api/v2/lat/" + String(cfgCopy.homeLat, 4) + "/lon/" + String(cfgCopy.homeLon, 4) + "/dist/" + String(radiusNm))
      : ("https://api.adsb.lol/v2/lat/" + String(cfgCopy.homeLat, 4) + "/lon/" + String(cfgCopy.homeLon, 4) + "/dist/" + String(radiusNm))
  };

  String body;
  int httpCode = 0;
  bool ok = false;
  for (const String& url : urls) {
    bool isLol = url.indexOf("api.adsb.lol") >= 0;
    if (httpGetJson(
          url, body, httpCode, nullptr, nullptr, 6000,
          (isLol && !cfgCopy.adsbLolApiKey.isEmpty()) ? "x-api-key" : nullptr,
          (isLol && !cfgCopy.adsbLolApiKey.isEmpty()) ? cfgCopy.adsbLolApiKey.c_str() : nullptr
        )) {
      ok = true;
      break;
    }
    if (isLol && httpCode == 429) {
      _adsbLolBackoffUntilMs = nowPollMs + ADSBLOL_BACKOFF_MS;
      Serial.println("[FlightApp] adsb.lol HTTP 429 — backing off to adsb.fi for 30 min");
    }
  }
  if (!ok) return;

  JsonDocument filter;
  filter["ac"][0]["hex"] = true;
  filter["ac"][0]["flight"] = true;
  filter["ac"][0]["r"] = true;
  filter["ac"][0]["t"] = true;
  filter["ac"][0]["lat"] = true;
  filter["ac"][0]["lon"] = true;
  filter["ac"][0]["alt_baro"] = true;
  filter["ac"][0]["alt_geom"] = true;
  filter["ac"][0]["gs"] = true;
  filter["ac"][0]["track"] = true;
  filter["aircraft"] = filter["ac"];

  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter)) != DeserializationError::Ok) {
    return;
  }
  body = ""; // release raw buffer immediately before per-flight HTTP lookups

  JsonArray arr = doc["ac"].is<JsonArray>() ? doc["ac"].as<JsonArray>() : doc["aircraft"].as<JsonArray>();
  if (arr.isNull()) return;

  struct RawCandidate {
    String hex;
    String callsign;
    String reg;
    String type;
    double lat;
    double lon;
    uint32_t altM;
    uint16_t speedKmh;
    float distKm;
    int16_t trackDeg;
  };
  std::vector<RawCandidate> cands;

  for (JsonObject ac : arr) {
    if (ac["lat"].isNull() || ac["lon"].isNull()) continue;
    if (ac["alt_baro"].is<const char*>() && String(ac["alt_baro"].as<const char*>()) == "ground") continue;

    double acLat = ac["lat"].as<double>();
    double acLon = ac["lon"].as<double>();
    double dKm = FlightGeo::haversineKm(cfgCopy.homeLat, cfgCopy.homeLon, acLat, acLon);
    if (dKm > static_cast<double>(cfgCopy.radiusKm) + 2.0) continue;

    String flight = ac["flight"] | "";
    String reg = ac["r"] | "";
    String hex = ac["hex"] | "";
    flight.trim(); flight.toUpperCase();
    reg.trim(); reg.toUpperCase();
    hex.trim(); hex.toLowerCase();

    String cs = !flight.isEmpty() ? flight : (!reg.isEmpty() ? reg : hex);
    if (cs.isEmpty()) continue;

    long altFt = ac["alt_baro"].is<long>() ? ac["alt_baro"].as<long>() : (ac["alt_geom"] | 0L);
    double gsKt = ac["gs"] | 0.0;
    int16_t trk = ac["track"].isNull() ? -1 : static_cast<int16_t>((lround(ac["track"].as<double>()) % 360 + 360) % 360);

    RawCandidate rc;
    rc.hex = hex;
    rc.callsign = cs;
    rc.reg = reg;
    rc.type = ac["t"] | "";
    rc.type.trim(); rc.type.toUpperCase();
    rc.lat = acLat;
    rc.lon = acLon;
    rc.altM = static_cast<uint32_t>(max(0L, lround(static_cast<double>(altFt) * 0.3048)));
    rc.speedKmh = static_cast<uint16_t>(max(0L, lround(gsKt * 1.852)));
    rc.distKm = roundf(static_cast<float>(dKm) * 10.0f) / 10.0f;
    rc.trackDeg = trk;
    cands.push_back(rc);
  }

  std::sort(cands.begin(), cands.end(), [](const RawCandidate& a, const RawCandidate& b) {
    return a.distKm < b.distKm;
  });
  if (cands.size() > 6) cands.resize(6);

  // Batch-query uncached callsigns against http://adsb.im/api/0/routeset (strict >=35s interval)
  std::vector<std::tuple<String, double, double>> batchPlanes;
  for (const auto& c : cands) {
    AdsbImCacheEntry cachedIm;
    if (!c.callsign.isEmpty() && !lookupAdsbImCache(c.callsign, cachedIm, nowPollMs)) {
      bool dup = false;
      for (const auto& bp : batchPlanes) {
        if (std::get<0>(bp) == c.callsign) { dup = true; break; }
      }
      if (!dup) batchPlanes.emplace_back(c.callsign, c.lat, c.lon);
    }
  }
  if (!batchPlanes.empty()) {
    refreshAdsbImBatch(batchPlanes, nowPollMs);
  }

  std::vector<NearbyAircraft> enriched;
  enriched.reserve(cands.size());
  for (const auto& c : cands) {
    uint8_t seenPolls = updateSeenPollCount(c.hex, c.callsign, nowPollMs);
    NearbyAircraft item;
    item.hex = c.hex;
    item.callsign = c.callsign;
    item.registration = !c.reg.isEmpty() ? c.reg : c.callsign;
    item.aircraftType = c.type;
    item.altM = c.altM;
    item.speedKmh = c.speedKmh;
    item.distKm = c.distKm;
    item.trackDeg = c.trackDeg;
    enrichNearbyAircraft(c.hex, c.callsign, c.lat, c.lon, c.trackDeg, cfgCopy, seenPolls, item);
    enriched.push_back(item);
  }

  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    if (_nearby.empty()) {
      _nearby = std::move(enriched);
      _pendingNearby.clear();
      _hasPendingNearby = false;
      _nearbyIndex = 0;
      _nearbySlideStartMs = millis();
    } else {
      // Update live telemetry in place for aircraft already in the current stack
      for (auto& cur : _nearby) {
        for (const auto& fresh : enriched) {
          bool sameHex = !cur.hex.isEmpty() && cur.hex == fresh.hex;
          bool sameCs = cur.hex.isEmpty() && !cur.callsign.isEmpty() && cur.callsign == fresh.callsign;
          if (sameHex || sameCs) {
            cur.altM = fresh.altM;
            cur.speedKmh = fresh.speedKmh;
            cur.distKm = fresh.distKm;
            cur.trackDeg = fresh.trackDeg;
            cur.progress = fresh.progress;
            if (cur.originIata.isEmpty() && !fresh.originIata.isEmpty()) {
              cur.flight = fresh.flight;
              cur.airlineIcao = fresh.airlineIcao;
              cur.airlineName = fresh.airlineName;
              cur.originIata = fresh.originIata;
              cur.destIata = fresh.destIata;
              cur.originCity = fresh.originCity;
              cur.destCity = fresh.destCity;
              if (cur.aircraftType.isEmpty()) cur.aircraftType = fresh.aircraftType;
              if (cur.registration.isEmpty()) cur.registration = fresh.registration;
            }
            break;
          }
        }
      }
      _pendingNearby = std::move(enriched);
      _hasPendingNearby = true;
    }
    xSemaphoreGive(_mutex);
  }
}

void FlightApp::mapAeroApiFlight(JsonObjectConst f, const String& fallbackDate, TrackedFlight& out) {
  String identIata = f["ident_iata"] | "";
  String ident = f["ident"] | "";
  String identIcao = f["ident_icao"] | "";
  identIata.trim(); identIata.toUpperCase();
  ident.trim(); ident.toUpperCase();
  identIcao.trim(); identIcao.toUpperCase();
  if (identIata.isEmpty()) identIata = ident;
  if (identIcao.isEmpty()) identIcao = ident;

  String opIcao = f["operator_icao"] | "";
  if (opIcao.isEmpty()) opIcao = f["operator"] | "";
  if (opIcao.isEmpty() && identIcao.length() >= 3) opIcao = identIcao.substring(0, 3);
  opIcao.trim(); opIcao.toUpperCase();

  String orig = f["origin"]["code_iata"] | (f["origin"]["code_icao"] | "");
  String dest = f["destination"]["code_iata"] | (f["destination"]["code_icao"] | "");
  orig.trim(); orig.toUpperCase();
  dest.trim(); dest.toUpperCase();

  out = TrackedFlight{};
  out.active = true;
  out.source = TrackedSource::AEROAPI;
  out.faFlightId = f["fa_flight_id"] | "";
  out.flight = !identIata.isEmpty() ? identIata : identIcao;
  out.callsign = !identIcao.isEmpty() ? identIcao : identIata;
  out.airlineIcao = FlightGeo::resolveLogoIcao(opIcao);
  out.airlineName = f["operator"] | opIcao;
  out.airlineName.trim();
  out.aircraftType = f["aircraft_type"] | "";
  out.aircraftType.trim(); out.aircraftType.toUpperCase();
  out.registration = f["registration"] | "";
  out.registration.trim(); out.registration.toUpperCase();
  out.originIata = orig;
  out.destIata = dest;

  if (!FlightGeo::lookupBuiltInAirport(orig, out.originCity, out.origLat, out.origLon)) {
    String c = f["origin"]["city"] | orig;
    c.trim();
    out.originCity = {c, c};
  }
  if (!FlightGeo::lookupBuiltInAirport(dest, out.destCity, out.destLat, out.destLon)) {
    String c = f["destination"]["city"] | dest;
    c.trim();
    out.destCity = {c, c};
  }

  String actualOn = f["actual_on"] | "";
  String actualOff = f["actual_off"] | "";
  long depDelay = f["departure_delay"] | 0L;
  if (!actualOn.isEmpty()) {
    out.status = TrackedStatus::LANDED;
  } else if (!actualOff.isEmpty()) {
    out.status = TrackedStatus::IN_AIR;
  } else if (depDelay >= 600L) {
    out.status = TrackedStatus::DELAYED;
  } else {
    out.status = TrackedStatus::SCHEDULED;
  }

  String schedOutIso = f["scheduled_out"] | (f["scheduled_off"] | "");
  String estOutIso = f["estimated_out"] | (f["estimated_off"] | "");
  String etaIso = f["estimated_in"] | (f["estimated_on"] | (f["scheduled_in"] | (f["scheduled_on"] | "")));
  String actOnIso = f["actual_on"] | (f["actual_in"] | "");

  out.flightDate = (schedOutIso.length() >= 10) ? schedOutIso.substring(0, 10) : fallbackDate;
  out.scheduledDepHhmm = FlightGeo::isoToLocalHhmm(schedOutIso);
  if (out.scheduledDepHhmm.isEmpty()) out.scheduledDepHhmm = "--:--";
  out.estimatedDepHhmm = FlightGeo::isoToLocalHhmm(estOutIso);
  if (out.estimatedDepHhmm.isEmpty()) out.estimatedDepHhmm = out.scheduledDepHhmm;
  out.etaHhmm = FlightGeo::isoToLocalHhmm(etaIso);
  if (out.etaHhmm.isEmpty()) out.etaHhmm = "--:--";
  out.landedHhmm = FlightGeo::isoToLocalHhmm(actOnIso);
  if (out.landedHhmm.isEmpty()) out.landedHhmm = out.etaHhmm;
  if (out.status == TrackedStatus::LANDED) out.landedAtMs = millis();

  JsonObjectConst lastPos = f["last_position"].as<JsonObjectConst>();
  if (!lastPos.isNull()) {
    double altHundFt = lastPos["altitude"] | 0.0;
    double gsKt = lastPos["groundspeed"] | 0.0;
    out.altM = static_cast<uint32_t>(max(0L, lround(altHundFt * 100.0 * 0.3048)));
    out.speedKmh = static_cast<uint16_t>(max(0L, lround(gsKt * 1.852)));
    if (!lastPos["heading"].isNull()) {
      out.trackDeg = static_cast<int16_t>((lround(lastPos["heading"].as<double>()) % 360 + 360) % 360);
    }
  }
  if (!f["progress_percent"].isNull()) {
    float p = f["progress_percent"].as<float>() / 100.0f;
    out.progress = constrain(p, 0.02f, 0.98f);
  } else if (out.status == TrackedStatus::IN_AIR) {
    out.progress = 0.5f;
  }
}

bool FlightApp::resolveOpenLiveFlight(const String& query, const String& date, TrackedFlight& out) {
  String q = FlightGeo::normalizeIdent(query);
  if (q.isEmpty()) return false;
  String normDate = (date.length() == 10) ? date : FlightGeo::todayIsoDate();

  String flightLabel = q;
  String icaoCallsign = q;
  String airlineIcao = (q.length() >= 3 && isalpha(static_cast<unsigned char>(q[0])) &&
                        isalpha(static_cast<unsigned char>(q[1])) && isalpha(static_cast<unsigned char>(q[2])))
    ? q.substring(0, 3) : "";
  String airlineName;
  std::vector<RouteCandidate> candidates;

  // A. Query adsbdb directly by ident
  String body;
  int httpCode = 0;
  if (httpGetJson("https://api.adsbdb.com/v0/callsign/" + urlEncode(q), body, httpCode, nullptr, nullptr, 4500)) {
    JsonDocument doc;
    if (deserializeJson(doc, body) == DeserializationError::Ok) {
      JsonObjectConst route = doc["response"]["flightroute"].as<JsonObjectConst>();
      if (!route.isNull()) {
        String ciata = route["callsign_iata"] | "";
        String cicao = route["callsign_icao"] | "";
        String aicao = route["airline"]["icao"] | "";
        String aname = route["airline"]["name"] | "";
        if (!ciata.isEmpty()) {
          ciata.trim();
          ciata.toUpperCase();
          if (isPureNumericIataFlight(ciata)) flightLabel = ciata;
        }
        if (!cicao.isEmpty()) { cicao.trim(); cicao.toUpperCase(); icaoCallsign = cicao; }
        if (!aicao.isEmpty()) { aicao.trim(); aicao.toUpperCase(); airlineIcao = aicao; }
        if (!aname.isEmpty()) { aname.trim(); airlineName = aname; }

        String orig = route["origin"]["iata_code"] | "";
        String dest = route["destination"]["iata_code"] | "";
        orig.trim(); orig.toUpperCase();
        dest.trim(); dest.toUpperCase();
        if (!orig.isEmpty() && !dest.isEmpty()) {
          RouteCandidate rc;
          rc.originIata = orig;
          rc.destIata = dest;
          if (!FlightGeo::lookupBuiltInAirport(orig, rc.originCity, rc.origLat, rc.origLon)) {
            String m = route["origin"]["municipality"] | orig;
            m.trim();
            rc.originCity = {m, m};
            rc.origLat = route["origin"]["latitude"] | NAN;
            rc.origLon = route["origin"]["longitude"] | NAN;
          } else {
            if (!route["origin"]["latitude"].isNull()) rc.origLat = route["origin"]["latitude"].as<double>();
            if (!route["origin"]["longitude"].isNull()) rc.origLon = route["origin"]["longitude"].as<double>();
          }
          if (!FlightGeo::lookupBuiltInAirport(dest, rc.destCity, rc.destLat, rc.destLon)) {
            String m = route["destination"]["municipality"] | dest;
            m.trim();
            rc.destCity = {m, m};
            rc.destLat = route["destination"]["latitude"] | NAN;
            rc.destLon = route["destination"]["longitude"] | NAN;
          } else {
            if (!route["destination"]["latitude"].isNull()) rc.destLat = route["destination"]["latitude"].as<double>();
            if (!route["destination"]["longitude"].isNull()) rc.destLon = route["destination"]["longitude"].as<double>();
          }
          candidates.push_back(rc);
        }
      }
    }
  }

  // B. Cross-check hexdb route
  String routeKeys[2] = {icaoCallsign, (q != icaoCallsign) ? q : String("")};
  for (const String& rk : routeKeys) {
    if (rk.isEmpty()) continue;
    if (httpGetJson("https://hexdb.io/api/v1/route/iata/" + urlEncode(rk), body, httpCode, nullptr, nullptr, 4000)) {
      JsonDocument doc;
      if (deserializeJson(doc, body) == DeserializationError::Ok) {
        String rawRoute = doc["route"] | "";
        rawRoute.trim();
        rawRoute.toUpperCase();
        if (rawRoute.indexOf('-') > 0) {
          std::vector<String> codes;
          int start = 0;
          while (start < static_cast<int>(rawRoute.length())) {
            int next = rawRoute.indexOf('-', start);
            if (next < 0) next = rawRoute.length();
            String part = rawRoute.substring(start, next);
            part.trim();
            if (!part.isEmpty()) codes.push_back(part);
            start = next + 1;
          }
          for (size_t i = 0; i + 1 < codes.size(); i++) {
            const String& orig = codes[i];
            const String& dest = codes[i + 1];
            bool dup = false;
            for (const auto& existing : candidates) {
              if (existing.originIata == orig && existing.destIata == dest) { dup = true; break; }
            }
            if (dup) continue;
            RouteCandidate rc;
            rc.originIata = orig;
            rc.destIata = dest;
            resolveAirportMeta(orig, rc.originCity, rc.origLat, rc.origLon);
            resolveAirportMeta(dest, rc.destCity, rc.destLat, rc.destLon);
            candidates.push_back(rc);
          }
          break;
        }
      }
    }
  }

  // C. Live ADS-B callsign check
  JsonDocument acDoc;
  bool foundAdsb = fetchLiveCallsignAdsb(icaoCallsign, acDoc);
  if (!foundAdsb && q != icaoCallsign) {
    foundAdsb = fetchLiveCallsignAdsb(q, acDoc);
  }

  if (!foundAdsb && candidates.empty() && airlineName.isEmpty()) {
    return false;
  }

  if (airlineIcao.isEmpty() && icaoCallsign.length() >= 3 && isalpha(static_cast<unsigned char>(icaoCallsign[0]))) {
    airlineIcao = icaoCallsign.substring(0, 3);
  }
  if (airlineName.isEmpty() && airlineIcao.length() == 3) {
    airlineName = resolveAirlineNameByIcao(airlineIcao);
  }

  bool isAirborne = false;
  double acLat = NAN, acLon = NAN;
  int16_t trackDeg = -1;
  uint32_t altM = 0;
  uint16_t speedKmh = 0;
  String liveCallsign = icaoCallsign;
  String liveReg;
  String liveType;

  if (foundAdsb) {
    JsonObjectConst ac = acDoc.as<JsonObjectConst>();
    bool onGround = ac["alt_baro"].is<const char*>() && String(ac["alt_baro"].as<const char*>()) == "ground";
    if (!onGround && !ac["lat"].isNull() && !ac["lon"].isNull()) {
      isAirborne = true;
      acLat = ac["lat"].as<double>();
      acLon = ac["lon"].as<double>();
      long altFt = ac["alt_baro"].is<long>() ? ac["alt_baro"].as<long>() : (ac["alt_geom"] | 0L);
      double gsKt = ac["gs"] | 0.0;
      altM = static_cast<uint32_t>(max(0L, lround(static_cast<double>(altFt) * 0.3048)));
      speedKmh = static_cast<uint16_t>(max(0L, lround(gsKt * 1.852)));
      if (!ac["track"].isNull()) {
        trackDeg = static_cast<int16_t>((lround(ac["track"].as<double>()) % 360 + 360) % 360);
      }
    }
    String f = ac["flight"] | "";
    String r = ac["r"] | "";
    String t = ac["t"] | "";
    f.trim(); f.toUpperCase();
    r.trim(); r.toUpperCase();
    t.trim(); t.toUpperCase();
    if (!f.isEmpty()) liveCallsign = f;
    liveReg = r;
    liveType = t;
  }

  RouteCandidate best;
  bool hasBest = false;
  if (isAirborne) {
    hasBest = pickBestRouteForPosition(candidates, acLat, acLon, trackDeg, best);
  } else if (!candidates.empty()) {
    best = candidates[0];
    hasBest = true;
  }

  out = TrackedFlight{};
  out.active = true;
  out.source = TrackedSource::OPEN_LIVE;
  out.status = isAirborne ? TrackedStatus::IN_AIR : TrackedStatus::SCHEDULED;
  out.flight = flightLabel;
  out.callsign = liveCallsign;
  out.airlineIcao = FlightGeo::resolveLogoIcao(airlineIcao);
  out.airlineName = !airlineName.isEmpty() ? airlineName : airlineIcao;
  out.aircraftType = liveType;
  out.registration = liveReg;
  out.flightDate = normDate;
  out.candidateRoutes = std::move(candidates);

  if (hasBest) {
    out.originIata = best.originIata;
    out.destIata = best.destIata;
    out.originCity = best.originCity;
    out.destCity = best.destCity;
    out.origLat = best.origLat;
    out.origLon = best.origLon;
    out.destLat = best.destLat;
    out.destLon = best.destLon;
  }

  if (isAirborne) {
    uint32_t nowMs = millis();
    out.altM = altM;
    out.speedKmh = speedKmh;
    out.trackDeg = trackDeg;
    out.progress = FlightGeo::computeProgress(out.origLat, out.origLon, out.destLat, out.destLon, acLat, acLon);
    out.etaHhmm = FlightGeo::estimateEtaHhmm(acLat, acLon, out.destLat, out.destLon, speedKmh);
    out.lastSeenMs = nowMs;
    out.lastAltM = altM;
    if (isfinite(out.destLat) && isfinite(out.destLon)) {
      out.lastDestDistKm = FlightGeo::haversineKm(acLat, acLon, out.destLat, out.destLon);
    }
  }
  return true;
}

FlightSearchResponse FlightApp::executeSearchOnWorker(const FlightSearchParams& params) {
  FlightSearchResponse res;
  FlightAppConfig cfgCopy;
  bool clearCache = false;
  if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    cfgCopy = _cfg;
    clearCache = _clearRouteCache;
    _clearRouteCache = false;
    xSemaphoreGive(_mutex);
  }
  if (clearCache) {
    _routeCache.clear();
    _aeroNearbyBackoffUntilMs = 0;
  }

  String normDate = (params.date.length() == 10) ? params.date : FlightGeo::todayIsoDate();

  if (!cfgCopy.aeroApiKey.isEmpty()) {
    const char* key = cfgCopy.aeroApiKey.c_str();
    if (params.byRoute) {
      String orig = FlightGeo::normalizeIdent(params.origin);
      String dest = FlightGeo::normalizeIdent(params.destination);
      if (orig.isEmpty() || dest.isEmpty()) {
        res.httpCode = 400;
        res.error = "Origin and destination are required";
        return res;
      }
      String url = "https://aeroapi.flightaware.com/aeroapi/schedules/" + normDate + "T00:00:00Z/" + normDate +
                   "T23:59:59Z?origin=" + urlEncode(orig) + "&destination=" + urlEncode(dest) + "&max_pages=1";
      String body;
      int code = 0;
      if (!httpGetJson(url, body, code, key, nullptr, 7000)) {
        res.httpCode = (code > 0) ? 502 : 503;
        res.error = "Flight API error: HTTP " + String(code);
        return res;
      }
      JsonDocument doc;
      if (deserializeJson(doc, body) == DeserializationError::Ok && doc["scheduled"].is<JsonArray>()) {
        JsonArray arr = doc["scheduled"].as<JsonArray>();
        for (size_t i = 0; i < arr.size() && i < 10; i++) {
          JsonObject s = arr[i];
          TrackedFlight item;
          item.source = TrackedSource::AEROAPI;
          item.status = TrackedStatus::SCHEDULED;
          item.faFlightId = s["fa_flight_id"] | "";
          String iata = s["ident_iata"] | (s["ident"] | "");
          String icao = s["ident_icao"] | iata;
          iata.trim(); iata.toUpperCase();
          icao.trim(); icao.toUpperCase();
          item.flight = iata;
          item.callsign = icao;
          String op = (icao.length() >= 3) ? icao.substring(0, 3) : String("");
          item.airlineIcao = FlightGeo::resolveLogoIcao(op);
          item.airlineName = op;
          item.aircraftType = s["aircraft_type"] | "";
          item.aircraftType.trim(); item.aircraftType.toUpperCase();
          item.originIata = s["origin_iata"] | (s["origin"] | orig);
          item.destIata = s["destination_iata"] | (s["destination"] | dest);
          item.originIata.trim(); item.originIata.toUpperCase();
          item.destIata.trim(); item.destIata.toUpperCase();
          if (!FlightGeo::lookupBuiltInAirport(item.originIata, item.originCity, item.origLat, item.origLon)) {
            item.originCity = {item.originIata, item.originIata};
          }
          if (!FlightGeo::lookupBuiltInAirport(item.destIata, item.destCity, item.destLat, item.destLon)) {
            item.destCity = {item.destIata, item.destIata};
          }
          item.flightDate = normDate;
          item.scheduledDepHhmm = FlightGeo::isoToLocalHhmm(s["scheduled_out"] | "");
          if (item.scheduledDepHhmm.isEmpty()) item.scheduledDepHhmm = "--:--";
          item.estimatedDepHhmm = item.scheduledDepHhmm;
          item.etaHhmm = FlightGeo::isoToLocalHhmm(s["scheduled_in"] | "");
          if (item.etaHhmm.isEmpty()) item.etaHhmm = "--:--";
          res.flights.push_back(item);
        }
      }
      if (res.flights.empty()) {
        res.httpCode = 404;
        res.error = "No matching flights found for this date";
        return res;
      }
      res.ok = true;
      res.httpCode = 200;
      return res;
    }

    // AeroAPI search by Flight # (without narrow UTC window; retry ICAO via adsbdb on empty)
    String ident = FlightGeo::normalizeIdent(params.query);
    if (ident.isEmpty()) {
      res.httpCode = 400;
      res.error = "Flight number is required";
      return res;
    }

    auto queryAero = [&](const String& id, JsonDocument& outDoc, int& outCode) -> bool {
      String url = "https://aeroapi.flightaware.com/aeroapi/flights/" + urlEncode(id) + "?max_pages=1";
      String body;
      if (!httpGetJson(url, body, outCode, key, nullptr, 7000)) return false;
      return deserializeJson(outDoc, body) == DeserializationError::Ok;
    };

    JsonDocument doc;
    int code = 0;
    if (!queryAero(ident, doc, code)) {
      res.httpCode = 502;
      res.error = "Flight API error: HTTP " + String(code);
      return res;
    }
    JsonArray arr = doc["flights"].as<JsonArray>();
    if (arr.isNull() || arr.size() == 0) {
      String dbBody;
      int dbCode = 0;
      if (httpGetJson("https://api.adsbdb.com/v0/callsign/" + urlEncode(ident), dbBody, dbCode, nullptr, nullptr, 3500)) {
        JsonDocument dbDoc;
        if (deserializeJson(dbDoc, dbBody) == DeserializationError::Ok) {
          String icao = dbDoc["response"]["flightroute"]["callsign_icao"] | "";
          icao = FlightGeo::normalizeIdent(icao);
          if (!icao.isEmpty() && icao != ident) {
            if (!queryAero(icao, doc, code)) {
              res.httpCode = 502;
              res.error = "Flight API error: HTTP " + String(code);
              return res;
            }
            arr = doc["flights"].as<JsonArray>();
          }
        }
      }
    }

    if (!arr.isNull() && arr.size() > 0) {
      std::vector<TrackedFlight> allMapped;
      std::vector<TrackedFlight> dateMatched;
      for (size_t i = 0; i < arr.size() && i < 10; i++) {
        TrackedFlight tf;
        mapAeroApiFlight(arr[i].as<JsonObjectConst>(), normDate, tf);
        if (tf.flightDate == normDate) dateMatched.push_back(tf);
        if (allMapped.size() < 5) allMapped.push_back(tf);
      }
      res.flights = !dateMatched.empty() ? std::move(dateMatched) : std::move(allMapped);
    }

    if (res.flights.empty()) {
      res.httpCode = 404;
      res.error = "No matching flights found for this date";
      return res;
    }
    res.ok = true;
    res.httpCode = 200;
    return res;
  }

  // Free Open-API Mode (no AeroAPI key configured)
  if (params.byRoute) {
    res.httpCode = 404;
    res.error = "Add a FlightAware AeroAPI key in Flights settings for live route search, or search by Flight # directly.";
    return res;
  }

  TrackedFlight liveMatch;
  if (resolveOpenLiveFlight(params.query, normDate, liveMatch)) {
    res.ok = true;
    res.httpCode = 200;
    res.flights.push_back(liveMatch);
    return res;
  }

  res.httpCode = 404;
  res.error = "Flight not found for this date";
  return res;
}

void FlightApp::refreshTrackedFlightOnWorker(uint32_t nowMs) {
  TrackedFlight tfCopy;
  FlightAppConfig cfgCopy;
  if (xSemaphoreTake(_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    tfCopy = _tracked;
    cfgCopy = _cfg;
    xSemaphoreGive(_mutex);
  }
  if (!tfCopy.active) return;

  if (tfCopy.status == TrackedStatus::LANDED) {
    if (tfCopy.landedAtMs > 0 && (nowMs - tfCopy.landedAtMs) >= LANDED_DISPLAY_MS) {
      stopTracking();
    }
    return;
  }

  if (tfCopy.source == TrackedSource::OPEN_LIVE) {
    uint32_t intervalMs = (tfCopy.status == TrackedStatus::IN_AIR) ? 20000UL : 30000UL;
    if (_lastTrackedAdsbPollMs > 0 && (nowMs - _lastTrackedAdsbPollMs) < intervalMs) {
      return;
    }
    _lastTrackedAdsbPollMs = nowMs;

    JsonDocument acDoc;
    bool found = fetchLiveTrackedAdsb(
      tfCopy.liveCallsign,
      !tfCopy.callsign.isEmpty() ? tfCopy.callsign : tfCopy.flight,
      tfCopy.registration,
      acDoc
    );
    if (found) {
      JsonObjectConst ac = acDoc.as<JsonObjectConst>();
      String fCs = ac["flight"] | "";
      fCs.trim();
      fCs.toUpperCase();
      if (!fCs.isEmpty()) tfCopy.liveCallsign = fCs;
      if (!ac["lat"].isNull() && !ac["lon"].isNull()) {
        double acLat = ac["lat"].as<double>();
        double acLon = ac["lon"].as<double>();
        bool onGround = ac["alt_baro"].is<const char*>() && String(ac["alt_baro"].as<const char*>()) == "ground";
        double distToDest = (isfinite(tfCopy.destLat) && isfinite(tfCopy.destLon))
          ? FlightGeo::haversineKm(acLat, acLon, tfCopy.destLat, tfCopy.destLon)
          : NAN;

        if (onGround && tfCopy.status == TrackedStatus::IN_AIR && (!isfinite(distToDest) || distToDest < 35.0)) {
          tfCopy.status = TrackedStatus::LANDED;
          tfCopy.landedAtMs = nowMs;
          tfCopy.landedHhmm = FlightGeo::currentLocalHhmm();
          tfCopy.progress = 1.0f;
        } else if (!onGround) {
          int16_t trk = ac["track"].isNull() ? tfCopy.trackDeg : static_cast<int16_t>((lround(ac["track"].as<double>()) % 360 + 360) % 360);
          if (tfCopy.status == TrackedStatus::SCHEDULED && !tfCopy.candidateRoutes.empty()) {
            RouteCandidate best;
            if (pickBestRouteForPosition(tfCopy.candidateRoutes, acLat, acLon, trk, best)) {
              tfCopy.originIata = best.originIata;
              tfCopy.destIata = best.destIata;
              tfCopy.originCity = best.originCity;
              tfCopy.destCity = best.destCity;
              tfCopy.origLat = best.origLat;
              tfCopy.origLon = best.origLon;
              tfCopy.destLat = best.destLat;
              tfCopy.destLon = best.destLon;
            }
          }
          tfCopy.status = TrackedStatus::IN_AIR;
          long altFt = ac["alt_baro"].is<long>() ? ac["alt_baro"].as<long>() : (ac["alt_geom"] | 0L);
          double gsKt = ac["gs"] | 0.0;
          tfCopy.altM = static_cast<uint32_t>(max(0L, lround(static_cast<double>(altFt) * 0.3048)));
          tfCopy.speedKmh = static_cast<uint16_t>(max(0L, lround(gsKt * 1.852)));
          tfCopy.trackDeg = trk;
          String r = ac["r"] | ""; r.trim(); r.toUpperCase();
          String t = ac["t"] | ""; t.trim(); t.toUpperCase();
          if (!r.isEmpty()) tfCopy.registration = r;
          if (!t.isEmpty()) tfCopy.aircraftType = t;
          float p = FlightGeo::computeProgress(tfCopy.origLat, tfCopy.origLon, tfCopy.destLat, tfCopy.destLon, acLat, acLon);
          if (p >= 0.0f) tfCopy.progress = p;
          String eta = FlightGeo::estimateEtaHhmm(acLat, acLon, tfCopy.destLat, tfCopy.destLon, tfCopy.speedKmh);
          if (eta != "--:--") tfCopy.etaHhmm = eta;
          tfCopy.lastSeenMs = nowMs;
          tfCopy.lastAltM = tfCopy.altM;
          tfCopy.lastDestDistKm = distToDest;
        }
      }
    } else if (tfCopy.status == TrackedStatus::IN_AIR &&
               tfCopy.lastSeenMs > 0 &&
               (nowMs - tfCopy.lastSeenMs) > 90000UL &&
               isfinite(tfCopy.lastDestDistKm) &&
               tfCopy.lastDestDistKm < 35.0 &&
               tfCopy.lastAltM < 1800) {
      tfCopy.status = TrackedStatus::LANDED;
      tfCopy.landedAtMs = nowMs;
      tfCopy.landedHhmm = FlightGeo::currentLocalHhmm();
      tfCopy.progress = 1.0f;
    }

    if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
      if (_tracked.active) _tracked = tfCopy;
      xSemaphoreGive(_mutex);
    }
    return;
  }

  // Hybrid AeroAPI polling
  if (cfgCopy.aeroApiKey.isEmpty()) return;

  uint32_t aeroIntervalMs = 10UL * 60UL * 1000UL;
  if (tfCopy.status == TrackedStatus::IN_AIR) {
    bool liveAdsbFresh = tfCopy.lastSeenMs > 0 && (nowMs - tfCopy.lastSeenMs) < 120000UL;
    if (liveAdsbFresh) {
      aeroIntervalMs = (tfCopy.progress >= 0.85f) ? (10UL * 60UL * 1000UL) : (30UL * 60UL * 1000UL);
    } else {
      aeroIntervalMs = (tfCopy.progress >= 0.85f) ? (3UL * 60UL * 1000UL) : (15UL * 60UL * 1000UL);
    }
  }
  bool shouldPollAero = (tfCopy.lastAeroApiPollMs == 0) || ((nowMs - tfCopy.lastAeroApiPollMs) >= aeroIntervalMs);
  bool shouldPollAdsb = (tfCopy.status == TrackedStatus::IN_AIR) &&
                        (_lastTrackedAdsbPollMs == 0 || (nowMs - _lastTrackedAdsbPollMs) >= 20000UL);
  if (!shouldPollAero && !shouldPollAdsb) return;

  if (shouldPollAero) {
    tfCopy.lastAeroApiPollMs = nowMs;
    String ident = !tfCopy.callsign.isEmpty() ? tfCopy.callsign : tfCopy.flight;
    String url = "https://aeroapi.flightaware.com/aeroapi/flights/" + urlEncode(ident) + "?max_pages=1";
    String body;
    int code = 0;
    if (httpGetJson(url, body, code, cfgCopy.aeroApiKey.c_str(), nullptr, 7000)) {
      JsonDocument doc;
      if (deserializeJson(doc, body) == DeserializationError::Ok && doc["flights"].is<JsonArray>()) {
        JsonArray arr = doc["flights"].as<JsonArray>();
        JsonObjectConst match;
        for (JsonObjectConst f : arr) {
          if (!tfCopy.faFlightId.isEmpty() && String(f["fa_flight_id"] | "") == tfCopy.faFlightId) {
            match = f;
            break;
          }
        }
        if (match.isNull() && arr.size() > 0) match = arr[0].as<JsonObjectConst>();
        if (!match.isNull()) {
          uint32_t prevLandedAt = tfCopy.landedAtMs;
          uint32_t prevAltM = tfCopy.altM;
          uint16_t prevSpeedKmh = tfCopy.speedKmh;
          int16_t prevTrackDeg = tfCopy.trackDeg;
          float prevProgress = tfCopy.progress;
          String prevLiveCallsign = tfCopy.liveCallsign;
          mapAeroApiFlight(match, tfCopy.flightDate, tfCopy);
          tfCopy.liveCallsign = prevLiveCallsign;
          if (tfCopy.altM == 0 && prevAltM > 0) tfCopy.altM = prevAltM;
          if (tfCopy.speedKmh == 0 && prevSpeedKmh > 0) tfCopy.speedKmh = prevSpeedKmh;
          if (tfCopy.trackDeg < 0 && prevTrackDeg >= 0) tfCopy.trackDeg = prevTrackDeg;
          if (tfCopy.progress < 0.0f && prevProgress >= 0.0f) tfCopy.progress = prevProgress;
          tfCopy.lastAeroApiPollMs = nowMs;
          if (tfCopy.status == TrackedStatus::LANDED) {
            tfCopy.landedAtMs = (prevLandedAt > 0) ? prevLandedAt : nowMs;
          }
        }
      }
    }
  }

  if (shouldPollAdsb && tfCopy.status == TrackedStatus::IN_AIR &&
      (!tfCopy.liveCallsign.isEmpty() || !tfCopy.callsign.isEmpty() || !tfCopy.registration.isEmpty())) {
    _lastTrackedAdsbPollMs = nowMs;
    JsonDocument acDoc;
    if (fetchLiveTrackedAdsb(tfCopy.liveCallsign, tfCopy.callsign, tfCopy.registration, acDoc)) {
      JsonObjectConst ac = acDoc.as<JsonObjectConst>();
      String fCs = ac["flight"] | "";
      fCs.trim();
      fCs.toUpperCase();
      if (!fCs.isEmpty()) tfCopy.liveCallsign = fCs;
      if (!ac["lat"].isNull() && !ac["lon"].isNull()) {
        double acLat = ac["lat"].as<double>();
        double acLon = ac["lon"].as<double>();
        long altFt = ac["alt_baro"].is<long>() ? ac["alt_baro"].as<long>() : (ac["alt_geom"] | 0L);
        double gsKt = ac["gs"] | 0.0;
        tfCopy.altM = static_cast<uint32_t>(max(0L, lround(static_cast<double>(altFt) * 0.3048)));
        tfCopy.speedKmh = static_cast<uint16_t>(max(0L, lround(gsKt * 1.852)));
        if (!ac["track"].isNull()) {
          tfCopy.trackDeg = static_cast<int16_t>((lround(ac["track"].as<double>()) % 360 + 360) % 360);
        }
        float p = FlightGeo::computeProgress(tfCopy.origLat, tfCopy.origLon, tfCopy.destLat, tfCopy.destLon, acLat, acLon);
        if (p >= 0.0f) tfCopy.progress = p;
      }
    }
  }

  if (xSemaphoreTake(_mutex, portMAX_DELAY) == pdTRUE) {
    if (_tracked.active) _tracked = tfCopy;
    xSemaphoreGive(_mutex);
  }
}

const uint16_t* FlightApp::loadLogoPixels(const String& icao) {
  String key = icao;
  key.trim();
  key.toUpperCase();
  if (key.isEmpty()) key = "GENERIC";

  for (const auto& slot : _logoCache) {
    if (slot.valid && slot.icao == key) {
      return slot.pixels;
    }
  }

  LogoSlot& slot = _logoCache[_logoNextSlot];
  _logoNextSlot = (_logoNextSlot + 1) & 1;

  String path = "/logos/" + key + ".bin";
  fs::File f = LittleFS.open(path, "r");
  if (!f || f.size() != 2048) {
    if (f) f.close();
    f = LittleFS.open("/logos/GENERIC.bin", "r");
  }
  if (f && f.size() == 2048) {
    f.read(reinterpret_cast<uint8_t*>(slot.pixels), 2048);
    f.close();
    slot.icao = key;
    slot.valid = true;
    return slot.pixels;
  }
  if (f) f.close();
  slot.valid = false;
  return nullptr;
}

void FlightApp::drawFlightTopRight(
  DisplayEngine& display,
  const String& flightOrCallsign,
  const String& reg,
  const String& originIata,
  const String& destIata,
  const LocalizedCity& origCity,
  const LocalizedCity& destCity,
  const String& airlineName,
  uint8_t maxLabelLen,
  const AppContext& ctx,
  uint16_t textMain,
  uint16_t accent,
  uint16_t planeCol
) {
  String flightLabel = flightOrCallsign.substring(0, min<size_t>(flightOrCallsign.length(), maxLabelLen));
  String regTrim = reg;
  regTrim.trim();
  bool hasRoute = !originIata.isEmpty() && !destIata.isEmpty();
  bool hasDistinctReg = !hasRoute && !regTrim.isEmpty() &&
                        (FlightGeo::normalizeIdent(regTrim) != FlightGeo::normalizeIdent(flightLabel));

  uint32_t nowMs = millis();

  if (hasRoute) {
    display.drawTextSmall(38, 10, flightLabel.c_str(), textMain, 0);
    display.drawTextSmall(38, 21, originIata.c_str(), textMain, 0);
    display.drawRightPlaneIcon(59, 13, planeCol);
    display.drawTextSmall(73, 21, destIata.c_str(), textMain, 0);

    String oc = origCity.forLang(ctx.lang);
    String dc = destCity.forLang(ctx.lang);
    if (oc.isEmpty()) oc = originIata;
    if (dc.isEmpty()) dc = destIata;
    String cityLine = oc + " - " + dc;
    display.drawScrollingTextSmall(38, 32, 88, cityLine.c_str(), accent, nowMs);
  } else if (hasDistinctReg) {
    display.drawTextSmall(38, 10, flightLabel.c_str(), textMain, 0);
    String regShort = regTrim.substring(0, min<size_t>(regTrim.length(), 14));
    display.drawTextSmall(38, 21, regShort.c_str(), textMain, 0);
    String sub = !airlineName.isEmpty() ? airlineName : String(ctx.lang == Language::CA ? "VOL PRIVAT" : "PRIVATE FLIGHT");
    display.drawScrollingTextSmall(38, 32, 88, sub.c_str(), accent, nowMs);
  } else {
    String hero = flightLabel.isEmpty() ? String("FLIGHT") : flightLabel;
    display.drawTextSmall(38, 13, hero.c_str(), textMain, 0);
    String sub = !airlineName.isEmpty() ? airlineName : String(ctx.lang == Language::CA ? "VOL PRIVAT" : "PRIVATE FLIGHT");
    display.drawScrollingTextSmall(38, 26, 88, sub.c_str(), accent, nowMs);
  }
}

void FlightApp::render(DisplayEngine& display, const AppContext& ctx) {
  uint32_t nowMs = millis();
  FlightAppConfig cfgCopy;
  NearbyAircraft ac;
  bool hasAircraft = false;
  size_t currentIndex = 0;
  size_t totalCount = 0;

  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
    cfgCopy = _cfg;
    uint32_t intervalMs = static_cast<uint32_t>(max<uint8_t>(4, cfgCopy.cycleIntervalS)) * 1000UL;
    if (_nearby.empty()) {
      if (_hasPendingNearby) {
        _nearby = std::move(_pendingNearby);
        _hasPendingNearby = false;
        _nearbyIndex = 0;
        _nearbySlideStartMs = nowMs;
      }
    } else {
      if (_nearbySlideStartMs == 0) {
        _nearbySlideStartMs = nowMs;
      } else if ((nowMs - _nearbySlideStartMs) >= intervalMs) {
        _nearbySlideStartMs = nowMs;
        if (_nearbyIndex + 1 < _nearby.size()) {
          _nearbyIndex++;
          if (_nearbyIndex + 1 == _nearby.size()) {
            _cycleEndPollRequested = true;
          }
        } else {
          if (_hasPendingNearby) {
            _nearby = std::move(_pendingNearby);
            _hasPendingNearby = false;
          }
          _nearbyIndex = 0;
        }
      }
    }
    if (!_nearby.empty()) {
      if (_nearbyIndex >= _nearby.size()) _nearbyIndex = 0;
      totalCount = _nearby.size();
      currentIndex = _nearbyIndex;
      ac = _nearby[currentIndex];
      hasAircraft = true;
    }
    xSemaphoreGive(_mutex);
  }

  uint16_t textMain = ctx.isDimmedNightMode ? DisplayEngine::color565(203, 213, 225) : DisplayEngine::color565(255, 255, 255);
  uint16_t accent = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(56, 189, 248);
  uint16_t amber = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(251, 191, 36);
  uint16_t muted = DisplayEngine::color565(100, 116, 139);

  if (!hasAircraft) {
    if (_fallbackClock != nullptr) {
      _fallbackClock->render(display, ctx);
      return;
    }
    char hm[8] = "--:--";
    if (ctx.time.valid) snprintf(hm, sizeof(hm), "%02d:%02d", ctx.time.hour, ctx.time.minute);
    display.drawTextClock(64, 35, hm, textMain, 1);
    const String& dateStr = (ctx.lang == Language::CA) ? ctx.time.dateCa : ctx.time.dateEn;
    display.drawTextSmall(64, 53, dateStr.c_str(), accent, 1);
    return;
  }

  if (const uint16_t* logo = loadLogoPixels(ac.airlineIcao)) {
    display.drawRgb565Bitmap(2, 2, 32, 32, logo);
  }

  if (totalCount > 1) {
    char badge[12];
    snprintf(badge, sizeof(badge), "%u/%u", static_cast<unsigned>(currentIndex + 1), static_cast<unsigned>(totalCount));
    int16_t badgeX = ctx.wifiConnected ? 126 : 113;
    display.drawTextSmall(badgeX, 10, badge, muted, 2);
  }

  String mainId = !ac.flight.isEmpty() ? ac.flight : ac.callsign;
  drawFlightTopRight(display, mainId, ac.registration, ac.originIata, ac.destIata,
                     ac.originCity, ac.destCity, ac.airlineName, 8, ctx, textMain, accent, amber);

  char row1[32];
  char row2[40];
  if (cfgCopy.useAviationUnits) {
    long altFt = lround(static_cast<double>(ac.altM) * 3.28084);
    long spdKt = lround(static_cast<double>(ac.speedKmh) / 1.852);
    float distNm = ac.distKm / 1.852f;
    snprintf(row1, sizeof(row1), "%ldft · %ldkt", altFt, spdKt);
    snprintf(row2, sizeof(row2), "%.1fnm", distNm);
  } else {
    snprintf(row1, sizeof(row1), "%lum · %ukm/h", static_cast<unsigned long>(ac.altM), static_cast<unsigned>(ac.speedKmh));
    snprintf(row2, sizeof(row2), "%.1fkm", ac.distKm);
  }
  const char* hdg = FlightGeo::headingToCardinal(ac.trackDeg, ctx.lang);
  if (hdg[0] != '\0') {
    strlcat(row2, " · ", sizeof(row2));
    strlcat(row2, hdg, sizeof(row2));
  }
  if (!ac.aircraftType.isEmpty()) {
    strlcat(row2, " · ", sizeof(row2));
    String tShort = ac.aircraftType.substring(0, 6);
    strlcat(row2, tShort.c_str(), sizeof(row2));
  }

  display.drawTextSmall(64, 47, row1, textMain, 1);
  display.drawTextSmall(64, 58, row2, DisplayEngine::color565(203, 213, 225), 1);

  if (cfgCopy.showProgressBar && ac.progress >= 0.0f) {
    float p = constrain(ac.progress, 0.0f, 1.0f);
    int16_t fillW = max<int16_t>(1, static_cast<int16_t>(lround(128.0f * p)));
    display.fillRect(0, 62, 128, 2, DisplayEngine::color565(30, 41, 59));
    display.fillRect(0, 62, fillW, 2, accent);
    display.fillRect(min<int16_t>(127, fillW), 62, 1, 2, DisplayEngine::color565(255, 255, 255));
  }
}

void FlightApp::renderTakeover(DisplayEngine& display, const AppContext& ctx) {
  TrackedFlight tf;
  bool valid = false;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
    tf = _tracked;
    valid = _tracked.active;
    xSemaphoreGive(_mutex);
  }
  if (!valid) return;

  if (tf.status == TrackedStatus::DELAYED) {
    renderTrackedDelayed(display, tf, ctx);
  } else if (tf.status == TrackedStatus::LANDED) {
    renderTrackedLanded(display, tf, ctx);
  } else if (tf.status == TrackedStatus::IN_AIR) {
    renderTrackedInAir(display, tf, ctx);
  }
}

void FlightApp::renderTrackedDelayed(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx) {
  uint16_t textMain = ctx.isDimmedNightMode ? DisplayEngine::color565(203, 213, 225) : DisplayEngine::color565(255, 255, 255);
  uint16_t accent = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(56, 189, 248);
  uint16_t amber = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(251, 191, 36);

  char hm[8] = "--:--";
  if (ctx.time.valid) snprintf(hm, sizeof(hm), "%02d:%02d", ctx.time.hour, ctx.time.minute);
  display.drawTextClock(64, 29, hm, textMain, 1);
  const String& dateStr = (ctx.lang == Language::CA) ? ctx.time.dateCa : ctx.time.dateEn;
  display.drawTextSmall(64, 43, dateStr.c_str(), accent, 1);

  String dep = !tf.estimatedDepHhmm.isEmpty() ? tf.estimatedDepHhmm : String("--:--");
  String msg = (ctx.lang == Language::CA)
    ? (tf.flight + " RETARDAT · Nova sortida " + dep)
    : (tf.flight + " DELAYED · New dep " + dep);
  if (display.measureTextSmall(msg.c_str()) <= 124) {
    display.drawTextSmall(64, 58, msg.c_str(), amber, 1);
  } else {
    display.drawScrollingTextSmall(2, 58, 124, msg.c_str(), amber, millis());
  }
}

void FlightApp::renderTrackedLanded(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx) {
  uint16_t textMain = ctx.isDimmedNightMode ? DisplayEngine::color565(203, 213, 225) : DisplayEngine::color565(255, 255, 255);
  uint16_t emerald = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(52, 211, 153);
  uint16_t slate = DisplayEngine::color565(148, 163, 184);

  if (const uint16_t* logo = loadLogoPixels(tf.airlineIcao)) {
    display.drawRgb565Bitmap(2, 2, 32, 32, logo);
  }

  String fl = tf.flight.substring(0, 9);
  display.drawTextSmall(38, 11, fl.c_str(), textMain, 0);
  if (!tf.originIata.isEmpty() && !tf.destIata.isEmpty()) {
    display.drawTextSmall(38, 22, tf.originIata.c_str(), textMain, 0);
    display.drawRightPlaneIcon(59, 14, emerald);
    display.drawTextSmall(73, 22, tf.destIata.c_str(), textMain, 0);
  }
  display.drawTextSmall(38, 33, (ctx.lang == Language::CA) ? "ATERRAT" : "LANDED", emerald, 0);

  String tm = !tf.landedHhmm.isEmpty() ? tf.landedHhmm : String("--:--");
  String landedMsg = (ctx.lang == Language::CA) ? ("Aterrat a les " + tm) : ("Landed at " + tm);
  if (display.measureTextSmall(landedMsg.c_str()) <= 124) {
    display.drawTextSmall(64, 48, landedMsg.c_str(), emerald, 1);
  } else {
    display.drawScrollingTextSmall(2, 48, 124, landedMsg.c_str(), emerald, millis());
  }

  String destCity = tf.destCity.forLang(ctx.lang);
  if (destCity.isEmpty()) destCity = tf.destIata;
  String destSub = !tf.destIata.isEmpty() ? (destCity + " (" + tf.destIata + ")") : destCity;
  if (display.measureTextSmall(destSub.c_str()) <= 124) {
    display.drawTextSmall(64, 59, destSub.c_str(), slate, 1);
  } else {
    display.drawScrollingTextSmall(2, 59, 124, destSub.c_str(), slate, millis());
  }
}

void FlightApp::renderTrackedInAir(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx) {
  FlightAppConfig cfgCopy;
  if (_mutex && xSemaphoreTake(_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
    cfgCopy = _cfg;
    xSemaphoreGive(_mutex);
  }

  uint16_t textMain = ctx.isDimmedNightMode ? DisplayEngine::color565(203, 213, 225) : DisplayEngine::color565(255, 255, 255);
  uint16_t accent = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(56, 189, 248);
  uint16_t amber = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(251, 191, 36);
  uint16_t emerald = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(52, 211, 153);

  if (const uint16_t* logo = loadLogoPixels(tf.airlineIcao)) {
    display.drawRgb565Bitmap(2, 2, 32, 32, logo);
  }

  uint32_t nowMs = millis();
  int16_t badgeX = ctx.wifiConnected ? 126 : 113;
  int16_t liveW = display.measureTextSmall("LIVE");
  display.drawTextSmall(badgeX, 10, "LIVE", emerald, 2);
  if (((nowMs / 650UL) % 2UL) == 0) {
    int16_t dotX = badgeX - liveW - 5;
    uint16_t dotCol = ctx.isDimmedNightMode ? DisplayEngine::color565(148, 163, 184) : DisplayEngine::color565(239, 68, 68);
    display.fillRect(dotX, 5, 3, 3, dotCol);
  }

  String mainId = !tf.flight.isEmpty() ? tf.flight : tf.callsign;
  drawFlightTopRight(display, mainId, tf.registration, tf.originIata, tf.destIata,
                     tf.originCity, tf.destCity, tf.airlineName, 7, ctx, textMain, accent, amber);

  char row1[32];
  if (cfgCopy.useAviationUnits) {
    long altFt = lround(static_cast<double>(tf.altM) * 3.28084);
    long spdKt = lround(static_cast<double>(tf.speedKmh) / 1.852);
    snprintf(row1, sizeof(row1), "%ldft · %ldkt", altFt, spdKt);
  } else {
    snprintf(row1, sizeof(row1), "%lum · %ukm/h", static_cast<unsigned long>(tf.altM), static_cast<unsigned>(tf.speedKmh));
  }

  String eta = !tf.etaHhmm.isEmpty() ? tf.etaHhmm : String("--:--");
  String row2 = "ETA " + eta;
  const char* hdg = FlightGeo::headingToCardinal(tf.trackDeg, ctx.lang);
  if (hdg[0] != '\0') {
    row2 += " · ";
    row2 += hdg;
  }
  if (!tf.aircraftType.isEmpty()) {
    row2 += " · ";
    row2 += tf.aircraftType.substring(0, 6);
  }

  display.drawTextSmall(64, 47, row1, textMain, 1);
  display.drawTextSmall(64, 58, row2.c_str(), DisplayEngine::color565(203, 213, 225), 1);

  if (tf.progress >= 0.0f) {
    float p = constrain(tf.progress, 0.0f, 1.0f);
    int16_t fillW = max<int16_t>(1, static_cast<int16_t>(lround(128.0f * p)));
    display.fillRect(0, 62, 128, 2, DisplayEngine::color565(30, 41, 59));
    display.fillRect(0, 62, fillW, 2, accent);
    display.fillRect(min<int16_t>(127, fillW), 62, 1, 2, DisplayEngine::color565(255, 255, 255));
  }
}
