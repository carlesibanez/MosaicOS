#pragma once

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace TlsLock {

inline void* psramMbedtlsCalloc(size_t n, size_t size) {
  void* ptr = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ptr == nullptr && n > 0 && size > 0) {
    ptr = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  return ptr;
}

inline void psramMbedtlsFree(void* ptr) {
  heap_caps_free(ptr);
}

inline SemaphoreHandle_t& mutexHandle() {
  static SemaphoreHandle_t h = nullptr;
  return h;
}

inline void begin() {
  if (mutexHandle() == nullptr) {
    mutexHandle() = xSemaphoreCreateMutex();
  }
  static bool mbedtlsConfigured = false;
  if (!mbedtlsConfigured) {
    mbedtlsConfigured = true;
    if (psramFound()) {
      mbedtls_platform_set_calloc_free(psramMbedtlsCalloc, psramMbedtlsFree);
      Serial.printf("[TLS] mbedTLS allocator routed to PSRAM (internal=%u, psram=%u)\n",
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                    static_cast<unsigned>(ESP.getFreePsram()));
    } else {
      Serial.printf("[TLS] PSRAM not found; mbedTLS using internal RAM (internal=%u)\n",
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    }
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
