#pragma once

#include <Arduino.h>

enum class Language : uint8_t {
  EN = 0,
  CA = 1
};

inline const char* languageToCode(Language lang) {
  return lang == Language::CA ? "ca" : "en";
}

inline Language languageFromCode(const String& code) {
  return code == "ca" ? Language::CA : Language::EN;
}

enum class StringKey : uint16_t {
  STEP_1_2 = 0,
  STEP_2_2,
  JOIN_WIFI,
  SCAN_QR,
  CONNECTED_BANG,
  OPEN_WEB,
  OR_SCAN,
  CONNECTING_TO,
  WIFI_CONNECTED,
  CONNECTION_LOST,
  RECONNECTING,
  UPDATING_OTA,
  OTA_REBOOTING_IN,
  CLOCK_NAME,
  CLOCK_DESC,
  CFG_24H,
  CFG_SECONDS,
  CFG_DATE,
  CFG_SHOW_WEATHER,
  CFG_ACCENT_COLOR,
  CFG_OVERRIDE_NIGHT,
  COLOR_SKY,
  COLOR_WHITE,
  COLOR_AMBER,
  COLOR_EMERALD,
  COLOR_RED,
  COLOR_VIOLET,
  FLIGHTS_NAME,
  FLIGHTS_DESC,
  CFG_FLIGHT_LOCATION,
  CFG_SEARCH_RADIUS,
  CFG_UNITS,
  UNITS_METRIC,
  UNITS_AVIATION,
  CFG_CYCLE_INTERVAL,
  CFG_PROGRESS_BAR,
  CFG_OVERRIDE_NIGHT_TRACK,
  CFG_AEROAPI_KEY,
  CFG_ADSBLOL_KEY,
  CFG_AEROAPI_NEARBY,
  CFG_AEROAPI_DAILY_LIMIT,
  CFG_SECTION_APIS,
  CFG_HINT_ADSBLOL,
  CFG_HINT_AEROAPI,
  CFG_HINT_AERO_NEARBY,
  CFG_HINT_AERO_LIMIT,
  COUNT
};

class I18n {
public:
  static const char* get(Language lang, StringKey key);
  static String formatShortDate(Language lang, int wday, int mday, int mon);
};
