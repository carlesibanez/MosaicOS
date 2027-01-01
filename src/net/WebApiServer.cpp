#include "WebApiServer.h"
#include "TlsLock.h"
#include "version.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <nvs_flash.h>
#include <string>

void WebApiServer::begin(
  ConfigManager& cfg,
  TimeManager& timeMgr,
  AppManager& apps,
  ClockApp& clockApp,
  FlightApp& flights,
  WifiProvisioning& wifi,
  OtaManager& ota,
  DisplayEngine& display
) {
  _cfg = &cfg;
  _timeMgr = &timeMgr;
  _apps = &apps;
  _clockApp = &clockApp;
  _flights = &flights;
  _wifi = &wifi;
  _ota = &ota;
  _display = &display;

  LittleFS.begin(false);
  _ota->begin(_server, *_display, *_cfg);
  registerRoutes();
  _server.begin();
}

void WebApiServer::fillStatusJson(JsonDocument& doc) const {
  const SystemConfig& sys = _cfg->system();
  TimeSnapshot t = _timeMgr->snapshot();
  uint32_t nowMs = millis();

  bool inNightWindow = !_wifi->isApMode() && t.valid && TimeManager::isInNightWindow(sys, t.totalMinutes);
  bool appInhibits = _apps->effectiveInhibitsNightMode(nowMs);
  bool nightOverridden = inNightWindow && sys.nightAllowOverride && appInhibits;
  bool nightActive = inNightWindow && !nightOverridden;

  uint8_t effectiveBrightness = sys.brightnessPct;
  if (!sys.displayPower) {
    effectiveBrightness = 0;
  } else if (nightActive) {
    effectiveBrightness = (sys.nightBehavior == NightBehavior::DIM)
      ? min<uint8_t>(sys.nightDimPct, sys.brightnessCeilingPct)
      : 0;
  }

  doc["mode"] = _wifi->isApMode() ? "ap" : "sta";
  doc["wifi_connected"] = _wifi->isStaConnected();
  doc["ap_client_connected"] = _wifi->apClientConnected();
  doc["ap_ssid"] = MOSAICOS_AP_SSID;
  doc["ap_ip"] = MOSAICOS_AP_IP_STR;
  doc["ip"] = _wifi->ipString();
  doc["hostname"] = sys.hostname;
  doc["wifi_ssid"] = sys.wifiSsid;
  doc["rssi"] = _wifi->rssi();
  doc["language"] = languageToCode(sys.language);
  doc["active_app"] = _apps->activeAppId();

  JsonObject appCfg = doc["active_app_config"].to<JsonObject>();
  if (App* active = _apps->activeApp()) {
    active->writeConfig(appCfg);
  }

  doc["display_power"] = sys.displayPower;
  doc["brightness_pct"] = sys.brightnessPct;
  doc["brightness_ceiling_pct"] = sys.brightnessCeilingPct;
  doc["effective_brightness"] = effectiveBrightness;
  doc["night_active"] = nightActive;
  doc["night_overridden"] = nightOverridden;
  doc["night_allow_override"] = sys.nightAllowOverride;
  doc["night_behavior"] = nightBehaviorToString(sys.nightBehavior);
  doc["current_time_hhmm"] = t.hhmm;
  doc["current_seconds"] = t.secStr;
  doc["date_en"] = t.dateEn;
  doc["date_ca"] = t.dateCa;
  doc["home_lat"] = sys.homeLat;
  doc["home_lon"] = sys.homeLon;
  doc["firmware_version"] = MOSAICOS_VERSION;
  doc["free_heap_internal"] = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  doc["free_psram"] = static_cast<uint32_t>(ESP.getFreePsram());

  if (_clockApp) {
    JsonObject wObj = doc["weather"].to<JsonObject>();
    if (!_clockApp->writeWeatherJson(wObj)) {
      doc["weather"] = nullptr;
    }
  } else {
    doc["weather"] = nullptr;
  }

  doc["flights_enabled"] = _apps->isAppEnabled("flights");
  doc["flights_units"] = _flights ? _flights->unitsString() : String("metric");
  doc["aeroapi_configured"] = _flights ? _flights->isAeroApiConfigured() : false;
  doc["tracked_takeover"] = _flights ? _flights->wantsDisplayTakeover(nowMs) : false;

  if (_flights && _flights->hasTrackedFlight(nowMs)) {
    JsonObject tf = doc["tracked_flight"].to<JsonObject>();
    _flights->writeTrackedFlightJson(tf, nowMs);
  } else {
    doc["tracked_flight"] = nullptr;
  }

  if (_ota->isUpdating()) {
    JsonObject ov = doc["overlay"].to<JsonObject>();
    ov["type"] = "ota";
    ov["progress"] = _ota->progress();
    String tv = _ota->targetVersion();
    if (!tv.isEmpty()) ov["target_version"] = tv;
    if (_ota->rebootCountdownSec() > 0) ov["reboot_in_s"] = _ota->rebootCountdownSec();
  } else if (_wifi->isConnectionLostActive(nowMs)) {
    JsonObject ov = doc["overlay"].to<JsonObject>();
    ov["type"] = "connection_lost";
  } else if (_wifi->isConnectedToastActive(nowMs)) {
    JsonObject ov = doc["overlay"].to<JsonObject>();
    ov["type"] = "connected";
  } else {
    doc["overlay"] = nullptr;
  }

  String otaErr = _ota->lastError();
  if (!otaErr.isEmpty()) {
    doc["ota_error"] = otaErr;
  }
}

void WebApiServer::sendJson(AsyncWebServerRequest* req, int code, const JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  AsyncWebServerResponse* res = req->beginResponse(code, "application/json; charset=utf-8", out);
  res->addHeader("Cache-Control", "no-store");
  req->send(res);
}

void WebApiServer::sendError(AsyncWebServerRequest* req, int code, const char* msg) {
  JsonDocument doc;
  doc["error"] = msg;
  sendJson(req, code, doc);
}

template <typename Fn>
void WebApiServer::onJsonPost(const char* uri, Fn handler) {
  _server.on(
    uri,
    HTTP_POST,
    [this, handler](AsyncWebServerRequest* req) {
      std::string* body = static_cast<std::string*>(req->_tempObject);
      JsonDocument doc;
      if (body && !body->empty()) {
        DeserializationError err = deserializeJson(doc, body->c_str(), body->size());
        delete body;
        req->_tempObject = nullptr;
        if (err != DeserializationError::Ok) {
          this->sendError(req, 400, "Invalid JSON payload");
          return;
        }
      } else {
        delete body;
        req->_tempObject = nullptr;
        doc.to<JsonObject>();
      }
      handler(req, doc);
    },
    nullptr,
    [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
      if (index == 0) {
        req->_tempObject = new std::string();
        if (total > 0 && total < 16384) {
          static_cast<std::string*>(req->_tempObject)->reserve(total);
        }
        req->onDisconnect([req]() {
          std::string* leftover = static_cast<std::string*>(req->_tempObject);
          delete leftover;
          req->_tempObject = nullptr;
        });
      }
      std::string* buf = static_cast<std::string*>(req->_tempObject);
      if (buf && (buf->size() + len) <= 16384) {
        buf->append(reinterpret_cast<const char*>(data), len);
      }
    }
  );
}

void WebApiServer::registerRoutes() {
  // Captive portal detection endpoints for Android, iOS, Windows
  auto sendPortalRedirect = [this](AsyncWebServerRequest* req) {
    if (_wifi->isApMode()) {
      req->redirect("http://" MOSAICOS_AP_IP_STR "/");
    } else {
      req->send(204);
    }
  };
  _server.on("/generate_204", HTTP_GET, sendPortalRedirect);
  _server.on("/hotspot-detect.html", HTTP_GET, sendPortalRedirect);
  _server.on("/connecttest.txt", HTTP_GET, sendPortalRedirect);
  _server.on("/ncsi.txt", HTTP_GET, sendPortalRedirect);

  // GET /api/status
  _server.on("/api/status", HTTP_GET, [this](AsyncWebServerRequest* req) {
    JsonDocument doc;
    fillStatusJson(doc);
    sendJson(req, 200, doc);
  });

  // GET /api/wifi/scan
  _server.on("/api/wifi/scan", HTTP_GET, [this](AsyncWebServerRequest* req) {
    JsonDocument doc;
    _wifi->writeScanJson(doc);
    sendJson(req, 200, doc);
  });

  // POST /api/wifi/connect
  onJsonPost("/api/wifi/connect", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    String ssid = body["ssid"] | "";
    ssid.trim();
    if (ssid.isEmpty()) {
      sendError(req, 400, "SSID is required");
      return;
    }
    String pass = body["password"] | "";
    String host = body["hostname"] | _cfg->system().hostname;
    Language lang = body["language"].is<const char*>()
      ? languageFromCode(body["language"].as<const char*>())
      : _cfg->system().language;

    _wifi->scheduleStaConnect(ssid, pass, host, lang);

    JsonDocument res;
    res["ok"] = true;
    sendJson(req, 200, res);
  });

  // POST /api/wifi/reset
  onJsonPost("/api/wifi/reset", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    (void)body;
    _cfg->clearWifiCredentials();
    _wifi->enterApSetup();
    JsonDocument res;
    res["ok"] = true;
    sendJson(req, 200, res);
  });

  // POST /api/system/factory-reset
  onJsonPost("/api/system/factory-reset", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    (void)body;
    if (_ota && _ota->isUpdating()) {
      sendError(req, 409, "Cannot factory reset while an update is in progress");
      return;
    }

    static volatile bool sResetScheduled = false;
    if (!sResetScheduled) {
      sResetScheduled = true;
      BaseType_t ok = xTaskCreatePinnedToCore(
        [](void* param) {
          ConfigManager* cfg = static_cast<ConfigManager*>(param);
          vTaskDelay(pdMS_TO_TICKS(500));
          TlsLock::setOtaPaused(true);
          WiFi.disconnect(true, true);
          esp_wifi_restore();
          WiFi.mode(WIFI_OFF);
          if (cfg) {
            cfg->factoryReset();
          }
          nvs_flash_erase();
          nvs_flash_init();
          Serial.println("[MosaicOS] Factory reset complete — rebooting into setup AP...");
          vTaskDelay(pdMS_TO_TICKS(200));
          ESP.restart();
          vTaskDelete(nullptr);
        },
        "FactoryResetTask",
        4096,
        _cfg,
        1,
        nullptr,
        1
      );
      if (ok != pdPASS) {
        sResetScheduled = false;
        sendError(req, 500, "Failed to schedule factory reset");
        return;
      }
    }

    JsonDocument res;
    res["ok"] = true;
    res["rebooting"] = true;
    sendJson(req, 200, res);
  });

  // GET /api/system/config
  _server.on("/api/system/config", HTTP_GET, [this](AsyncWebServerRequest* req) {
    const SystemConfig& sys = _cfg->system();
    JsonDocument doc;
    doc["wifi_ssid"] = sys.wifiSsid;
    doc["hostname"] = sys.hostname;
    doc["language"] = languageToCode(sys.language);
    doc["active_app"] = _apps->activeAppId();
    doc["display_power"] = sys.displayPower;
    doc["brightness_pct"] = sys.brightnessPct;
    doc["brightness_ceiling_pct"] = sys.brightnessCeilingPct;
    doc["night_enabled"] = sys.nightEnabled;
    doc["night_start_min"] = sys.nightStartMin;
    doc["night_end_min"] = sys.nightEndMin;
    doc["night_behavior"] = nightBehaviorToString(sys.nightBehavior);
    doc["night_dim_pct"] = sys.nightDimPct;
    doc["night_allow_override"] = sys.nightAllowOverride;
    doc["timezone_posix"] = sys.timezonePosix;
    doc["home_lat"] = sys.homeLat;
    doc["home_lon"] = sys.homeLon;
    doc["panel_driver"] = panelDriverToString(sys.panelDriver);
    doc["color_order"] = colorOrderToString(sys.colorOrder);
    doc["github_repo"] = MOSAICOS_GITHUB_REPO;
    doc["ota_manifest_url"] = MOSAICOS_OTA_MANIFEST_URL;
    sendJson(req, 200, doc);
  });

  // POST /api/system/config
  onJsonPost("/api/system/config", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    SystemConfig& sys = _cfg->systemMutable();

    if (body["language"].is<const char*>()) {
      sys.language = languageFromCode(body["language"].as<const char*>());
    }
    if (body["hostname"].is<const char*>()) {
      sys.hostname = ConfigManager::sanitizeHostname(body["hostname"].as<const char*>());
    }
    if (body["display_power"].is<bool>()) {
      sys.displayPower = body["display_power"].as<bool>();
    }
    if (!body["brightness_ceiling_pct"].isNull()) {
      int c = body["brightness_ceiling_pct"].as<int>();
      sys.brightnessCeilingPct = static_cast<uint8_t>(constrain(c, HardwareConfig::MIN_CEILING_PCT, HardwareConfig::MAX_CEILING_PCT));
    }
    if (!body["brightness_pct"].isNull()) {
      int b = body["brightness_pct"].as<int>();
      sys.brightnessPct = static_cast<uint8_t>(constrain(b, 0, sys.brightnessCeilingPct));
    } else if (sys.brightnessPct > sys.brightnessCeilingPct) {
      sys.brightnessPct = sys.brightnessCeilingPct;
    }
    if (body["night_enabled"].is<bool>()) {
      sys.nightEnabled = body["night_enabled"].as<bool>();
    }
    if (!body["night_start_min"].isNull()) {
      sys.nightStartMin = static_cast<uint16_t>(constrain(body["night_start_min"].as<int>(), 0, 1439));
    }
    if (!body["night_end_min"].isNull()) {
      sys.nightEndMin = static_cast<uint16_t>(constrain(body["night_end_min"].as<int>(), 0, 1439));
    }
    if (body["night_behavior"].is<const char*>()) {
      sys.nightBehavior = nightBehaviorFromString(body["night_behavior"].as<const char*>());
    }
    if (!body["night_dim_pct"].isNull()) {
      sys.nightDimPct = static_cast<uint8_t>(constrain(body["night_dim_pct"].as<int>(), 1, 15));
    }
    if (body["night_allow_override"].is<bool>()) {
      sys.nightAllowOverride = body["night_allow_override"].as<bool>();
    }
    if (body["timezone_posix"].is<const char*>()) {
      String tz = body["timezone_posix"].as<const char*>();
      tz.trim();
      if (!tz.isEmpty()) {
        sys.timezonePosix = tz;
        _timeMgr->applyTimezone(tz);
      }
    }
    if (!body["home_lat"].isNull()) {
      double lat = body["home_lat"].as<double>();
      if (isfinite(lat)) sys.homeLat = constrain(lat, -90.0, 90.0);
    }
    if (!body["home_lon"].isNull()) {
      double lon = body["home_lon"].as<double>();
      if (isfinite(lon)) sys.homeLon = constrain(lon, -180.0, 180.0);
    }
    if (body["panel_driver"].is<const char*>()) {
      sys.panelDriver = panelDriverFromString(body["panel_driver"].as<const char*>());
    }
    if (body["color_order"].is<const char*>()) {
      sys.colorOrder = colorOrderFromString(body["color_order"].as<const char*>());
      if (_display) _display->setColorOrder(sys.colorOrder);
    }

    _cfg->saveSystem();
    JsonDocument res;
    res["ok"] = true;
    sendJson(req, 200, res);
  });

  // GET /api/apps
  _server.on("/api/apps", HTTP_GET, [this](AsyncWebServerRequest* req) {
    JsonDocument doc;
    _apps->writeAppsJson(doc);
    sendJson(req, 200, doc);
  });

  // POST /api/apps/active
  onJsonPost("/api/apps/active", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    String id = body["id"] | "";
    if (!_apps->setActiveApp(id, *_cfg)) {
      sendError(req, 400, "App not found or disabled");
      return;
    }
    JsonDocument res;
    res["ok"] = true;
    res["active_app"] = _apps->activeAppId();
    sendJson(req, 200, res);
  });

  // POST /api/apps/toggle
  onJsonPost("/api/apps/toggle", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    String id = body["id"] | "";
    bool enabled = body["enabled"] | true;
    String err;
    if (!_apps->setAppEnabled(id, enabled, *_cfg, err)) {
      sendError(req, 400, err.c_str());
      return;
    }
    JsonDocument res;
    res["ok"] = true;
    res["active_app"] = _apps->activeAppId();
    sendJson(req, 200, res);
  });

  // POST /api/apps/config
  onJsonPost("/api/apps/config", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    String id = body["id"] | "";
    if (!body["config"].is<JsonObjectConst>()) {
      sendError(req, 400, "Missing config object");
      return;
    }
    String err;
    if (!_apps->updateAppConfig(id, body["config"].as<JsonObjectConst>(), *_cfg, err)) {
      sendError(req, 400, err.c_str());
      return;
    }
    JsonDocument res;
    res["ok"] = true;
    sendJson(req, 200, res);
  });

  // GET /api/flights/search
  _server.on("/api/flights/search", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (!_apps->isAppEnabled("flights") || !_flights) {
      sendError(req, 400, "Flights app must be enabled first");
      return;
    }
    FlightSearchParams params;
    String mode = req->hasParam("mode") ? req->getParam("mode")->value() : String("flight");
    params.byRoute = (mode == "route");
    params.query = req->hasParam("query") ? req->getParam("query")->value() : String("");
    params.origin = req->hasParam("origin") ? req->getParam("origin")->value() : String("");
    params.destination = req->hasParam("destination") ? req->getParam("destination")->value() : String("");
    params.date = req->hasParam("date") ? req->getParam("date")->value() : String("");

    FlightSearchResponse sr = _flights->searchFlights(params);
    if (!sr.ok) {
      sendError(req, sr.httpCode, sr.error.c_str());
      return;
    }

    JsonDocument doc;
    doc["ok"] = true;
    doc["source"] = _flights->isAeroApiConfigured() ? "aeroapi" : "open_live";
    JsonArray arr = doc["flights"].to<JsonArray>();
    for (const auto& f : sr.flights) {
      JsonObject o = arr.add<JsonObject>();
      o["fa_flight_id"] = f.faFlightId;
      o["flight"] = f.flight;
      o["callsign"] = f.callsign;
      o["airline_icao"] = f.airlineIcao;
      o["airline_name"] = f.airlineName;
      o["aircraft_type"] = f.aircraftType;
      o["registration"] = f.registration;
      o["origin_iata"] = f.originIata;
      o["dest_iata"] = f.destIata;
      JsonObject oc = o["origin_city"].to<JsonObject>();
      oc["en"] = f.originCity.en;
      oc["ca"] = f.originCity.ca;
      JsonObject dc = o["dest_city"].to<JsonObject>();
      dc["en"] = f.destCity.en;
      dc["ca"] = f.destCity.ca;
      o["flight_date"] = f.flightDate;
      o["scheduled_dep_hhmm"] = f.scheduledDepHhmm;
      o["estimated_dep_hhmm"] = f.estimatedDepHhmm;
      o["eta_hhmm"] = f.etaHhmm;
      o["source"] = (f.source == TrackedSource::AEROAPI) ? "aeroapi" : "open_live";
      switch (f.status) {
        case TrackedStatus::DELAYED: o["status"] = "delayed"; break;
        case TrackedStatus::IN_AIR:  o["status"] = "in_air"; break;
        case TrackedStatus::LANDED:  o["status"] = "landed"; break;
        default:                     o["status"] = "scheduled"; break;
      }
    }
    sendJson(req, 200, doc);
  });

  // POST /api/flights/track
  onJsonPost("/api/flights/track", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    if (!_apps->isAppEnabled("flights") || !_flights) {
      sendError(req, 400, "Flights app must be enabled first");
      return;
    }
    String err;
    int code = 400;
    bool ok = false;
    if (body["flight_data"].is<JsonObjectConst>()) {
      ok = _flights->startTrackingFromJson(body["flight_data"].as<JsonObjectConst>(), err, code);
    } else {
      String num = body["flight_number"] | "";
      String date = body["date"] | "";
      ok = _flights->startTrackingByNumber(num, date, err, code);
    }
    if (!ok) {
      sendError(req, code, err.c_str());
      return;
    }
    JsonDocument doc;
    doc["ok"] = true;
    JsonObject tf = doc["tracked_flight"].to<JsonObject>();
    _flights->writeTrackedFlightJson(tf, millis());
    JsonDocument st;
    fillStatusJson(st);
    doc["status"] = st.as<JsonVariantConst>();
    sendJson(req, 200, doc);
  });

  // DELETE /api/flights/track
  _server.on("/api/flights/track", HTTP_DELETE, [this](AsyncWebServerRequest* req) {
    if (_flights) _flights->stopTracking();
    JsonDocument doc;
    doc["ok"] = true;
    JsonDocument st;
    fillStatusJson(st);
    doc["status"] = st.as<JsonVariantConst>();
    sendJson(req, 200, doc);
  });

  // POST /api/flights/track/stop
  onJsonPost("/api/flights/track/stop", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    (void)body;
    if (_flights) _flights->stopTracking();
    JsonDocument doc;
    doc["ok"] = true;
    JsonDocument st;
    fillStatusJson(st);
    doc["status"] = st.as<JsonVariantConst>();
    sendJson(req, 200, doc);
  });

  // Helper for non-blocking OTA check JSON responses
  auto writeOtaCheckJson = [](JsonDocument& doc, const OtaCheckResult& c) {
    const char* st = "idle";
    switch (c.state) {
      case OtaCheckState::CHECKING:         st = "checking"; break;
      case OtaCheckState::UP_TO_DATE:       st = "up_to_date"; break;
      case OtaCheckState::UPDATE_AVAILABLE: st = "update_available"; break;
      case OtaCheckState::ERROR:            st = "error"; break;
      default:                              st = "idle"; break;
    }
    doc["state"] = st;
    doc["current_version"] = MOSAICOS_VERSION;
    doc["update_available"] = (c.state == OtaCheckState::UPDATE_AVAILABLE);
    doc["latest_version"] = c.latestVersion;
    doc["notes"] = c.notes;
    if (!c.error.isEmpty()) {
      doc["error"] = c.error;
    }
  };

  // POST /api/ota/check (starts background check immediately, returns < 1 ms)
  onJsonPost("/api/ota/check", [this, writeOtaCheckJson](AsyncWebServerRequest* req, const JsonDocument& body) {
    (void)body;
    _ota->startGithubCheck();
    JsonDocument doc;
    writeOtaCheckJson(doc, _ota->checkSnapshot());
    sendJson(req, 200, doc);
  });

  // GET /api/ota/check (returns current check state immediately, auto-starts if idle)
  _server.on("/api/ota/check", HTTP_GET, [this, writeOtaCheckJson](AsyncWebServerRequest* req) {
    OtaCheckResult snap = _ota->checkSnapshot();
    if (snap.state == OtaCheckState::IDLE && !_ota->isUpdating()) {
      _ota->startGithubCheck();
      snap = _ota->checkSnapshot();
    }
    JsonDocument doc;
    writeOtaCheckJson(doc, snap);
    sendJson(req, 200, doc);
  });

  // POST /api/ota/install
  onJsonPost("/api/ota/install", [this](AsyncWebServerRequest* req, const JsonDocument& body) {
    (void)body;
    String err;
    if (!_ota->startPullOta(err)) {
      sendError(req, 400, err.c_str());
      return;
    }
    JsonDocument res;
    res["ok"] = true;
    sendJson(req, 200, res);
  });

  // Serve LittleFS PWA from data/www/ at HTTP / (prefer pre-gzipped .gz files)
  _server.serveStatic("/", LittleFS, "/www/")
    .setDefaultFile("index.html")
    .setTryGzipFirst(true)
    .setCacheControl("public, max-age=300");

  _server.onNotFound([this](AsyncWebServerRequest* req) {
    if (_wifi->isApMode()) {
      req->redirect("http://" MOSAICOS_AP_IP_STR "/");
    } else {
      req->send(404, "text/plain", "Not Found");
    }
  });
}
