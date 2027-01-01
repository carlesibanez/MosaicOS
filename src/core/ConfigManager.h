#pragma once

#include <Arduino.h>
#include "I18n.h"
#include "hardware_config.h"
#include "version.h"

enum class NightBehavior : uint8_t {
  OFF = 0,
  DIM = 1
};

inline const char* nightBehaviorToString(NightBehavior b) {
  return b == NightBehavior::DIM ? "DIM" : "OFF";
}

inline NightBehavior nightBehaviorFromString(const String& s) {
  return s == "DIM" ? NightBehavior::DIM : NightBehavior::OFF;
}

struct SystemConfig {
  String wifiSsid;
  String wifiPass;
  String hostname = MOSAICOS_DEFAULT_HOSTNAME;
  Language language = Language::EN;
  String activeApp = "clock";
  bool displayPower = true;
  uint8_t brightnessPct = HardwareConfig::DEFAULT_BRIGHT_PCT;
  uint8_t brightnessCeilingPct = HardwareConfig::DEFAULT_CEILING_PCT;

  bool nightEnabled = true;
  uint16_t nightStartMin = 23 * 60;
  uint16_t nightEndMin = 7 * 60 + 30;
  NightBehavior nightBehavior = NightBehavior::OFF;
  uint8_t nightDimPct = 5;
  bool nightAllowOverride = true;

  String timezonePosix = "CET-1CEST,M3.5.0,M10.5.0/3";
  double homeLat = 41.3874;
  double homeLon = 2.1686;
  PanelDriver panelDriver = PanelDriver::GENERIC;
  ColorOrder colorOrder = ColorOrder::BRG;
};

class ConfigManager {
public:
  void begin();
  const SystemConfig& system() const { return _sys; }
  SystemConfig& systemMutable() { return _sys; }

  void saveSystem();
  void setWifiCredentials(const String& ssid, const String& pass);
  void clearWifiCredentials();
  void factoryReset();

  static String sanitizeHostname(const String& raw);

  bool getAppEnabled(const char* appId, bool defaultVal) const;
  void setAppEnabled(const char* appId, bool enabled);

  String getAppConfigJson(const char* appId) const;
  void setAppConfigJson(const char* appId, const String& json);

  String getInstalledFsMd5() const;
  void setInstalledFsMd5(const String& md5);

private:
  void loadSystem();
  void clampLimits();
  SystemConfig _sys;
};
