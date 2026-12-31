#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "core/ConfigManager.h"
#include "core/I18n.h"
#include "core/TimeManager.h"
#include "display/DisplayEngine.h"

struct AppContext {
  const SystemConfig& system;
  const TimeSnapshot& time;
  Language lang;
  bool isDimmedNightMode;
  bool wifiConnected = true;
};

class App {
public:
  virtual ~App() = default;

  virtual const char* id() const = 0;
  virtual const char* version() const = 0;
  virtual StringKey nameKey() const = 0;
  virtual StringKey descriptionKey() const = 0;
  virtual bool defaultEnabled() const { return false; }
  virtual bool alwaysEnabled() const { return false; }

  virtual void onEnable() {}
  virtual void onDisable() {}
  virtual void onEnter() {}
  virtual void onExit() {}

  virtual void update(uint32_t nowMs, const AppContext& ctx) = 0;
  virtual void render(DisplayEngine& display, const AppContext& ctx) = 0;

  // Platform integration hooks
  virtual bool inhibitsNightMode() const { return false; }
  virtual bool wantsDisplayTakeover(uint32_t nowMs) const { (void)nowMs; return false; }
  virtual bool takeoverInhibitsNightMode(uint32_t nowMs) const { (void)nowMs; return false; }
  virtual void renderTakeover(DisplayEngine& display, const AppContext& ctx) { (void)display; (void)ctx; }
  virtual void writeConfigSchema(JsonArray& fields) const {}
  virtual void writeConfig(JsonObject& out) const {}
  virtual bool applyConfig(JsonObjectConst in) { return true; }
};
