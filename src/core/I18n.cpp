#include "I18n.h"

namespace {
  const char* const STR_EN[static_cast<size_t>(StringKey::COUNT)] = {
    "STEP 1/2",
    "STEP 2/2",
    "Join Wi-Fi",
    "Scan QR ->",
    "Connected!",
    "Open web:",
    "or scan ->",
    "CONNECTING TO:",
    "WI-FI CONNECTED",
    "CONNECTION LOST",
    "Reconnecting...",
    "Installing update...",
    "Rebooting in %us...",
    "Digital Clock",
    "Clean high-contrast digital clock with localized date.",
    "24-hour format",
    "Show seconds",
    "Show date",
    "Show weather & temperature",
    "Accent color",
    "Keep display on during Night Mode",
    "Sky Blue",
    "White",
    "Warm Amber",
    "Emerald",
    "Coral Red",
    "Violet",
    "Flights",
    "Shows aircraft flying overhead with route, airline badge, and telemetry.",
    "Home location & search radius",
    "Search radius (km)",
    "Units",
    "Metric (m, km/h, km)",
    "Aviation (ft, kt, nm)",
    "Cycle interval (seconds)",
    "Show flight progress bar",
    "Keep display on during Night Mode while tracking a flight",
    "FlightAware AeroAPI Key (optional)",
    "adsb.lol API Key (optional)",
    "Use AeroAPI fallback for nearby flights",
    "Max AeroAPI nearby calls / day",
    "APIs & Quota",
    "Free adhoc key raises limit from 500 to 1,000 req/day.",
    "For manual flight tracking & optional nearby fallback.",
    "Only queries missing/split airliners (never private/GA).",
    "Hard daily cap saved in flash ($0.005/call)."
  };

  const char* const STR_CA[static_cast<size_t>(StringKey::COUNT)] = {
    "PAS 1/2",
    "PAS 2/2",
    "Uneix WiFi",
    "Escaneja->",
    "Connectat!",
    "Obre web:",
    "o escaneja",
    "CONNECTANT A:",
    "WI-FI CONNECTAT",
    "SENSE CONNEXIÓ",
    "Reconnectant...",
    "Instal·lant millora",
    "Reiniciant en %us...",
    "Rellotge Digital",
    "Rellotge digital d’alt contrast amb data localitzada.",
    "Format 24 hores",
    "Mostra els segons",
    "Mostra la data",
    "Mostra el temps i la temperatura",
    "Color d’accent",
    "Mantén la pantalla encesa en Mode Nit",
    "Blau cel",
    "Blanc",
    "Ambre",
    "Verd",
    "Vermell",
    "Violeta",
    "Vols",
    "Mostra els avions que volen a prop amb ruta, logotip i telemetria.",
    "Ubicació i radi de cerca",
    "Radi de cerca (km)",
    "Unitats",
    "Mètriques (m, km/h, km)",
    "Aviació (ft, kt, nm)",
    "Interval de canvi (segons)",
    "Mostra la barra de progrés del vol",
    "Mantén la pantalla encesa en Mode Nit en seguir un vol",
    "Clau FlightAware AeroAPI (opcional)",
    "Clau API adsb.lol (opcional)",
    "Usa AeroAPI de suport per vols propers",
    "Màx. crides AeroAPI propers / dia",
    "APIs i quota",
    "Clau gratuïta puja el límit de 500 a 1.000 peticions/dia.",
    "Per seguiment manual i suport opcional de vols propers.",
    "Només consulta vols comercials sense ruta o en empat.",
    "Límit diari guardat a flash (0,005 $/crida)."
  };

  const char* const DAYS_EN[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  const char* const MONTHS_EN[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

  const char* const DAYS_CA[7] = {"dg.", "dl.", "dt.", "dc.", "dj.", "dv.", "ds."};
  const char* const MONTHS_CA[12] = {"gen.", "feb.", "març", "abr.", "maig", "juny", "jul.", "ag.", "set.", "oct.", "nov.", "des."};
}

const char* I18n::get(Language lang, StringKey key) {
  size_t idx = static_cast<size_t>(key);
  if (idx >= static_cast<size_t>(StringKey::COUNT)) return "";
  return lang == Language::CA ? STR_CA[idx] : STR_EN[idx];
}

String I18n::formatShortDate(Language lang, int wday, int mday, int mon) {
  int d = (wday >= 0 && wday < 7) ? wday : 0;
  int m = (mon >= 0 && mon < 12) ? mon : 0;
  char buf[32];
  if (lang == Language::CA) {
    snprintf(buf, sizeof(buf), "%s %d %s", DAYS_CA[d], mday, MONTHS_CA[m]);
  } else {
    snprintf(buf, sizeof(buf), "%s, %d %s", DAYS_EN[d], mday, MONTHS_EN[m]);
  }
  return String(buf);
}
