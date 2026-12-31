#pragma once

#include "apps/App.h"
#include "FlightTypes.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

class FlightApp : public App {
public:
  FlightApp();

  const char* id() const override { return "flights"; }
  const char* version() const override { return "0.1.0"; }
  StringKey nameKey() const override { return StringKey::FLIGHTS_NAME; }
  StringKey descriptionKey() const override { return StringKey::FLIGHTS_DESC; }
  bool defaultEnabled() const override { return false; }
  bool alwaysEnabled() const override { return false; }

  void onEnable() override;
  void onDisable() override;
  void onEnter() override;
  void onExit() override;

  void update(uint32_t nowMs, const AppContext& ctx) override;
  void render(DisplayEngine& display, const AppContext& ctx) override;

  bool wantsDisplayTakeover(uint32_t nowMs) const override;
  bool takeoverInhibitsNightMode(uint32_t nowMs) const override;
  void renderTakeover(DisplayEngine& display, const AppContext& ctx) override;

  void writeConfigSchema(JsonArray& fields) const override;
  void writeConfig(JsonObject& out) const override;
  bool applyConfig(JsonObjectConst in) override;

  // Web API entry points (safe to call from AsyncTCP — delegates network TLS to worker stack)
  FlightSearchResponse searchFlights(const FlightSearchParams& params);
  bool startTrackingByNumber(const String& flightNumber, const String& date, String& errOut, int& httpCodeOut);
  bool startTrackingFromJson(JsonObjectConst flightData, String& errOut, int& httpCodeOut);
  void stopTracking();

  bool hasTrackedFlight(uint32_t nowMs) const;
  bool writeTrackedFlightJson(JsonObject& out, uint32_t nowMs) const;
  bool isAeroApiConfigured() const;
  String unitsString() const;
  void setFallbackClock(App* clockApp) { _fallbackClock = clockApp; }

private:
  struct RouteCacheEntry {
    String key;
    String airlineIcao;
    String airlineName;
    String callsignIata;
    String operatorFlagCode;
    String registration;
    String aircraftType;
    std::vector<RouteCandidate> candidates;
    bool aeroAttempted = false;
    bool unresolved = false;
    uint8_t consensusLevel = 0; // 0=none, 1=single/split, 2+=agreed
    uint32_t expiresAtMs = 0;
  };

  struct AdsbImCacheEntry {
    String callsign;
    RouteCandidate route;
    bool hasRoute = false;
    bool apiPlausible = false;
    uint32_t expiresAtMs = 0;
  };

  struct SeenTracker {
    String key;
    uint8_t polls = 0;
    uint32_t lastSeenMs = 0;
  };

  struct AirportCacheEntry {
    String iata;
    LocalizedCity city;
    double lat = NAN;
    double lon = NAN;
    uint32_t expiresAtMs = 0;
  };

  struct AirlineCacheEntry {
    String icao3;
    String name;
    uint32_t expiresAtMs = 0;
  };

  struct LogoSlot {
    String icao;
    uint16_t pixels[32 * 32] = {};
    bool valid = false;
  };

  struct WorkerCommand {
    enum Type : uint8_t { CMD_NONE = 0, CMD_SEARCH = 1 };
    Type type = CMD_NONE;
    FlightSearchParams params;
    FlightSearchResponse response;
  };

  static void workerTaskEntry(void* arg);
  void workerLoop();
  void beginWorkerIfNeeded();

  // Background polling (executed exclusively on worker task)
  void pollNearbyFlights();
  void refreshTrackedFlightOnWorker(uint32_t nowMs);
  FlightSearchResponse executeSearchOnWorker(const FlightSearchParams& params);

  // HTTP/TLS helpers (executed on worker task)
  bool httpGetJson(const String& url, String& bodyOut, int& httpCodeOut, const char* apiKey = nullptr, const char* jsonFilter = nullptr, uint32_t timeoutMs = 6000, const char* extraHeaderName = nullptr, const char* extraHeaderVal = nullptr);
  bool httpPostPlainJson(const String& url, const String& payload, const char* userAgent, String& bodyOut, int& httpCodeOut, uint32_t timeoutMs = 6000);
  void ensureAeroDailyBudgetLoaded();
  bool consumeAeroDailyBudget(uint16_t dailyLimit);
  uint16_t getAeroDailyUsed() const;
  void refreshAdsbImBatch(const std::vector<std::tuple<String, double, double>>& planes, uint32_t nowMs);
  bool lookupAdsbImCache(const String& callsign, AdsbImCacheEntry& out, uint32_t nowMs) const;
  uint8_t updateSeenPollCount(const String& hex, const String& callsign, uint32_t nowMs);
  bool resolveAirportMeta(const String& iata, LocalizedCity& cityOut, double& latOut, double& lonOut);
  String resolveAirlineNameByIcao(const String& icao3);
  bool fetchLiveCallsignAdsb(const String& callsign, JsonDocument& acOut);
  bool fetchLiveRegAdsb(const String& registration, JsonDocument& acOut);
  bool fetchLiveTrackedAdsb(const String& liveCallsign, const String& callsign, const String& registration, JsonDocument& acOut);
  bool pickBestRouteForPosition(const std::vector<RouteCandidate>& candidates, double acLat, double acLon, int16_t trackDeg, RouteCandidate& bestOut);
  bool resolveOpenLiveFlight(const String& query, const String& date, TrackedFlight& out);
  void enrichNearbyAircraft(const String& hex, const String& callsign, double acLat, double acLon, int16_t trackDeg, const FlightAppConfig& cfgCopy, uint8_t seenPolls, NearbyAircraft& out);
  void mapAeroApiFlight(JsonObjectConst f, const String& fallbackDate, TrackedFlight& out);

  // Rendering helpers (executed on loop task)
  const uint16_t* loadLogoPixels(const String& icao);
  void drawFlightTopRight(DisplayEngine& display, const String& flightOrCallsign, const String& reg,
                          const String& originIata, const String& destIata,
                          const LocalizedCity& origCity, const LocalizedCity& destCity,
                          const String& airlineName, uint8_t maxLabelLen,
                          const AppContext& ctx, uint16_t textMain, uint16_t accent, uint16_t planeCol);
  void renderTrackedDelayed(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx);
  void renderTrackedLanded(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx);
  void renderTrackedInAir(DisplayEngine& display, const TrackedFlight& tf, const AppContext& ctx);

  FlightAppConfig _cfg;
  App* _fallbackClock = nullptr;
  bool _enabled = false;
  bool _isActiveScreen = false;
  volatile bool _wifiConnected = false;
  volatile bool _displayVisible = true;

  std::vector<NearbyAircraft> _nearby;
  std::vector<NearbyAircraft> _pendingNearby;
  bool _hasPendingNearby = false;
  size_t _nearbyIndex = 0;
  uint32_t _nearbySlideStartMs = 0;
  TrackedFlight _tracked;

  uint32_t _lastNearbyPollMs = 0;
  uint32_t _lastTrackedAdsbPollMs = 0;
  uint32_t _lastAdsbImBatchMs = 0;
  uint32_t _adsbLolBackoffUntilMs = 0;
  uint32_t _aeroNearbyBackoffUntilMs = 0;
  bool _aeroBudgetLoaded = false;
  uint32_t _aeroBudgetDay = 0;
  uint16_t _aeroBudgetCount = 0;
  uint32_t _aeroBudgetFallbackStartMs = 0;
  bool _forceNearbyRefresh = false;
  bool _clearRouteCache = false;
  bool _cycleEndPollRequested = false;

  std::vector<RouteCacheEntry> _routeCache;
  std::vector<AdsbImCacheEntry> _adsbImCache;
  std::vector<SeenTracker> _seenTracker;
  std::vector<AirportCacheEntry> _airportCache;
  std::vector<AirlineCacheEntry> _airlineCache;

  LogoSlot _logoCache[2];
  uint8_t _logoNextSlot = 0;

  mutable SemaphoreHandle_t _mutex = nullptr;
  SemaphoreHandle_t _cmdMutex = nullptr;
  SemaphoreHandle_t _cmdReqSem = nullptr;
  SemaphoreHandle_t _cmdDoneSem = nullptr;
  TaskHandle_t _workerTask = nullptr;
  WorkerCommand _cmd;
};
