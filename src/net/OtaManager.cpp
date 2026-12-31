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
#include <esp_ota_ops.h>
#include <memory>

void OtaManager::begin(AsyncWebServer& server, DisplayEngine& display, ConfigManager& cfg) {
  _display = &display;
  _cfg = &cfg;
  _bootMs = millis();

  if (_checkMutex == nullptr) _checkMutex = xSemaphoreCreateMutex();
  if (_checkDoneSem == nullptr) _checkDoneSem = xSemaphoreCreateBinary();
  if (_errMutex == nullptr) _errMutex = xSemaphoreCreateMutex();

  ElegantOTA.begin(&server);
  ElegantOTA.onStart([this]() {
    Serial.println("[OTA] Local upload start requested");
    if (Update.isRunning()) {
      Update.abort();
    }
    setLastError("");
    if (_errMutex && xSemaphoreTake(_errMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      _targetVersion = "";
      xSemaphoreGive(_errMutex);
    }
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
  if (_errMutex && xSemaphoreTake(_errMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = _targetVersion;
    xSemaphoreGive(_errMutex);
  }
  return out;
}

String OtaManager::lastError() const {
  String out;
  if (_errMutex && xSemaphoreTake(_errMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = _lastError;
    xSemaphoreGive(_errMutex);
  }
  return out;
}

void OtaManager::setLastError(const String& err) {
  if (_errMutex && xSemaphoreTake(_errMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    _lastError = err;
    xSemaphoreGive(_errMutex);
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

void OtaManager::checkOtaTask(void* param) {
  OtaManager* self = static_cast<OtaManager*>(param);
  self->_lastCheckResult = self->fetchManifestOnWorker();
  if (self->_checkDoneSem != nullptr) {
    xSemaphoreGive(self->_checkDoneSem);
  }
  vTaskDelete(nullptr);
}

OtaCheckResult OtaManager::fetchManifestOnWorker() {
  OtaCheckResult res;
  if (WiFi.status() != WL_CONNECTED) {
    res.error = "Wi-Fi not connected";
    return res;
  }

  TlsLock::Guard tlsGuard(15000);
  if (!tlsGuard.locked()) {
    res.error = "Network TLS busy, please retry";
    return res;
  }

  std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
  if (!client) {
    res.error = "Out of memory initializing TLS client";
    return res;
  }
  client->setInsecure();
  client->setTimeout(10000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(10000);

  if (!http.begin(*client, MOSAICOS_OTA_MANIFEST_URL)) {
    res.error = "Invalid OTA manifest URL";
    return res;
  }
  http.setUserAgent(MOSAICOS_USER_AGENT);
  http.addHeader("Accept", "application/json");

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    res.error = "Manifest HTTP error " + String(code);
    http.end();
    return res;
  }

  String body = http.getString();
  http.end();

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
  return res;
}

OtaCheckResult OtaManager::checkGithubUpdate() {
  OtaCheckResult errRes;
  if (_updating) {
    errRes.error = "Update already in progress";
    return errRes;
  }
  if (_checkMutex == nullptr || _checkDoneSem == nullptr) {
    errRes.error = "OTA manager not initialized";
    return errRes;
  }
  if (xSemaphoreTake(_checkMutex, pdMS_TO_TICKS(25000)) != pdTRUE) {
    errRes.error = "OTA check already in progress";
    return errRes;
  }

  xSemaphoreTake(_checkDoneSem, 0);
  _lastCheckResult = OtaCheckResult{};

  BaseType_t ok = xTaskCreatePinnedToCore(
    checkOtaTask,
    "OtaCheckTask",
    16384,
    this,
    1,
    nullptr,
    0
  );
  if (ok != pdPASS) {
    xSemaphoreGive(_checkMutex);
    errRes.error = "Failed to launch OTA check task";
    return errRes;
  }

  xSemaphoreTake(_checkDoneSem, portMAX_DELAY);
  OtaCheckResult result = _lastCheckResult;
  xSemaphoreGive(_checkMutex);
  return result;
}

bool OtaManager::startPullOta(String& errOut) {
  if (_updating) {
    errOut = "Update already in progress";
    return false;
  }

  OtaCheckResult check = checkGithubUpdate();
  if (!check.ok) {
    errOut = check.error;
    return false;
  }
  if (!check.updateAvailable || check.binUrl.isEmpty()) {
    errOut = "No newer firmware available";
    return false;
  }

  _pendingBinUrl = check.binUrl;
  _pendingFirmwareMd5 = check.firmwareMd5;
  _pendingLittlefsUrl = check.littlefsUrl;
  _pendingLittlefsMd5 = check.littlefsMd5;
  setLastError("");
  if (_errMutex && xSemaphoreTake(_errMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    _targetVersion = check.latestVersion;
    xSemaphoreGive(_errMutex);
  }
  _rebootCountdownSec = 0;
  _updating = true;
  _progress = 0;

  BaseType_t ok = xTaskCreatePinnedToCore(
    pullOtaTask,
    "PullOtaTask",
    16384,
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
  const String& url,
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

  std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
  if (!client) {
    errOut = "Out of memory initializing TLS client";
    return false;
  }
  client->setInsecure();
  client->setTimeout(20000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(20000);

  if (!http.begin(*client, url)) {
    errOut = "Invalid OTA asset URL";
    return false;
  }
  http.setUserAgent(MOSAICOS_USER_AGENT);

  int code = http.GET();
  int contentLen = http.getSize();
  if (code != HTTP_CODE_OK || contentLen <= 0) {
    errOut = "Asset HTTP error " + String(code);
    http.end();
    return false;
  }

  // Keep internal-SRAM HUB75 DMA active so live OTA progress renders during flash writes
  if (cmd == U_SPIFFS) {
    LittleFS.end();
  }

  if (!Update.begin(static_cast<size_t>(contentLen), cmd)) {
    errOut = String("Update.begin failed: ") + Update.errorString();
    http.end();
    return false;
  }

  if (expectedMd5.length() == 32 && !Update.setMD5(expectedMd5.c_str())) {
    errOut = "Invalid expected MD5 checksum";
    Update.abort();
    http.end();
    return false;
  }

  Update.onProgress([this, progStart, progSpan](size_t cur, size_t tot) {
    if (tot > 0) {
      uint32_t scaled = progStart + ((static_cast<uint64_t>(cur) * progSpan) / tot);
      _progress = static_cast<uint8_t>(min<uint32_t>(100, scaled));
    }
  });

  WiFiClient* stream = http.getStreamPtr();
  size_t written = Update.writeStream(*stream);
  bool finished = (written == static_cast<size_t>(contentLen)) && Update.end(true);
  if (!finished) {
    errOut = String("Flash write failed: ") + Update.errorString();
    if (Update.isRunning()) {
      Update.abort();
    }
  }
  http.end();
  return finished;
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
      if (self->_errMutex && xSemaphoreTake(self->_errMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        self->_targetVersion = "";
        xSemaphoreGive(self->_errMutex);
      }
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
    if (self->_errMutex && xSemaphoreTake(self->_errMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      self->_targetVersion = "";
      xSemaphoreGive(self->_errMutex);
    }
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
