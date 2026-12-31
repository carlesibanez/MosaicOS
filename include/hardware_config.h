#pragma once

#include <Arduino.h>

// Adafruit Matrix Portal S3 (ESP32-S3) HUB75 Pinout
namespace HardwareConfig {
  constexpr int PANEL_RES_X = 128;
  constexpr int PANEL_RES_Y = 64;
  constexpr int PANEL_CHAIN = 1;

  constexpr int PIN_R1  = 42;
  constexpr int PIN_G1  = 41;
  constexpr int PIN_B1  = 40;
  constexpr int PIN_R2  = 38;
  constexpr int PIN_G2  = 39;
  constexpr int PIN_B2  = 37;

  constexpr int PIN_A   = 45;
  constexpr int PIN_B   = 36;
  constexpr int PIN_C   = 48;
  constexpr int PIN_D   = 35;
  constexpr int PIN_E   = 21;  // 1/32 scan (64-row panel). Check PCB E-line jumper (Pin 8 vs Pin 16).

  constexpr int PIN_LAT = 47;
  constexpr int PIN_OE  = 14;
  constexpr int PIN_CLK = 2;

  // Onboard UP / DOWN buttons (require INPUT_PULLUP; active LOW)
  constexpr int BUTTON_UP_PIN   = 6;
  constexpr int BUTTON_DOWN_PIN = 7;

  // Hardware power safety limits for USB-C powered 128x64 P2 matrix
  constexpr uint8_t MIN_CEILING_PCT     = 20;
  constexpr uint8_t MAX_CEILING_PCT     = 60;
  constexpr uint8_t DEFAULT_CEILING_PCT = 45;
  constexpr uint8_t DEFAULT_BRIGHT_PCT  = 35;
}

enum class PanelDriver : uint8_t {
  GENERIC = 0,
  FM6126A = 1,
  ICN2038S = 2,
  FM6124 = 3
};

inline const char* panelDriverToString(PanelDriver d) {
  switch (d) {
    case PanelDriver::FM6126A:  return "FM6126A";
    case PanelDriver::ICN2038S: return "ICN2038S";
    case PanelDriver::FM6124:   return "FM6124";
    default:                    return "GENERIC";
  }
}

inline PanelDriver panelDriverFromString(const String& s) {
  if (s == "FM6126A")  return PanelDriver::FM6126A;
  if (s == "ICN2038S") return PanelDriver::ICN2038S;
  if (s == "FM6124")   return PanelDriver::FM6124;
  return PanelDriver::GENERIC;
}

enum class ColorOrder : uint8_t {
  RGB = 0,
  RBG = 1,
  GRB = 2,
  GBR = 3,
  BRG = 4,
  BGR = 5
};

inline const char* colorOrderToString(ColorOrder c) {
  switch (c) {
    case ColorOrder::RGB: return "RGB";
    case ColorOrder::RBG: return "RBG";
    case ColorOrder::GRB: return "GRB";
    case ColorOrder::GBR: return "GBR";
    case ColorOrder::BRG: return "BRG";
    case ColorOrder::BGR: return "BGR";
    default:              return "BRG";
  }
}

inline ColorOrder colorOrderFromString(const String& s) {
  if (s == "RGB") return ColorOrder::RGB;
  if (s == "RBG") return ColorOrder::RBG;
  if (s == "GRB") return ColorOrder::GRB;
  if (s == "GBR") return ColorOrder::GBR;
  if (s == "BGR") return ColorOrder::BGR;
  return ColorOrder::BRG;
}
