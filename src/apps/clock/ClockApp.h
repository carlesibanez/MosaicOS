#pragma once

#include "apps/App.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

struct WeatherSnapshot {
  bool valid = false;
  float tempC = 0.0f;
  int wmoCode = 0;
  bool isDay = true;
  String source;
};

class ClockApp : public App {
public:
  ClockApp();

  const char* id() const override { return "clock"; }
  const char* version() const override { return "0.1.0"; }
  StringKey nameKey() const override { return StringKey::CLOCK_NAME; }
  StringKey descriptionKey() const override { return StringKey::CLOCK_DESC; }
  bool defaultEnabled() const override { return true; }
  bool alwaysEnabled() const override { return true; }

  void update(uint32_t nowMs, const AppContext& ctx) override;
  void render(DisplayEngine& display, const AppContext& ctx) override;

  bool inhibitsNightMode() const override { return _overrideNightMode; }
  void writeConfigSchema(JsonArray& fields) const override;
  void writeConfig(JsonObject& out) const override;
  bool applyConfig(JsonObjectConst in) override;

  bool writeWeatherJson(JsonObject& out) const;

private:
  static void weatherTaskEntry(void* arg);
  void weatherWorkerLoop();
  void beginWorkerIfNeeded();
  bool fetchMetNorway(double lat, double lon, WeatherSnapshot& out);
  bool fetchOpenMeteo(double lat, double lon, WeatherSnapshot& out);
  static void mapMetSymbol(const String& symbol, int& wmoOut, bool& isDayOut);

  static const char* wmoLabel(int code, Language lang);
  static void drawWeatherIcon(DisplayEngine& display, int16_t x, int16_t y, int code, bool isDay, bool dimmed);

  bool _use24h = true;
  bool _showSeconds = false;
  bool _showDate = true;
  bool _showWeather = true;
  String _accentColor = "#38bdf8";
  bool _overrideNightMode = false;

  volatile bool _wifiConnected = false;
  volatile bool _displayVisible = true;
  double _homeLat = 41.3874;
  double _homeLon = 2.1686;
  bool _forceWeatherRefresh = false;

  WeatherSnapshot _weather;
  String _lastMetErr;
  uint32_t _lastWeatherPollMs = 0;
  uint32_t _nextWeatherIntervalMs = 0;

  mutable SemaphoreHandle_t _mutex = nullptr;
  TaskHandle_t _workerTask = nullptr;
};
