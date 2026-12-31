#pragma once

#include <Arduino.h>

enum class ButtonEvent : uint8_t {
  NONE = 0,
  UP_SHORT,
  DOWN_SHORT,
  UP_LONG,
  DOWN_LONG
};

class ButtonController {
public:
  void begin();
  ButtonEvent poll(uint32_t nowMs);

private:
  struct BtnState {
    int pin = 0;
    uint32_t longPressMs = 2000;
    bool lastRaw = false;
    bool stable = false;
    uint32_t lastDebounceMs = 0;
    uint32_t pressedAtMs = 0;
    bool longFired = false;
  };

  ButtonEvent updateButton(BtnState& b, uint32_t nowMs, ButtonEvent shortEvt, ButtonEvent longEvt);

  BtnState _up;
  BtnState _down;
};
