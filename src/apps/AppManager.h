#pragma once

#include <Arduino.h>
#include <vector>
#include "App.h"
#include "core/ConfigManager.h"

struct AppEntry {
  App* instance = nullptr;
  bool enabled = false;
};

class AppManager {
public:
  void registerApp(App* app);
  void begin(ConfigManager& cfg);

  const std::vector<AppEntry>& entries() const { return _apps; }
  App* activeApp() const;
  String activeAppId() const { return _activeId; }
  bool isAppEnabled(const String& id) const;

  bool setActiveApp(const String& id, ConfigManager& cfg);
  bool setAppEnabled(const String& id, bool enabled, ConfigManager& cfg, String& errOut);
  bool updateAppConfig(const String& id, JsonObjectConst incoming, ConfigManager& cfg, String& errOut);
  bool cycleNextApp(ConfigManager& cfg);

  bool activeAppInhibitsNightMode() const;
  App* takeoverApp(uint32_t nowMs) const;
  bool effectiveInhibitsNightMode(uint32_t nowMs) const;
  void tickEnabledApps(uint32_t nowMs, const AppContext& ctx);
  void writeAppsJson(JsonDocument& doc) const;

private:
  AppEntry* findEntry(const String& id);
  const AppEntry* findEntry(const String& id) const;

  std::vector<AppEntry> _apps;
  String _activeId;
};
