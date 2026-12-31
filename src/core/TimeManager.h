#pragma once

#include <Arduino.h>
#include "ConfigManager.h"

struct TimeSnapshot {
  bool valid = false;
  int hour = 0;
  int minute = 0;
  int second = 0;
  int wday = 0;
  int mday = 1;
  int mon = 0;
  uint16_t totalMinutes = 0;
  String hhmm = "--:--";
  String secStr = "00";
  String dateEn;
  String dateCa;
};

class TimeManager {
public:
  void begin(const String& timezonePosix);
  void applyTimezone(const String& timezonePosix);
  void syncNtp();

  TimeSnapshot snapshot() const;
  static bool isInNightWindow(const SystemConfig& cfg, uint16_t currentMinutes);

private:
  String _tz;
  bool _ntpConfigured = false;
};
