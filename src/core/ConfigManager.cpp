#include "ConfigManager.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <math.h>

namespace {
  constexpr const char* NS_SYSTEM = "mosaicos_sys";
  constexpr const char* NS_APPS   = "mosaicos_app";
}

void ConfigManager::begin() {
  loadSystem();
}

String ConfigManager::sanitizeHostname(const String& raw) {
  String out;
  out.reserve(raw.length());
  for (size_t i = 0; i < raw.length() && out.length() < 32; i++) {
    char c = static_cast<char>(tolower(raw[i]));
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
      out += c;
    }
  }
  if (out.length() < 2) {
    return MOSAICOS_DEFAULT_HOSTNAME;
  }
  return out;
}

void ConfigManager::clampLimits() {
  if (_sys.brightnessCeilingPct < HardwareConfig::MIN_CEILING_PCT) {
    _sys.brightnessCeilingPct = HardwareConfig::MIN_CEILING_PCT;
  }
  if (_sys.brightnessCeilingPct > HardwareConfig::MAX_CEILING_PCT) {
    _sys.brightnessCeilingPct = HardwareConfig::MAX_CEILING_PCT;
  }
  if (_sys.brightnessPct > _sys.brightnessCeilingPct) {
    _sys.brightnessPct = _sys.brightnessCeilingPct;
  }
  if (_sys.nightDimPct < 1) _sys.nightDimPct = 1;
  if (_sys.nightDimPct > 15) _sys.nightDimPct = 15;
  if (_sys.nightStartMin >= 1440) _sys.nightStartMin %= 1440;
  if (_sys.nightEndMin >= 1440) _sys.nightEndMin %= 1440;
  _sys.hostname = sanitizeHostname(_sys.hostname);
  if (_sys.timezonePosix.isEmpty()) {
    _sys.timezonePosix = "CET-1CEST,M3.5.0,M10.5.0/3";
  }
  if (!isfinite(_sys.homeLat)) _sys.homeLat = 41.3874;
  if (!isfinite(_sys.homeLon)) _sys.homeLon = 2.1686;
  _sys.homeLat = constrain(_sys.homeLat, -90.0, 90.0);
  _sys.homeLon = constrain(_sys.homeLon, -180.0, 180.0);
  if (_sys.activeApp.isEmpty()) {
    _sys.activeApp = "clock";
  }
}

void ConfigManager::loadSystem() {
  Preferences prefs;
  if (!prefs.begin(NS_SYSTEM, true)) {
    clampLimits();
    return;
  }

  _sys.wifiSsid = prefs.getString("wifi_ssid", "");
  _sys.wifiPass = prefs.getString("wifi_pass", "");
  _sys.hostname = prefs.getString("hostname", MOSAICOS_DEFAULT_HOSTNAME);
  _sys.language = languageFromCode(prefs.getString("lang", "en"));
  _sys.activeApp = prefs.getString("active_app", "clock");
  _sys.displayPower = prefs.getBool("power", true);
  _sys.brightnessPct = prefs.getUChar("bright", HardwareConfig::DEFAULT_BRIGHT_PCT);
  _sys.brightnessCeilingPct = prefs.getUChar("ceiling", HardwareConfig::DEFAULT_CEILING_PCT);

  _sys.nightEnabled = prefs.getBool("night_en", true);
  _sys.nightStartMin = prefs.getUShort("night_st", 23 * 60);
  _sys.nightEndMin = prefs.getUShort("night_end", 7 * 60 + 30);
  _sys.nightBehavior = nightBehaviorFromString(prefs.getString("night_beh", "OFF"));
  _sys.nightDimPct = prefs.getUChar("night_dim", 5);
  _sys.nightAllowOverride = prefs.getBool("night_ovr", true);

  _sys.timezonePosix = prefs.getString("tz", "CET-1CEST,M3.5.0,M10.5.0/3");
  bool hasHomeLat = prefs.isKey("home_lat");
  _sys.homeLat = prefs.getDouble("home_lat", 41.3874);
  _sys.homeLon = prefs.getDouble("home_lon", 2.1686);
  _sys.panelDriver = panelDriverFromString(prefs.getString("driver", "GENERIC"));
  _sys.colorOrder = colorOrderFromString(prefs.getString("col_ord", "BRG"));

  prefs.end();

  // One-time migration from legacy per-app Flights location into system settings
  if (!hasHomeLat) {
    String flightsJson = getAppConfigJson("flights");
    if (!flightsJson.isEmpty()) {
      JsonDocument doc;
      if (deserializeJson(doc, flightsJson) == DeserializationError::Ok) {
        bool migrated = false;
        if (doc["home_lat"].is<double>() || doc["home_lat"].is<float>() || doc["home_lat"].is<int>()) {
          _sys.homeLat = doc["home_lat"].as<double>();
          migrated = true;
        }
        if (doc["home_lon"].is<double>() || doc["home_lon"].is<float>() || doc["home_lon"].is<int>()) {
          _sys.homeLon = doc["home_lon"].as<double>();
          migrated = true;
        }
        if (migrated) {
          saveSystem();
          return;
        }
      }
    }
  }
  clampLimits();
}

void ConfigManager::saveSystem() {
  clampLimits();
  Preferences prefs;
  if (!prefs.begin(NS_SYSTEM, false)) return;

  prefs.putString("wifi_ssid", _sys.wifiSsid);
  prefs.putString("wifi_pass", _sys.wifiPass);
  prefs.putString("hostname", _sys.hostname);
  prefs.putString("lang", languageToCode(_sys.language));
  prefs.putString("active_app", _sys.activeApp);
  prefs.putBool("power", _sys.displayPower);
  prefs.putUChar("bright", _sys.brightnessPct);
  prefs.putUChar("ceiling", _sys.brightnessCeilingPct);

  prefs.putBool("night_en", _sys.nightEnabled);
  prefs.putUShort("night_st", _sys.nightStartMin);
  prefs.putUShort("night_end", _sys.nightEndMin);
  prefs.putString("night_beh", nightBehaviorToString(_sys.nightBehavior));
  prefs.putUChar("night_dim", _sys.nightDimPct);
  prefs.putBool("night_ovr", _sys.nightAllowOverride);

  prefs.putString("tz", _sys.timezonePosix);
  prefs.putDouble("home_lat", _sys.homeLat);
  prefs.putDouble("home_lon", _sys.homeLon);
  prefs.putString("driver", panelDriverToString(_sys.panelDriver));
  prefs.putString("col_ord", colorOrderToString(_sys.colorOrder));

  prefs.end();
}

void ConfigManager::setWifiCredentials(const String& ssid, const String& pass) {
  _sys.wifiSsid = ssid;
  _sys.wifiPass = pass;
  saveSystem();
}

void ConfigManager::clearWifiCredentials() {
  _sys.wifiSsid = "";
  _sys.wifiPass = "";
  saveSystem();
}

void ConfigManager::factoryReset() {
  const char* namespaces[] = { NS_SYSTEM, NS_APPS, "mosaicos_fl" };
  for (const char* ns : namespaces) {
    Preferences prefs;
    if (prefs.begin(ns, false)) {
      prefs.clear();
      prefs.end();
    }
  }
  _sys = SystemConfig{};
}

bool ConfigManager::getAppEnabled(const char* appId, bool defaultVal) const {
  Preferences prefs;
  if (!prefs.begin(NS_APPS, true)) return defaultVal;
  String key = String("en_") + appId;
  bool val = prefs.getBool(key.c_str(), defaultVal);
  prefs.end();
  return val;
}

void ConfigManager::setAppEnabled(const char* appId, bool enabled) {
  Preferences prefs;
  if (!prefs.begin(NS_APPS, false)) return;
  String key = String("en_") + appId;
  prefs.putBool(key.c_str(), enabled);
  prefs.end();
}

String ConfigManager::getAppConfigJson(const char* appId) const {
  Preferences prefs;
  if (!prefs.begin(NS_APPS, true)) return "";
  String key = String("cf_") + appId;
  String val = prefs.getString(key.c_str(), "");
  prefs.end();
  return val;
}

void ConfigManager::setAppConfigJson(const char* appId, const String& json) {
  Preferences prefs;
  if (!prefs.begin(NS_APPS, false)) return;
  String key = String("cf_") + appId;
  prefs.putString(key.c_str(), json);
  prefs.end();
}

String ConfigManager::getInstalledFsMd5() const {
  Preferences prefs;
  if (!prefs.begin(NS_SYSTEM, true)) return "";
  String val = prefs.getString("fs_md5", "");
  prefs.end();
  return val;
}

void ConfigManager::setInstalledFsMd5(const String& md5) {
  Preferences prefs;
  if (!prefs.begin(NS_SYSTEM, false)) return;
  prefs.putString("fs_md5", md5);
  prefs.end();
}
