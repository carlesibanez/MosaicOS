#pragma once

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include "core/ConfigManager.h"
#include "core/TimeManager.h"
#include "apps/AppManager.h"
#include "apps/clock/ClockApp.h"
#include "apps/flights/FlightApp.h"
#include "net/WifiProvisioning.h"
#include "net/OtaManager.h"

class WebApiServer {
public:
  void begin(
    ConfigManager& cfg,
    TimeManager& timeMgr,
    AppManager& apps,
    ClockApp& clockApp,
    FlightApp& flights,
    WifiProvisioning& wifi,
    OtaManager& ota,
    DisplayEngine& display
  );

  AsyncWebServer& rawServer() { return _server; }

private:
  void registerRoutes();
  void fillStatusJson(JsonDocument& doc) const;
  void sendJson(AsyncWebServerRequest* req, int code, const JsonDocument& doc);
  void sendError(AsyncWebServerRequest* req, int code, const char* msg);

  template <typename Fn>
  void onJsonPost(const char* uri, Fn handler);

  AsyncWebServer _server{80};
  ConfigManager* _cfg = nullptr;
  TimeManager* _timeMgr = nullptr;
  AppManager* _apps = nullptr;
  ClockApp* _clockApp = nullptr;
  FlightApp* _flights = nullptr;
  WifiProvisioning* _wifi = nullptr;
  OtaManager* _ota = nullptr;
  DisplayEngine* _display = nullptr;
};
