#include "AppManager.h"

void AppManager::registerApp(App* app) {
  if (!app) return;
  _apps.push_back({app, app->defaultEnabled()});
}

void AppManager::begin(ConfigManager& cfg) {
  for (auto& entry : _apps) {
    entry.enabled = entry.instance->alwaysEnabled()
      ? true
      : cfg.getAppEnabled(entry.instance->id(), entry.instance->defaultEnabled());
    String savedJson = cfg.getAppConfigJson(entry.instance->id());
    if (!savedJson.isEmpty()) {
      JsonDocument doc;
      if (deserializeJson(doc, savedJson) == DeserializationError::Ok && doc.is<JsonObject>()) {
        entry.instance->applyConfig(doc.as<JsonObjectConst>());
      }
    }
    if (entry.enabled) {
      entry.instance->onEnable();
    }
  }

  // Ensure at least one app is enabled
  bool anyEnabled = false;
  for (const auto& entry : _apps) {
    if (entry.enabled) {
      anyEnabled = true;
      break;
    }
  }
  if (!anyEnabled && !_apps.empty()) {
    _apps[0].enabled = true;
    cfg.setAppEnabled(_apps[0].instance->id(), true);
    _apps[0].instance->onEnable();
  }

  _activeId = cfg.system().activeApp;
  AppEntry* current = findEntry(_activeId);
  if (!current || !current->enabled) {
    for (auto& entry : _apps) {
      if (entry.enabled) {
        _activeId = entry.instance->id();
        cfg.systemMutable().activeApp = _activeId;
        cfg.saveSystem();
        break;
      }
    }
  }

  if (App* a = activeApp()) {
    a->onEnter();
  }
}

AppEntry* AppManager::findEntry(const String& id) {
  for (auto& entry : _apps) {
    if (id == entry.instance->id()) return &entry;
  }
  return nullptr;
}

const AppEntry* AppManager::findEntry(const String& id) const {
  for (const auto& entry : _apps) {
    if (id == entry.instance->id()) return &entry;
  }
  return nullptr;
}

App* AppManager::activeApp() const {
  const AppEntry* e = findEntry(_activeId);
  return e ? e->instance : nullptr;
}

bool AppManager::setActiveApp(const String& id, ConfigManager& cfg) {
  AppEntry* target = findEntry(id);
  if (!target || !target->enabled) return false;
  if (_activeId == id) return true;

  if (App* prev = activeApp()) {
    prev->onExit();
  }
  _activeId = id;
  cfg.systemMutable().activeApp = id;
  cfg.saveSystem();
  target->instance->onEnter();
  return true;
}

bool AppManager::setAppEnabled(const String& id, bool enabled, ConfigManager& cfg, String& errOut) {
  AppEntry* target = findEntry(id);
  if (!target) {
    errOut = "App not found";
    return false;
  }

  if (!enabled && target->instance->alwaysEnabled()) {
    errOut = "Default app cannot be disabled";
    return false;
  }

  if (!enabled && target->enabled) {
    size_t enabledCount = 0;
    for (const auto& e : _apps) {
      if (e.enabled) enabledCount++;
    }
    if (enabledCount <= 1) {
      errOut = "At least one app must remain enabled";
      return false;
    }
  }

  if (target->enabled == enabled) return true;
  target->enabled = enabled;
  cfg.setAppEnabled(target->instance->id(), enabled);

  if (enabled) {
    target->instance->onEnable();
  } else {
    if (_activeId == id) {
      target->instance->onExit();
      for (auto& e : _apps) {
        if (e.enabled) {
          _activeId = e.instance->id();
          cfg.systemMutable().activeApp = _activeId;
          cfg.saveSystem();
          e.instance->onEnter();
          break;
        }
      }
    }
    target->instance->onDisable();
  }
  return true;
}

bool AppManager::updateAppConfig(const String& id, JsonObjectConst incoming, ConfigManager& cfg, String& errOut) {
  AppEntry* target = findEntry(id);
  if (!target) {
    errOut = "App not found";
    return false;
  }
  if (!target->instance->applyConfig(incoming)) {
    errOut = "Invalid configuration option";
    return false;
  }
  JsonDocument doc;
  JsonObject obj = doc.to<JsonObject>();
  target->instance->writeConfig(obj);
  String serialized;
  serializeJson(doc, serialized);
  cfg.setAppConfigJson(target->instance->id(), serialized);
  return true;
}

bool AppManager::cycleNextApp(ConfigManager& cfg) {
  std::vector<AppEntry*> enabledList;
  for (auto& e : _apps) {
    if (e.enabled) enabledList.push_back(&e);
  }
  if (enabledList.size() <= 1) return false;
  for (size_t i = 0; i < enabledList.size(); i++) {
    if (_activeId == enabledList[i]->instance->id()) {
      AppEntry* next = enabledList[(i + 1) % enabledList.size()];
      return setActiveApp(next->instance->id(), cfg);
    }
  }
  return false;
}

bool AppManager::isAppEnabled(const String& id) const {
  const AppEntry* e = findEntry(id);
  return e ? e->enabled : false;
}

bool AppManager::activeAppInhibitsNightMode() const {
  App* a = activeApp();
  return a ? a->inhibitsNightMode() : false;
}

App* AppManager::takeoverApp(uint32_t nowMs) const {
  for (const auto& entry : _apps) {
    if (entry.enabled && entry.instance && entry.instance->wantsDisplayTakeover(nowMs)) {
      return entry.instance;
    }
  }
  return nullptr;
}

bool AppManager::effectiveInhibitsNightMode(uint32_t nowMs) const {
  if (App* tk = takeoverApp(nowMs)) {
    return tk->takeoverInhibitsNightMode(nowMs);
  }
  return activeAppInhibitsNightMode();
}

void AppManager::tickEnabledApps(uint32_t nowMs, const AppContext& ctx) {
  for (auto& entry : _apps) {
    if (entry.enabled && entry.instance) {
      entry.instance->update(nowMs, ctx);
    }
  }
}

void AppManager::writeAppsJson(JsonDocument& doc) const {
  doc["active_app"] = _activeId;
  JsonArray arr = doc["apps"].to<JsonArray>();
  for (const auto& entry : _apps) {
    JsonObject obj = arr.add<JsonObject>();
    obj["id"] = entry.instance->id();
    obj["version"] = entry.instance->version();
    obj["enabled"] = entry.enabled;
    obj["always_enabled"] = entry.instance->alwaysEnabled();

    JsonObject name = obj["name"].to<JsonObject>();
    name["en"] = I18n::get(Language::EN, entry.instance->nameKey());
    name["ca"] = I18n::get(Language::CA, entry.instance->nameKey());

    JsonObject desc = obj["description"].to<JsonObject>();
    desc["en"] = I18n::get(Language::EN, entry.instance->descriptionKey());
    desc["ca"] = I18n::get(Language::CA, entry.instance->descriptionKey());

    JsonObject cfgObj = obj["config"].to<JsonObject>();
    entry.instance->writeConfig(cfgObj);

    JsonArray schemaArr = obj["schema"].to<JsonArray>();
    entry.instance->writeConfigSchema(schemaArr);
  }
}
