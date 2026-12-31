#include "TimeManager.h"
#include "I18n.h"
#include <time.h>

void TimeManager::begin(const String& timezonePosix) {
  _tz = timezonePosix.isEmpty() ? "CET-1CEST,M3.5.0,M10.5.0/3" : timezonePosix;
  setenv("TZ", _tz.c_str(), 1);
  tzset();
}

void TimeManager::applyTimezone(const String& timezonePosix) {
  _tz = timezonePosix.isEmpty() ? "CET-1CEST,M3.5.0,M10.5.0/3" : timezonePosix;
  if (_ntpConfigured) {
    configTzTime(_tz.c_str(), "pool.ntp.org", "time.google.com");
  } else {
    setenv("TZ", _tz.c_str(), 1);
    tzset();
  }
}

void TimeManager::syncNtp() {
  // ESP-IDF SNTP runs automatically on ~1h intervals once configured;
  // between syncs the on-chip RTC keeps accurate time locally.
  configTzTime(_tz.c_str(), "pool.ntp.org", "time.google.com");
  _ntpConfigured = true;
}

TimeSnapshot TimeManager::snapshot() const {
  TimeSnapshot snap;
  time_t now = time(nullptr);
  if (now < 1700000000) {
    // Time not yet synced from NTP
    snap.valid = false;
    snap.hhmm = "--:--";
    snap.secStr = "--";
    snap.dateEn = "Syncing time...";
    snap.dateCa = "Sincronitzant...";
    return snap;
  }

  struct tm tmInfo;
  localtime_r(&now, &tmInfo);
  snap.valid = true;
  snap.hour = tmInfo.tm_hour;
  snap.minute = tmInfo.tm_min;
  snap.second = tmInfo.tm_sec;
  snap.wday = tmInfo.tm_wday;
  snap.mday = tmInfo.tm_mday;
  snap.mon = tmInfo.tm_mon;
  snap.totalMinutes = static_cast<uint16_t>(snap.hour * 60 + snap.minute);

  char hm[8];
  char ss[4];
  snprintf(hm, sizeof(hm), "%02d:%02d", snap.hour, snap.minute);
  snprintf(ss, sizeof(ss), "%02d", snap.second);
  snap.hhmm = String(hm);
  snap.secStr = String(ss);
  snap.dateEn = I18n::formatShortDate(Language::EN, snap.wday, snap.mday, snap.mon);
  snap.dateCa = I18n::formatShortDate(Language::CA, snap.wday, snap.mday, snap.mon);
  return snap;
}

bool TimeManager::isInNightWindow(const SystemConfig& cfg, uint16_t currentMinutes) {
  if (!cfg.nightEnabled) return false;
  uint16_t start = cfg.nightStartMin % 1440;
  uint16_t end = cfg.nightEndMin % 1440;
  if (start == end) return false;
  if (start < end) {
    return currentMinutes >= start && currentMinutes < end;
  }
  return currentMinutes >= start || currentMinutes < end;
}
