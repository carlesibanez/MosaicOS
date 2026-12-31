#pragma once

#include <Arduino.h>
#include <vector>
#include <math.h>
#include <time.h>
#include "core/I18n.h"

struct LocalizedCity {
  String en;
  String ca;

  const String& forLang(Language lang) const {
    return (lang == Language::CA && !ca.isEmpty()) ? ca : en;
  }
};

struct RouteCandidate {
  String originIata;
  String destIata;
  LocalizedCity originCity;
  LocalizedCity destCity;
  double origLat = NAN;
  double origLon = NAN;
  double destLat = NAN;
  double destLon = NAN;
  bool verifiedLive = false;
};

struct NearbyAircraft {
  String hex;
  String callsign;
  String flight;
  String airlineIcao;
  String airlineName;
  String aircraftType;
  String registration;
  String originIata;
  String destIata;
  LocalizedCity originCity;
  LocalizedCity destCity;
  uint32_t altM = 0;
  uint16_t speedKmh = 0;
  float distKm = 0.0f;
  int16_t trackDeg = -1;
  float progress = -1.0f;
};

enum class TrackedStatus : uint8_t {
  SCHEDULED = 0,
  DELAYED = 1,
  IN_AIR = 2,
  LANDED = 3
};

enum class TrackedSource : uint8_t {
  OPEN_LIVE = 0,
  AEROAPI = 1
};

struct TrackedFlight {
  bool active = false;
  TrackedStatus status = TrackedStatus::SCHEDULED;
  TrackedSource source = TrackedSource::OPEN_LIVE;

  String faFlightId;
  String flight;
  String callsign;
  String liveCallsign;
  String airlineIcao;
  String airlineName;
  String aircraftType;
  String registration;
  String originIata;
  String destIata;
  LocalizedCity originCity;
  LocalizedCity destCity;
  double origLat = NAN;
  double origLon = NAN;
  double destLat = NAN;
  double destLon = NAN;

  String flightDate;
  String scheduledDepHhmm = "--:--";
  String estimatedDepHhmm = "--:--";
  String etaHhmm = "--:--";
  String landedHhmm = "";
  uint32_t landedAtMs = 0;

  uint32_t altM = 0;
  uint16_t speedKmh = 0;
  int16_t trackDeg = -1;
  float progress = -1.0f;

  std::vector<RouteCandidate> candidateRoutes;
  uint32_t lastSeenMs = 0;
  uint32_t lastAltM = 0;
  double lastDestDistKm = NAN;
  uint32_t lastAeroApiPollMs = 0;
};

struct FlightAppConfig {
  double homeLat = 41.3874;
  double homeLon = 2.1686;
  uint16_t radiusKm = 15;
  bool useAviationUnits = false;
  uint8_t cycleIntervalS = 8;
  bool showProgressBar = true;
  bool overrideNightModeTracking = false;
  String aeroApiKey;
  String adsbLolApiKey;
  bool aeroApiNearbyEnabled = false;
  uint16_t aeroApiDailyLimit = 20;
};

struct FlightSearchParams {
  bool byRoute = false;
  String query;
  String origin;
  String destination;
  String date;
};

struct FlightSearchResponse {
  bool ok = false;
  int httpCode = 200;
  String error;
  std::vector<TrackedFlight> flights;
};

namespace FlightGeo {

inline double degToRad(double deg) {
  return deg * 0.017453292519943295;
}

inline double radToDeg(double rad) {
  return rad * 57.29577951308232;
}

inline double haversineKm(double lat1, double lon1, double lat2, double lon2) {
  constexpr double kEarthRadiusKm = 6371.0;
  double dLat = degToRad(lat2 - lat1);
  double dLon = degToRad(lon2 - lon1);
  double sLat = sin(dLat * 0.5);
  double sLon = sin(dLon * 0.5);
  double a = sLat * sLat + cos(degToRad(lat1)) * cos(degToRad(lat2)) * sLon * sLon;
  return kEarthRadiusKm * 2.0 * atan2(sqrt(a), sqrt(max(0.0, 1.0 - a)));
}

inline double initialBearingDeg(double lat1, double lon1, double lat2, double lon2) {
  double phi1 = degToRad(lat1);
  double phi2 = degToRad(lat2);
  double dLon = degToRad(lon2 - lon1);
  double y = sin(dLon) * cos(phi2);
  double x = cos(phi1) * sin(phi2) - sin(phi1) * cos(phi2) * cos(dLon);
  double deg = fmod(radToDeg(atan2(y, x)), 360.0);
  if (deg < 0.0) deg += 360.0;
  return deg;
}

inline double angularDiffDeg(double a, double b) {
  double d = fmod(a - b, 360.0);
  if (d < 0.0) d += 360.0;
  d = fabs(d);
  return (d > 180.0) ? (360.0 - d) : d;
}

inline bool isRouteGeometricallyPlausible(
  double origLat, double origLon,
  double destLat, double destLon,
  double acLat, double acLon,
  int16_t trackDeg
) {
  if (!isfinite(origLat) || !isfinite(origLon) ||
      !isfinite(destLat) || !isfinite(destLon) ||
      !isfinite(acLat) || !isfinite(acLon)) {
    return false;
  }
  double dDirect = haversineKm(origLat, origLon, destLat, destLon);
  if (dDirect < 15.0) return false;
  double dOrig = haversineKm(origLat, origLon, acLat, acLon);
  double dDest = haversineKm(acLat, acLon, destLat, destLon);
  if ((dOrig + dDest) > (dDirect * 1.25 + 100.0)) return false;

  if (trackDeg >= 0 && dOrig > 35.0 && dDest > 35.0) {
    double bearing = initialBearingDeg(acLat, acLon, destLat, destLon);
    if (angularDiffDeg(static_cast<double>(trackDeg), bearing) > 90.0) {
      return false;
    }
  }
  return true;
}

inline bool isGeneralAviationOrBizjet(const String& aircraftType, const String& ownerName, const String& callsign = "") {
  String cs = callsign;
  cs.trim();
  cs.toUpperCase();
  if (cs.length() >= 3) {
    String pfx = cs.substring(0, 3);
    static const char* const kGaPrefixes[] = {
      "EAX", "NJE", "VJT", "PTN", "LWG", "TLJ", "BSO", "ARK", "MJF", "FCA", "AJO", "AOJ", "GAC", "JFA"
    };
    for (const char* p : kGaPrefixes) {
      if (pfx == p) return true;
    }
  }
  String t = aircraftType;
  t.trim();
  t.toUpperCase();
  if (!t.isEmpty()) {
    static const char* const kGaTypes[] = {
      "C150", "C152", "C172", "C182", "C206", "C208",
      "DA20", "DA40", "DA42", "DA62",
      "P06T", "P208", "PA28", "PA34", "PA44", "PA46",
      "SIRA", "SR20", "SR22", "S22T", "SF50",
      "E50P", "E55P", "E35L", "PC12", "PC24",
      "C25A", "C25B", "C25C", "C510", "C525", "C550", "C560", "C56X", "C680", "C68A", "C700", "C750",
      "CL30", "CL35", "CL60", "GL5T", "GL7T", "GLEX",
      "FA50", "FA7X", "FA8X", "F2TH", "F900",
      "LJ35", "LJ45", "LJ60", "LJ75", "H25B",
      "BE20", "BE36", "BE40", "B350",
      "TBM7", "TBM8", "TBM9", "P180",
      "G150", "G280", "G550", "G650", "GA5C", "GA6C", "GLF4", "GLF5", "GLF6",
      "HDJT", "PRM1", "EA50",
      "R44", "R66", "EC35", "EC45", "AS50", "AS55", "AW09", "A109", "A139", "B407", "B429", "G2CA"
    };
    for (const char* code : kGaTypes) {
      if (t == code) return true;
    }
  }
  String o = ownerName;
  o.trim();
  o.toLowerCase();
  if (o == "private" || o.indexOf("aeroclub") >= 0 || o.indexOf("flight school") >= 0 || o.indexOf("aviation school") >= 0) {
    return true;
  }
  return false;
}

inline float computeProgress(double origLat, double origLon, double destLat, double destLon, double acLat, double acLon) {
  if (!isfinite(origLat) || !isfinite(origLon) ||
      !isfinite(destLat) || !isfinite(destLon) ||
      !isfinite(acLat) || !isfinite(acLon)) {
    return -1.0f;
  }
  double dOrig = haversineKm(origLat, origLon, acLat, acLon);
  double dDest = haversineKm(acLat, acLon, destLat, destLon);
  double total = dOrig + dDest;
  if (total < 10.0) return -1.0f;
  float ratio = static_cast<float>(dOrig / total);
  if (ratio < 0.02f) ratio = 0.02f;
  if (ratio > 0.98f) ratio = 0.98f;
  return ratio;
}

inline String currentLocalHhmm() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "--:--";
  struct tm tmLocal{};
  localtime_r(&now, &tmLocal);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
  return String(buf);
}

inline String todayIsoDate() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "2026-01-01";
  struct tm tmLocal{};
  localtime_r(&now, &tmLocal);
  char buf[16];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tmLocal.tm_year + 1900, tmLocal.tm_mon + 1, tmLocal.tm_mday);
  return String(buf);
}

inline String estimateEtaHhmm(double acLat, double acLon, double destLat, double destLon, uint16_t speedKmh) {
  if (!isfinite(acLat) || !isfinite(acLon) || !isfinite(destLat) || !isfinite(destLon)) {
    return "--:--";
  }
  time_t now = time(nullptr);
  if (now < 1700000000) return "--:--";
  double remKm = haversineKm(acLat, acLon, destLat, destLon);
  double spd = max(180.0, static_cast<double>(speedKmh > 0 ? speedKmh : 750));
  int mins = max(5, static_cast<int>(lround((remKm / spd) * 60.0)) + 12);
  time_t etaEpoch = now + static_cast<time_t>(mins) * 60;
  struct tm tmEta{};
  localtime_r(&etaEpoch, &tmEta);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", tmEta.tm_hour, tmEta.tm_min);
  return String(buf);
}

inline int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

inline String isoToLocalHhmm(const String& iso) {
  if (iso.length() < 16) return "";
  int yr = 0, mo = 0, da = 0, hr = 0, mi = 0, se = 0;
  if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &yr, &mo, &da, &hr, &mi, &se) < 5) {
    return "";
  }
  int64_t days = daysFromCivil(yr, static_cast<unsigned>(mo), static_cast<unsigned>(da));
  time_t epoch = static_cast<time_t>(days * 86400LL + hr * 3600LL + mi * 60LL + se);
  struct tm tmLocal{};
  localtime_r(&epoch, &tmLocal);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
  return String(buf);
}

inline String normalizeIdent(const String& raw) {
  String out;
  out.reserve(raw.length());
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if (isalnum(static_cast<unsigned char>(c))) {
      out += static_cast<char>(toupper(static_cast<unsigned char>(c)));
    }
  }
  return out;
}

inline const char* headingToCardinal(int16_t deg, Language lang) {
  if (deg < 0) return "";
  int norm = ((deg % 360) + 360) % 360;
  int idx = ((norm + 22) / 45) % 8;
  static const char* const DIRS_EN[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  static const char* const DIRS_CA[8] = {"N", "NE", "E", "SE", "S", "SO", "O", "NO"};
  return (lang == Language::CA) ? DIRS_CA[idx] : DIRS_EN[idx];
}

inline String mapAliasLogo(const String& code) {
  struct AliasPair { const char* src; const char* target; };
  static const AliasPair ALIASES[] = {
    {"RYS", "RYR"}, {"MAY", "RYR"}, {"LDM", "RYR"}, {"RUK", "RYR"},
    {"EJU", "EZY"}, {"EZS", "EZY"},
    {"CLH", "DLH"}, {"OCN", "DLH"}, {"VLX", "DLH"},
    {"ANE", "IBE"},
    {"HOP", "AFR"},
    {"KLC", "KLM"},
    {"CFE", "BAW"}, {"EFW", "BAW"},
    {"WMT", "WZZ"}, {"WUK", "WZZ"}, {"WAZ", "WZZ"},
    {"SZS", "SAS"}, {"SVS", "SAS"}, {"BCY", "SAS"},
    {"NOZ", "NAX"}, {"NSZ", "NAX"},
    {"TVF", "TRA"},
    {"EWL", "EWG"},
    {"PGA", "TAP"}
  };
  String upper = code;
  upper.trim();
  upper.toUpperCase();
  if (upper.isEmpty()) return "";
  for (const auto& pair : ALIASES) {
    if (upper == pair.src) return String(pair.target);
  }
  return upper;
}

inline String resolveLogoIcao(const String& icao, const String& operatorFlag = "") {
  String mapped = mapAliasLogo(icao);
  if (!mapped.isEmpty()) return mapped;
  mapped = mapAliasLogo(operatorFlag);
  if (!mapped.isEmpty()) return mapped;
  return "GENERIC";
}

inline bool lookupBuiltInAirport(const String& iata, LocalizedCity& cityOut, double& latOut, double& lonOut) {
  struct AirportInfo {
    const char* iata;
    double lat;
    double lon;
    const char* en;
    const char* ca;
  };
  static const AirportInfo KNOWN[] = {
    {"BCN",  41.2971,   2.0785, "Barcelona", "Barcelona"},
    {"MAD",  40.4719,  -3.5626, "Madrid",    "Madrid"},
    {"PMI",  39.5517,   2.7388, "Palma",     "Palma"},
    {"IBZ",  38.8729,   1.3731, "Ibiza",     "Eivissa"},
    {"MAH",  39.8626,   4.2186, "Menorca",   "Menorca"},
    {"VLC",  39.4893,  -0.4816, "Valencia",  "València"},
    {"AGP",  36.6749,  -4.4991, "Malaga",    "Màlaga"},
    {"SVQ",  37.4180,  -5.8931, "Seville",   "Sevilla"},
    {"BIO",  43.3011,  -2.9106, "Bilbao",    "Bilbao"},
    {"LHR",  51.4700,  -0.4543, "London",    "Londres"},
    {"LGW",  51.1537,  -0.1821, "London",    "Londres"},
    {"STN",  51.8850,   0.2350, "London",    "Londres"},
    {"CDG",  49.0097,   2.5479, "Paris",     "París"},
    {"ORY",  48.7262,   2.3652, "Paris",     "París"},
    {"AMS",  52.3105,   4.7683, "Amsterdam", "Amsterdam"},
    {"FRA",  50.0379,   8.5622, "Frankfurt", "Frankfurt"},
    {"MUC",  48.3537,  11.7750, "Munich",    "Munic"},
    {"ZRH",  47.4582,   8.5555, "Zurich",    "Zuric"},
    {"GVA",  46.2381,   6.1089, "Geneva",    "Ginebra"},
    {"FCO",  41.8003,  12.2389, "Rome",      "Roma"},
    {"MXP",  45.6301,   8.7255, "Milan",     "Milà"},
    {"LIS",  38.7756,  -9.1354, "Lisbon",    "Lisboa"},
    {"OPO",  41.2481,  -8.6814, "Porto",     "Porto"},
    {"BRU",  50.9014,   4.4844, "Brussels",  "Brussel·les"},
    {"VIE",  48.1103,  16.5697, "Vienna",    "Viena"},
    {"DUB",  53.4264,  -6.2499, "Dublin",    "Dublín"},
    {"CPH",  55.6180,  12.6508, "Copenhagen","Copenhaguen"},
    {"IST",  41.2753,  28.7519, "Istanbul",  "Istanbul"},
    {"ATH",  37.9364,  23.9445, "Athens",    "Atenes"},
    {"DXB",  25.2532,  55.3657, "Dubai",     "Dubai"},
    {"DOH",  25.2731,  51.6081, "Doha",      "Doha"},
    {"JFK",  40.6413, -73.7781, "New York",  "Nova York"},
    {"EWR",  40.6895, -74.1745, "New York",  "Nova York"},
    {"BOS",  42.3656, -71.0096, "Boston",    "Boston"},
    {"MIA",  25.7959, -80.2870, "Miami",     "Miami"},
    {"YYZ",  43.6777, -79.6248, "Toronto",   "Toronto"},
    {"GRU", -23.4356, -46.4731, "Sao Paulo", "São Paulo"},
    {"BOG",   4.7016, -74.1469, "Bogota",    "Bogotà"}
  };

  for (const auto& ap : KNOWN) {
    if (iata.equalsIgnoreCase(ap.iata)) {
      cityOut.en = ap.en;
      cityOut.ca = ap.ca;
      latOut = ap.lat;
      lonOut = ap.lon;
      return true;
    }
  }
  return false;
}

} // namespace FlightGeo
