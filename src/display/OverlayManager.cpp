#include "OverlayManager.h"
#include "version.h"
#include <qrcode.h>

void OverlayManager::renderBootSplash(DisplayEngine& display) {
  display.drawMosaicLogo(20, 18);
  display.drawTextSmall(44, 29, MOSAICOS_NAME, DisplayEngine::color565(255, 255, 255), 0);
  display.drawTextSmall(44, 41, "v" MOSAICOS_VERSION, DisplayEngine::color565(56, 189, 248), 0);
}

void OverlayManager::renderApSetup(DisplayEngine& display, Language lang, bool apClientConnected) {
  if (!apClientConnected) {
    uint16_t amber = DisplayEngine::color565(251, 191, 36);
    uint16_t cyan  = DisplayEngine::color565(56, 189, 248);
    uint16_t white = DisplayEngine::color565(255, 255, 255);
    uint16_t muted = DisplayEngine::color565(148, 163, 184);

    display.drawWifiIcon(2, 3, amber);
    display.drawTextSmall(13, 11, I18n::get(lang, StringKey::STEP_1_2), amber, 0);
    display.drawTextSmall(2, 25, I18n::get(lang, StringKey::JOIN_WIFI), white, 0);
    display.drawTextSmall(2, 38, "MosaicOS-", cyan, 0);
    display.drawTextSmall(2, 47, "Setup", cyan, 0);
    display.drawTextSmall(2, 60, I18n::get(lang, StringKey::SCAN_QR), muted, 0);

    display.drawQrCodeV2("WIFI:T:nopass;S:" MOSAICOS_AP_SSID ";;", ECC_LOW, 69, 3);
  } else {
    uint16_t green = DisplayEngine::color565(52, 211, 153);
    uint16_t cyan  = DisplayEngine::color565(56, 189, 248);
    uint16_t white = DisplayEngine::color565(255, 255, 255);
    uint16_t muted = DisplayEngine::color565(148, 163, 184);

    display.drawWifiIcon(2, 3, green);
    display.drawTextSmall(13, 11, I18n::get(lang, StringKey::STEP_2_2), green, 0);
    display.drawTextSmall(2, 25, I18n::get(lang, StringKey::CONNECTED_BANG), green, 0);
    display.drawTextSmall(2, 38, I18n::get(lang, StringKey::OPEN_WEB), white, 0);
    display.drawTextSmall(2, 48, MOSAICOS_AP_IP_STR, cyan, 0);
    display.drawTextSmall(2, 60, I18n::get(lang, StringKey::OR_SCAN), muted, 0);

    display.drawQrCodeV2("http://" MOSAICOS_AP_IP_STR, ECC_MEDIUM, 69, 3);
  }
}

void OverlayManager::renderConnecting(DisplayEngine& display, Language lang, const String& ssid, uint32_t nowMs) {
  uint16_t cyan  = DisplayEngine::color565(56, 189, 248);
  uint16_t light = DisplayEngine::color565(203, 213, 225);
  uint16_t dim   = DisplayEngine::color565(30, 41, 59);

  display.drawWifiIcon(59, 8, cyan);
  display.drawTextSmall(64, 28, I18n::get(lang, StringKey::CONNECTING_TO), light, 1);

  String clipped = ssid.substring(0, 20);
  display.drawTextSmall(64, 41, clipped.c_str(), cyan, 1);

  uint8_t step = (nowMs / 320) % 4;
  for (uint8_t i = 0; i < 3; i++) {
    display.fillRect(54 + i * 8, 50, 4, 4, i < step ? cyan : dim);
  }
}

void OverlayManager::renderConnectedToast(DisplayEngine& display, Language lang, const String& hostname, const String& ip) {
  uint16_t green = DisplayEngine::color565(52, 211, 153);
  uint16_t cyan  = DisplayEngine::color565(56, 189, 248);
  uint16_t white = DisplayEngine::color565(255, 255, 255);

  display.drawRect(1, 1, 126, 62, green);
  display.drawTextSmall(64, 16, I18n::get(lang, StringKey::WIFI_CONNECTED), green, 1);
  String url = "http://" + hostname + ".local";
  display.drawTextSmall(64, 35, url.c_str(), cyan, 1);
  display.drawTextSmall(64, 50, ip.c_str(), white, 1);
}

void OverlayManager::renderConnectionLost(DisplayEngine& display, Language lang) {
  uint16_t red   = DisplayEngine::color565(239, 68, 68);
  uint16_t light = DisplayEngine::color565(203, 213, 225);
  uint16_t slate = DisplayEngine::color565(148, 163, 184);

  display.drawRect(1, 1, 126, 62, red);
  display.drawCrossedWifiIcon(59, 8, slate, red);
  display.drawTextSmall(64, 32, I18n::get(lang, StringKey::CONNECTION_LOST), red, 1);
  display.drawTextSmall(64, 48, I18n::get(lang, StringKey::RECONNECTING), light, 1);
}

void OverlayManager::renderBrightnessOsd(DisplayEngine& display, uint8_t val, uint8_t ceiling) {
  uint16_t bg   = DisplayEngine::color565(7, 13, 26);
  uint16_t cyan = DisplayEngine::color565(56, 189, 248);
  uint16_t white = DisplayEngine::color565(255, 255, 255);

  display.fillRect(10, 44, 108, 16, bg);
  display.drawRect(10, 44, 108, 16, cyan);
  int16_t barW = (70 * val) / max<uint8_t>(1, ceiling);
  display.fillRect(14, 49, barW, 6, cyan);

  char buf[8];
  snprintf(buf, sizeof(buf), "%u%%", val);
  display.drawTextSmall(113, 55, buf, white, 2);
}

void OverlayManager::renderOtaProgress(
  DisplayEngine& display,
  Language lang,
  uint8_t progress,
  const char* currentVersion,
  const String& targetVersion,
  uint8_t rebootCountdownSec
) {
  uint16_t cyan  = DisplayEngine::color565(56, 189, 248);
  uint16_t amber = DisplayEngine::color565(251, 191, 36);
  uint16_t slate = DisplayEngine::color565(71, 85, 105);
  uint16_t muted = DisplayEngine::color565(203, 213, 225);
  uint16_t green = DisplayEngine::color565(52, 211, 153);
  uint16_t white = DisplayEngine::color565(255, 255, 255);

  uint16_t titleColor = (rebootCountdownSec > 0) ? green : cyan;
  display.drawTextSmall(64, 14, I18n::get(lang, StringKey::UPDATING_OTA), titleColor, 1);

  String verText;
  uint16_t verColor = muted;
  if (!targetVersion.isEmpty()) {
    verText = String("v") + currentVersion + " -> v" + targetVersion;
    verColor = amber;
  } else {
    verText = String("v") + currentVersion;
  }
  if (display.measureTextSmall(verText.c_str()) <= 124) {
    display.drawTextSmall(64, 28, verText.c_str(), verColor, 1);
  } else {
    display.drawScrollingTextSmall(2, 28, 124, verText.c_str(), verColor, millis());
  }

  display.drawRect(14, 36, 100, 10, slate);
  int16_t barW = (96 * min<uint8_t>(100, progress)) / 100;
  display.fillRect(16, 38, barW, 6, green);

  char buf[32];
  if (rebootCountdownSec > 0) {
    snprintf(buf, sizeof(buf), I18n::get(lang, StringKey::OTA_REBOOTING_IN), static_cast<unsigned>(rebootCountdownSec));
  } else {
    snprintf(buf, sizeof(buf), "%u%%", progress);
  }
  display.drawTextSmall(64, 58, buf, white, 1);
}
