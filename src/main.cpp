#include <Arduino.h>
#include "version.h"
#include "hardware_config.h"
#include "core/ConfigManager.h"
#include "core/I18n.h"
#include "core/TimeManager.h"
#include "core/ButtonController.h"
#include "core/StateBus.h"
#include "display/DisplayEngine.h"
#include "display/OverlayManager.h"
#include "apps/AppManager.h"
#include "apps/clock/ClockApp.h"
#include "apps/flights/FlightApp.h"
#include "net/WifiProvisioning.h"
#include "net/OtaManager.h"
#include "net/WebApiServer.h"
#include "net/TlsLock.h"

namespace {
  ConfigManager gConfig;
  TimeManager gTime;
  ButtonController gButtons;
  StateBus gBus;
  DisplayEngine gDisplay;
  OverlayManager gOverlays;
  AppManager gApps;
  ClockApp gClockApp;
  FlightApp gFlightApp;
  WifiProvisioning gWifi;
  OtaManager gOta;
  WebApiServer gWeb;

  uint32_t gBootSplashUntilMs = 0;
  uint32_t gBrightnessOsdUntilMs = 0;
  uint32_t gLastFrameMs = 0;
}

void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println("\n[MosaicOS] Booting v" MOSAICOS_VERSION);

  TlsLock::begin();
  gConfig.begin();
  gTime.begin(gConfig.system().timezonePosix);
  gButtons.begin();

  if (!gDisplay.begin(gConfig.system().panelDriver, gConfig.system().colorOrder)) {
    Serial.println("[MosaicOS] ERROR: DisplayEngine initialization failed!");
  }

  // Register built-in apps (additional apps plug in right here)
  gFlightApp.setFallbackClock(&gClockApp);
  gApps.registerApp(&gClockApp);
  gApps.registerApp(&gFlightApp);
  gApps.begin(gConfig);

  gWifi.begin(gConfig, gTime);
  gWeb.begin(gConfig, gTime, gApps, gClockApp, gFlightApp, gWifi, gOta, gDisplay);

  gBootSplashUntilMs = millis() + 2000;
}

void loop() {
  uint32_t nowMs = millis();

  // 1. Network, Captive Portal DNS & OTA maintenance
  gWifi.loop(nowMs);
  gOta.loop(nowMs);

  // 2. Physical onboard UP / DOWN buttons
  ButtonEvent btn = gButtons.poll(nowMs);
  if (btn != ButtonEvent::NONE) {
    SystemConfig& sys = gConfig.systemMutable();
    if (btn == ButtonEvent::UP_SHORT) {
      sys.brightnessPct = min<uint8_t>(sys.brightnessPct + 5, sys.brightnessCeilingPct);
      gConfig.saveSystem();
      gBrightnessOsdUntilMs = nowMs + 2000;
      gBus.publish("brightness", String(sys.brightnessPct).c_str());
    } else if (btn == ButtonEvent::DOWN_SHORT) {
      sys.brightnessPct = (sys.brightnessPct > 5) ? (sys.brightnessPct - 5) : 0;
      gConfig.saveSystem();
      gBrightnessOsdUntilMs = nowMs + 2000;
      gBus.publish("brightness", String(sys.brightnessPct).c_str());
    } else if (btn == ButtonEvent::UP_LONG) {
      if (gApps.cycleNextApp(gConfig)) {
        gBus.publish("active_app", gApps.activeAppId().c_str());
      }
    } else if (btn == ButtonEvent::DOWN_LONG) {
      gWifi.enterApSetup();
      gBus.publish("mode", "ap");
    }
  }

  // 3. Render frame at ~25 FPS (40 ms interval)
  if ((nowMs - gLastFrameMs) < 40) {
    delay(2);
    return;
  }
  gLastFrameMs = nowMs;

  if (gOta.isUpdating()) {
    gDisplay.setBrightnessPct(max<uint8_t>(30, gConfig.system().brightnessPct), gConfig.system().brightnessCeilingPct);
    gDisplay.beginFrame();
    gOverlays.renderOtaProgress(
      gDisplay,
      gConfig.system().language,
      gOta.progress(),
      MOSAICOS_VERSION,
      gOta.targetVersion(),
      gOta.rebootCountdownSec()
    );
    gDisplay.endFrame();
    return;
  }

  const SystemConfig& sys = gConfig.system();
  const Language lang = sys.language;

  if (nowMs < gBootSplashUntilMs) {
    gDisplay.setBrightnessPct(max<uint8_t>(35, sys.brightnessPct), sys.brightnessCeilingPct);
    gDisplay.beginFrame();
    gOverlays.renderBootSplash(gDisplay);
    gDisplay.endFrame();
    return;
  }

  if (gWifi.state() == WifiState::AP_SETUP) {
    gDisplay.setBrightnessPct(max<uint8_t>(35, sys.brightnessPct), sys.brightnessCeilingPct);
    gDisplay.beginFrame();
    gOverlays.renderApSetup(gDisplay, lang, gWifi.apClientConnected());
    gDisplay.endFrame();
    return;
  }

  if (gWifi.state() == WifiState::STA_CONNECTING) {
    gDisplay.setBrightnessPct(max<uint8_t>(35, sys.brightnessPct), sys.brightnessCeilingPct);
    gDisplay.beginFrame();
    gOverlays.renderConnecting(gDisplay, lang, sys.wifiSsid, nowMs);
    gDisplay.endFrame();
    return;
  }

  if (gWifi.isConnectionLostActive(nowMs)) {
    gDisplay.setBrightnessPct(max<uint8_t>(30, sys.brightnessPct), sys.brightnessCeilingPct);
    gDisplay.beginFrame();
    gOverlays.renderConnectionLost(gDisplay, lang);
    gDisplay.endFrame();
    return;
  }

  // Evaluate Night Mode with two-level override
  TimeSnapshot timeSnap = gTime.snapshot();
  bool inNightWindow = timeSnap.valid && TimeManager::isInNightWindow(sys, timeSnap.totalMinutes);
  bool appInhibits = gApps.effectiveInhibitsNightMode(nowMs);
  bool nightOverridden = inNightWindow && sys.nightAllowOverride && appInhibits;
  bool nightActive = inNightWindow && !nightOverridden;

  AppContext ctx{sys, timeSnap, lang, nightActive, gWifi.isStaConnected()};
  gApps.tickEnabledApps(nowMs, ctx);

  if (!sys.displayPower || (nightActive && sys.nightBehavior == NightBehavior::OFF)) {
    gDisplay.setBrightnessPct(0, sys.brightnessCeilingPct);
    gDisplay.beginFrame();
    gDisplay.endFrame();
    return;
  }

  uint8_t targetBright = nightActive
    ? min<uint8_t>(sys.nightDimPct, sys.brightnessCeilingPct)
    : sys.brightnessPct;
  gDisplay.setBrightnessPct(targetBright, sys.brightnessCeilingPct);

  gDisplay.beginFrame();
  if (gWifi.isConnectedToastActive(nowMs)) {
    gOverlays.renderConnectedToast(gDisplay, lang, sys.hostname, gWifi.ipString());
  } else {
    if (App* tk = gApps.takeoverApp(nowMs)) {
      tk->renderTakeover(gDisplay, ctx);
    } else if (App* app = gApps.activeApp()) {
      app->render(gDisplay, ctx);
    }

    if (gWifi.state() == WifiState::STA_LOST) {
      uint16_t iconCol = nightActive ? DisplayEngine::color565(100, 116, 139) : DisplayEngine::color565(148, 163, 184);
      uint16_t slashCol = nightActive ? DisplayEngine::color565(153, 27, 27) : DisplayEngine::color565(239, 68, 68);
      gDisplay.drawCrossedWifiIcon(116, 3, iconCol, slashCol);
    }
  }

  if (nowMs < gBrightnessOsdUntilMs) {
    gOverlays.renderBrightnessOsd(gDisplay, sys.brightnessPct, sys.brightnessCeilingPct);
  }
  gDisplay.endFrame();
}
