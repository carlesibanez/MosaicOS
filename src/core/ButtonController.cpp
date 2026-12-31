#include "ButtonController.h"
#include "hardware_config.h"

void ButtonController::begin() {
  pinMode(HardwareConfig::BUTTON_UP_PIN, INPUT_PULLUP);
  pinMode(HardwareConfig::BUTTON_DOWN_PIN, INPUT_PULLUP);

  _up.pin = HardwareConfig::BUTTON_UP_PIN;
  _up.longPressMs = 2000;

  _down.pin = HardwareConfig::BUTTON_DOWN_PIN;
  _down.longPressMs = 5000;
}

ButtonEvent ButtonController::updateButton(BtnState& b, uint32_t nowMs, ButtonEvent shortEvt, ButtonEvent longEvt) {
  bool rawPressed = (digitalRead(b.pin) == LOW);
  if (rawPressed != b.lastRaw) {
    b.lastRaw = rawPressed;
    b.lastDebounceMs = nowMs;
  }

  if ((nowMs - b.lastDebounceMs) < 35) {
    return ButtonEvent::NONE;
  }

  if (rawPressed != b.stable) {
    b.stable = rawPressed;
    if (b.stable) {
      b.pressedAtMs = nowMs;
      b.longFired = false;
    } else {
      if (!b.longFired) {
        return shortEvt;
      }
    }
  } else if (b.stable && !b.longFired && (nowMs - b.pressedAtMs) >= b.longPressMs) {
    b.longFired = true;
    return longEvt;
  }

  return ButtonEvent::NONE;
}

ButtonEvent ButtonController::poll(uint32_t nowMs) {
  ButtonEvent ev = updateButton(_up, nowMs, ButtonEvent::UP_SHORT, ButtonEvent::UP_LONG);
  if (ev != ButtonEvent::NONE) return ev;
  return updateButton(_down, nowMs, ButtonEvent::DOWN_SHORT, ButtonEvent::DOWN_LONG);
}
