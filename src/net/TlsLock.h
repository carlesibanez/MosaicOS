#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace TlsLock {

inline SemaphoreHandle_t& mutexHandle() {
  static SemaphoreHandle_t h = nullptr;
  return h;
}

inline void begin() {
  if (mutexHandle() == nullptr) {
    mutexHandle() = xSemaphoreCreateMutex();
  }
}

class Guard {
public:
  explicit Guard(uint32_t timeoutMs = 20000) {
    SemaphoreHandle_t m = mutexHandle();
    if (m != nullptr) {
      _locked = (xSemaphoreTake(m, pdMS_TO_TICKS(timeoutMs)) == pdTRUE);
    } else {
      _locked = true;
    }
  }

  ~Guard() {
    SemaphoreHandle_t m = mutexHandle();
    if (_locked && m != nullptr) {
      xSemaphoreGive(m);
    }
  }

  Guard(const Guard&) = delete;
  Guard& operator=(const Guard&) = delete;

  bool locked() const { return _locked; }

private:
  bool _locked = false;
};

} // namespace TlsLock
