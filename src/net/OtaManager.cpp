#include "OtaManager.h"
#include "TlsLock.h"
#include "version.h"
#include <ElegantOTA.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <memory>

void OtaManager::begin(AsyncWebServer& server, DisplayEngine& display, ConfigManager& cfg) {
  _display = &display;
  _cfg = &cfg;
  _bootMs = millis();

  if (_stateMutex == nullptr) _stateMutex = xSemaphoreCreateMutex();

  ElegantOTA.begin(&server);
  ElegantOTA.onStart([this]() {
    Serial.println("[OTA] Local upload start requested");
    if (Update.isRunning()) {
      Update.abort();
    }
    setLastError("");
    setTargetVersion("");
    _rebootCountdownSec = 0;
    _updating = true;
    _progress = 0;
    LittleFS.end();
  });
  ElegantOTA.onProgress([this](size_t current, size_t finalSize) {
    if (finalSize > 0) {
      _progress = static_cast<uint8_t>((current * 100) / finalSize);
    }
  });
  ElegantOTA.onEnd([this](bool success) {
    if (success) {
      Serial.println("[OTA] Local upload succeeded");
      if (_cfg) {
        _cfg->setInstalledFsMd5("");
      }
    } else {
      String err = Update.errorString();
      Serial.printf("[OTA] Local upload failed: %s\n", err.c_str());
      setLastError(err.isEmpty() ? "Local upload failed" : err);
      _updating = false;
      LittleFS.begin(false);
      if (_display) _display->resumeAfterFlashOp();
    }
  });
}

void OtaManager::loop(uint32_t nowMs) {
  ElegantOTA.loop();

  if (!_rollbackConfirmed && (nowMs - _bootMs) >= 30000) {
    esp_ota_mark_app_valid_cancel_rollback();
    _rollbackConfirmed = true;
  }
}

String OtaManager::targetVersion() const {
  String out;
  if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = _targetVersion;
    xSemaphoreGive(_stateMutex);
  }
  return out;
}

void OtaManager::setTargetVersion(const String& ver) {
  if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    _targetVersion = ver;
    xSemaphoreGive(_stateMutex);
  }
}

String OtaManager::lastError() const {
  String out;
  if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = _lastError;
    xSemaphoreGive(_stateMutex);
  }
  return out;
}

void OtaManager::setLastError(const String& err) {
  if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    _lastError = err;
    xSemaphoreGive(_stateMutex);
  }
}

String OtaManager::normalizeVersion(String raw) {
  raw.trim();
  if (raw.startsWith("v") || raw.startsWith("V")) {
    raw = raw.substring(1);
    raw.trim();
  }
  return raw;
}

String OtaManager::resolveRedirectLocation(const String& currentUrl, const String& location) {
  if (location.startsWith("https://") || location.startsWith("http://")) {
    return location;
  }
  if (location.startsWith("/")) {
    int schemeEnd = currentUrl.indexOf("://");
    if (schemeEnd > 0) {
      int pathStart = currentUrl.indexOf('/', schemeEnd + 3);
      String origin = (pathStart > 0) ? currentUrl.substring(0, pathStart) : currentUrl;
      return origin + location;
    }
  }
  return location;
}

int OtaManager::compareSemver(const String& a, const String& b) {
  int aMaj = 0, aMin = 0, aPat = 0;
  int bMaj = 0, bMin = 0, bPat = 0;
  String na = normalizeVersion(a);
  String nb = normalizeVersion(b);
  sscanf(na.c_str(), "%d.%d.%d", &aMaj, &aMin, &aPat);
  sscanf(nb.c_str(), "%d.%d.%d", &bMaj, &bMin, &bPat);
  if (aMaj != bMaj) return (aMaj < bMaj) ? -1 : 1;
  if (aMin != bMin) return (aMin < bMin) ? -1 : 1;
  if (aPat != bPat) return (aPat < bPat) ? -1 : 1;
  return 0;
}

OtaCheckResult OtaManager::checkSnapshot() const {
  OtaCheckResult out;
  if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = _lastCheckResult;
    xSemaphoreGive(_stateMutex);
  }
  return out;
}

void OtaManager::checkOtaTask(void* param) {
  OtaManager* self = static_cast<OtaManager*>(param);
  bool usesCaps = self->_checkTaskUsesCaps;
  OtaCheckResult res = self->fetchManifestOnWorker();
  if (self->_stateMutex && xSemaphoreTake(self->_stateMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
    usesCaps = self->_checkTaskUsesCaps;
    self->_lastCheckResult = res;
    self->_checkRunning = false;
    xSemaphoreGive(self->_stateMutex);
  } else {
    self->_checkRunning = false;
  }
  if (usesCaps) {
    vTaskDeleteWithCaps(nullptr);
  } else {
    vTaskDelete(nullptr);
  }
}

bool OtaManager::startGithubCheck() {
  if (_updating) {
    if (_stateMutex && xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      _lastCheckResult = OtaCheckResult{};
      _lastCheckResult.state = OtaCheckState::ERROR;
      _lastCheckResult.error = "Update already in progress";
      xSemaphoreGive(_stateMutex);
    }
    return false;
  }
  if (_stateMutex == nullptr) return false;

  if (xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(100)) != pdTRUE) {
    return false;
  }
  if (_checkRunning) {
    xSemaphoreGive(_stateMutex);
    return true;
  }
  _checkRunning = true;
  _lastCheckResult = OtaCheckResult{};
  _lastCheckResult.state = OtaCheckState::CHECKING;
  xSemaphoreGive(_stateMutex);

  BaseType_t ok = pdFAIL;
  bool usedCaps = false;
  if (psramFound()) {
    ok = xTaskCreatePinnedToCoreWithCaps(
      checkOtaTask,
      "OtaCheckTask",
      12288,
      this,
      1,
      nullptr,
      0,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (ok == pdPASS) {
      usedCaps = true;
    }
  }
  if (ok != pdPASS) {
    ok = xTaskCreatePinnedToCore(
      checkOtaTask,
      "OtaCheckTask",
      12288,
      this,
      1,
      nullptr,
      0
    );
  }
  if (ok == pdPASS) {
    if (xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      _checkTaskUsesCaps = usedCaps;
      xSemaphoreGive(_stateMutex);
    }
  }
  if (ok != pdPASS) {
    if (xSemaphoreTake(_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      _checkRunning = false;
      _lastCheckResult = OtaCheckResult{};
      _lastCheckResult.state = OtaCheckState::ERROR;
      _lastCheckResult.error = "Failed to launch OTA check task";
      xSemaphoreGive(_stateMutex);
    }
    return false;
  }
  return true;
}

OtaCheckResult OtaManager::fetchManifestOnWorker() {
  OtaCheckResult res;
  res.state = OtaCheckState::ERROR;

  if (WiFi.status() != WL_CONNECTED) {
    res.error = "Wi-Fi not connected";
    return res;
  }

  TlsLock::Guard tlsGuard(15000);
  if (!tlsGuard.locked()) {
    res.error = "Network TLS busy, please retry";
    return res;
  }

  String url = MOSAICOS_OTA_MANIFEST_URL;
  String body;
  bool gotBody = false;

  for (int hop = 0; hop < 6; hop++) {
    std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
    if (!client) {
      res.error = "Out of memory initializing TLS client";
      return res;
    }
    client->setInsecure();
    client->setTimeout(10000);       // milliseconds
    client->setHandshakeTimeout(15); // seconds

    int code = 0;
    String loc;
    String errDetail;
    bool redirect = false;

    {
      HTTPClient http;
      http.useHTTP10(true);
      http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
      http.setConnectTimeout(10000); // milliseconds
      http.setTimeout(10000);        // milliseconds

      const char* hdrs[] = { "Location" };
      http.collectHeaders(hdrs, 1);

      if (!http.begin(*client, url)) {
        res.error = "Invalid OTA manifest URL";
        return res;
      }
      http.setUserAgent(MOSAICOS_USER_AGENT);
      http.addHeader("Accept", "application/json");

      code = http.GET();
      Serial.printf("[OTA] Check hop %d -> HTTP %d (heap=%u, internal=%u, psram=%u)\n",
                    hop, code,
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                    static_cast<unsigned>(ESP.getFreePsram()));

      if (code == HTTP_CODE_MOVED_PERMANENTLY ||
          code == HTTP_CODE_FOUND ||
          code == HTTP_CODE_SEE_OTHER ||
          code == HTTP_CODE_TEMPORARY_REDIRECT ||
          code == HTTP_CODE_PERMANENT_REDIRECT) {
        loc = http.getLocation();
        if (loc.isEmpty()) loc = http.header("Location");
        loc.trim();
        redirect = true;
      } else if (code == HTTP_CODE_OK) {
        body = http.getString();
        gotBody = true;
      } else if (code < 0) {
        char sslErr[96] = {};
        int tlsCode = client->lastError(sslErr, sizeof(sslErr));
        Serial.printf("[OTA] Check hop %d failed: HTTP %d, tls=%d (%s), heap=%u, internal=%u, psram=%u\n",
                      hop, code, tlsCode, sslErr,
                      static_cast<unsigned>(ESP.getFreeHeap()),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                      static_cast<unsigned>(ESP.getFreePsram()));
        errDetail = (tlsCode != 0 && sslErr[0] != '\0')
          ? String(sslErr)
          : String("HTTP ") + String(code);
      }

      http.end();
    } // http destroyed cleanly BEFORE client

    if (redirect) {
      if (loc.isEmpty()) {
        res.error = "Empty redirect Location";
        return res;
      }
      url = resolveRedirectLocation(url, loc);
      continue;
    }

    if (gotBody) {
      break;
    }

    res.error = !errDetail.isEmpty()
      ? ("Manifest fetch failed: " + errDetail)
      : ("Manifest HTTP error " + String(code));
    return res;
  }

  if (!gotBody) {
    res.error = "Too many redirects fetching manifest";
    return res;
  }

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    res.error = "Invalid OTA manifest JSON";
    return res;
  }

  res.ok = true;
  res.latestVersion = normalizeVersion(String(doc["version"] | MOSAICOS_VERSION));
  res.binUrl = doc["bin_url"] | "";
  res.binUrl.trim();
  res.firmwareMd5 = doc["firmware_md5"] | "";
  res.firmwareMd5.trim();
  res.littlefsUrl = doc["littlefs_url"] | "";
  res.littlefsUrl.trim();
  res.littlefsMd5 = doc["littlefs_md5"] | "";
  res.littlefsMd5.trim();
  res.notes = doc["notes"] | "";
  res.updateAvailable = !res.binUrl.isEmpty() &&
                        !res.latestVersion.isEmpty() &&
                        compareSemver(MOSAICOS_VERSION, res.latestVersion) < 0;
  res.state = res.updateAvailable ? OtaCheckState::UPDATE_AVAILABLE : OtaCheckState::UP_TO_DATE;
  Serial.printf("[OTA] Check complete: current=%s latest=%s available=%d\n",
                MOSAICOS_VERSION, res.latestVersion.c_str(), res.updateAvailable ? 1 : 0);
  return res;
}

bool OtaManager::startPullOta(String& errOut) {
  if (_updating) {
    errOut = "Update already in progress";
    return false;
  }

  OtaCheckResult cached = checkSnapshot();
  if (cached.state != OtaCheckState::UPDATE_AVAILABLE || cached.binUrl.isEmpty()) {
    errOut = "Check for updates first — no update ready";
    return false;
  }

  _pendingBinUrl = cached.binUrl;
  _pendingFirmwareMd5 = cached.firmwareMd5;
  _pendingLittlefsUrl = cached.littlefsUrl;
  _pendingLittlefsMd5 = cached.littlefsMd5;
  setLastError("");
  setTargetVersion(cached.latestVersion);
  _rebootCountdownSec = 0;
  _updating = true;
  _progress = 0;

  BaseType_t ok = xTaskCreatePinnedToCore(
    pullOtaTask,
    "PullOtaTask",
    12288,
    this,
    1,
    nullptr,
    0
  );
  if (ok != pdPASS) {
    _updating = false;
    errOut = "Failed to launch OTA task";
    return false;
  }
  return true;
}

bool OtaManager::flashPartitionFromUrl(
  const String& initialUrl,
  const String& expectedMd5,
  int cmd,
  uint8_t progStart,
  uint8_t progSpan,
  String& errOut
) {
  TlsLock::Guard tlsGuard(25000);
  if (!tlsGuard.locked()) {
    errOut = "Network TLS busy during OTA download";
    return false;
  }

  String url = initialUrl;
  for (int hop = 0; hop < 6; hop++) {
    std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
    if (!client) {
      errOut = "Out of memory initializing TLS client";
      return false;
    }
    client->setInsecure();
    client->setTimeout(20000);       // milliseconds
    client->setHandshakeTimeout(15); // seconds

    String loc;
    bool redirect = false;
    bool finished = false;
    bool fatal = false;

    {
      HTTPClient http;
      http.useHTTP10(true);
      http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
      http.setConnectTimeout(15000); // milliseconds
      http.setTimeout(20000);        // milliseconds

      const char* hdrs[] = { "Location" };
      http.collectHeaders(hdrs, 1);

      if (!http.begin(*client, url)) {
        errOut = "Invalid OTA asset URL";
        return false;
      }
      http.setUserAgent(MOSAICOS_USER_AGENT);

      int code = http.GET();
      Serial.printf("[OTA] Asset hop %d (cmd=%d) -> HTTP %d (heap=%u, internal=%u, psram=%u)\n",
                    hop, cmd, code,
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                    static_cast<unsigned>(ESP.getFreePsram()));

      if (code == HTTP_CODE_MOVED_PERMANENTLY ||
          code == HTTP_CODE_FOUND ||
          code == HTTP_CODE_SEE_OTHER ||
          code == HTTP_CODE_TEMPORARY_REDIRECT ||
          code == HTTP_CODE_PERMANENT_REDIRECT) {
        loc = http.getLocation();
        if (loc.isEmpty()) loc = http.header("Location");
        loc.trim();
        redirect = true;
      } else {
        int contentLen = http.getSize();
        if (code != HTTP_CODE_OK || contentLen <= 0) {
          if (code < 0) {
            char sslErr[96] = {};
            int tlsCode = client->lastError(sslErr, sizeof(sslErr));
            Serial.printf("[OTA] Asset hop %d failed: HTTP %d, tls=%d (%s), heap=%u, internal=%u, psram=%u\n",
                          hop, code, tlsCode, sslErr,
                          static_cast<unsigned>(ESP.getFreeHeap()),
                          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                          static_cast<unsigned>(ESP.getFreePsram()));
            errOut = (tlsCode != 0 && sslErr[0] != '\0')
              ? ("Asset fetch failed: " + String(sslErr))
              : ("Asset HTTP error " + String(code));
          } else {
            errOut = "Asset HTTP error " + String(code);
          }
          fatal = true;
        } else {
          // Keep internal-SRAM HUB75 DMA active so live OTA progress renders during flash writes
          if (cmd == U_SPIFFS) {
            LittleFS.end();
          }

          if (!Update.begin(static_cast<size_t>(contentLen), cmd)) {
            errOut = String("Update.begin failed: ") + Update.errorString();
            fatal = true;
          } else if (expectedMd5.length() == 32 && !Update.setMD5(expectedMd5.c_str())) {
            errOut = "Invalid expected MD5 checksum";
            Update.abort();
            fatal = true;
          } else {
            Update.onProgress([this, progStart, progSpan](size_t cur, size_t tot) {
              if (tot > 0) {
                uint32_t scaled = progStart + ((static_cast<uint64_t>(cur) * progSpan) / tot);
                _progress = static_cast<uint8_t>(min<uint32_t>(100, scaled));
              }
            });

            WiFiClient* stream = http.getStreamPtr();
            size_t written = Update.writeStream(*stream);
            finished = (written == static_cast<size_t>(contentLen)) && Update.end(true);
            if (!finished) {
              errOut = String("Flash write failed: ") + Update.errorString();
              if (Update.isRunning()) {
                Update.abort();
              }
              fatal = true;
            }
          }
        }
      }

      http.end();
    } // http destroyed cleanly BEFORE client

    if (redirect) {
      if (loc.isEmpty()) {
        errOut = "Empty redirect Location";
        return false;
      }
      url = resolveRedirectLocation(url, loc);
      continue;
    }

    if (fatal) {
      return false;
    }
    return finished;
  }

  errOut = "Too many redirects downloading asset";
  return false;
}

void OtaManager::pullOtaTask(void* param) {
  OtaManager* self = static_cast<OtaManager*>(param);

  String installedFsMd5 = self->_cfg ? self->_cfg->getInstalledFsMd5() : String("");
  bool updateFs = !self->_pendingLittlefsUrl.isEmpty() &&
                  (self->_pendingLittlefsMd5.isEmpty() ||
                   !self->_pendingLittlefsMd5.equalsIgnoreCase(installedFsMd5));

  String err;
  if (updateFs) {
    Serial.println("[OTA] Updating LittleFS image...");
    if (!self->flashPartitionFromUrl(self->_pendingLittlefsUrl, self->_pendingLittlefsMd5, U_SPIFFS, 0, 45, err)) {
      Serial.printf("[OTA] LittleFS update failed: %s\n", err.c_str());
      self->setLastError(err.isEmpty() ? "LittleFS update failed" : err);
      self->setTargetVersion("");
      self->_rebootCountdownSec = 0;
      LittleFS.begin(false);
      self->_updating = false;
      if (self->_display) self->_display->resumeAfterFlashOp();
      vTaskDelete(nullptr);
      return;
    }
    if (!self->_pendingLittlefsMd5.isEmpty() && self->_cfg) {
      self->_cfg->setInstalledFsMd5(self->_pendingLittlefsMd5);
    }
  } else {
    Serial.println("[OTA] LittleFS unchanged, skipping filesystem flash");
  }

  uint8_t fwStart = updateFs ? 45 : 0;
  uint8_t fwSpan = updateFs ? 55 : 100;
  Serial.println("[OTA] Updating firmware image...");
  if (!self->flashPartitionFromUrl(self->_pendingBinUrl, self->_pendingFirmwareMd5, U_FLASH, fwStart, fwSpan, err)) {
    Serial.printf("[OTA] Firmware update failed: %s\n", err.c_str());
    self->setLastError(err.isEmpty() ? "Firmware update failed" : err);
    self->setTargetVersion("");
    self->_rebootCountdownSec = 0;
    LittleFS.begin(false);
    self->_updating = false;
    if (self->_display) self->_display->resumeAfterFlashOp();
    vTaskDelete(nullptr);
    return;
  }

  self->_progress = 100;
  Serial.println("[OTA] Pull-OTA complete, showing completion screen for 5s before reboot...");
  for (uint8_t sec = 5; sec > 0; sec--) {
    self->_rebootCountdownSec = sec;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
  ESP.restart();
  vTaskDelete(nullptr);
}
