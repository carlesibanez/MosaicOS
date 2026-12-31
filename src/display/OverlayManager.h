#pragma once

#include <Arduino.h>
#include "DisplayEngine.h"
#include "core/I18n.h"

struct OverlayState {
  bool otaActive = false;
  uint8_t otaProgress = 0;

  bool bootActive = false;
  bool connectingActive = false;
  String connectingSsid;

  bool connectionLostActive = false;
  bool connectedToastActive = false;
  String hostname;
  String ip;

  bool brightnessOsdActive = false;
  uint8_t brightnessVal = 0;
  uint8_t brightnessCeiling = 45;
};

class OverlayManager {
public:
  void renderBootSplash(DisplayEngine& display);
  void renderApSetup(DisplayEngine& display, Language lang, bool apClientConnected);
  void renderConnecting(DisplayEngine& display, Language lang, const String& ssid, uint32_t nowMs);
  void renderConnectedToast(DisplayEngine& display, Language lang, const String& hostname, const String& ip);
  void renderConnectionLost(DisplayEngine& display, Language lang);
  void renderBrightnessOsd(DisplayEngine& display, uint8_t val, uint8_t ceiling);
  void renderOtaProgress(
    DisplayEngine& display,
    Language lang,
    uint8_t progress,
    const char* currentVersion,
    const String& targetVersion,
    uint8_t rebootCountdownSec = 0
  );
};
