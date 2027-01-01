#include "OtaManager.h"
#include "TlsLock.h"
#include "version.h"
#include <ElegantOTA.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <memory>

namespace {

bool parseHttpsUrl(const String& url, String& hostOut, uint16_t& portOut, String& pathOut) {
  if (!url.startsWith("https://")) {
    return false;
  }
  const int hostStart = 8;
  int slashIdx = url.indexOf('/', hostStart);
  String authority = (slashIdx >= 0) ? url.substring(hostStart, slashIdx) : url.substring(hostStart);
  pathOut = (slashIdx >= 0) ? url.substring(slashIdx) : String("/");
  if (pathOut.isEmpty()) pathOut = "/";

  int colonIdx = authority.lastIndexOf(':');
  if (colonIdx > 0) {
    hostOut = authority.substring(0, colonIdx);
    int parsedPort = authority.substring(colonIdx + 1).toInt();
    portOut = (parsedPort > 0 && parsedPort <= 65535) ? static_cast<uint16_t>(parsedPort) : 443;
  } else {
    hostOut = authority;
    portOut = 443;
  }
  hostOut.trim();
  return !hostOut.isEmpty();
}

bool openHttpsGet(
  WiFiClientSecure& client,
  const String& url,
  const char* acceptHeader,
  uint32_t timeoutMs,
  int& statusCodeOut,
  String& locationOut,
  int& contentLengthOut,
  String& errOut
) {
  statusCodeOut = 0;
  locationOut = "";
  contentLengthOut = -1;
  errOut = "";

  String host;
  uint16_t port = 443;
  String path;
  if (!parseHttpsUrl(url, host, port, path)) {
    errOut = "Invalid HTTPS URL";
    return false;
  }

  client.setInsecure();
  client.setTimeout(timeoutMs);    // milliseconds
  client.setHandshakeTimeout(15);  // seconds

  if (!client.connect(host.c_str(), port)) {
    char sslErr[96] = {};
    int tlsCode = client.lastError(sslErr, sizeof(sslErr));
    errOut = (tlsCode != 0 && sslErr[0] != '\0') ? String(sslErr) : String("TLS connect failed");
    return false;
  }

  String hostHeader = (port == 443) ? host : (host + ":" + String(port));
  String req;
  req.reserve(256 + path.length() + hostHeader.length());
  req += "GET ";
  req += path;
  req += " HTTP/1.0\r\nHost: ";
  req += hostHeader;
  req += "\r\nUser-Agent: ";
  req += MOSAICOS_USER_AGENT;
  req += "\r\nAccept: ";
  req += acceptHeader;
  req += "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";

  size_t sent = 0;
  const uint8_t* reqBytes = reinterpret_cast<const uint8_t*>(req.c_str());
  const size_t reqLen = req.length();
  uint32_t writeStart = millis();
  while (sent < reqLen) {
    size_t n = client.write(reqBytes + sent, reqLen - sent);
    if (n > 0) {
      sent += n;
      writeStart = millis();
    } else if (!client.connected() || (millis() - writeStart) >= timeoutMs) {
      errOut = "TLS request write failed";
      client.stop();
      return false;
    } else {
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }

  // Read HTTP headers without ever calling Stream::timedRead()/readStringUntil()
  // so IDLE0 and async_tcp are never starved on Core 0.
  String line;
  line.reserve(256);
  bool firstLine = true;
  bool headersDone = false;
  uint32_t lastActivity = millis();
  uint32_t bytesSinceYield = 0;

  while ((millis() - lastActivity) < timeoutMs) {
    int avail = client.available();
    if (avail > 0) {
      uint8_t b = 0;
      int n = client.read(&b, 1);
      if (n == 1) {
        lastActivity = millis();
        bytesSinceYield++;
        if ((bytesSinceYield & 0xFF) == 0) {
          vTaskDelay(1);
        }
        if (b == '\r') continue;
        if (b == '\n') {
          if (firstLine) {
            firstLine = false;
            int sp1 = line.indexOf(' ');
            if (sp1 > 0) {
              int sp2 = line.indexOf(' ', sp1 + 1);
              String codeStr = (sp2 > sp1) ? line.substring(sp1 + 1, sp2) : line.substring(sp1 + 1);
              statusCodeOut = codeStr.toInt();
            }
          } else if (line.isEmpty()) {
            headersDone = true;
            break;
          } else {
            int colon = line.indexOf(':');
            if (colon > 0) {
              String name = line.substring(0, colon);
              String val = line.substring(colon + 1);
              name.trim();
              val.trim();
              if (name.equalsIgnoreCase("Location")) {
                locationOut = val;
              } else if (name.equalsIgnoreCase("Content-Length")) {
                contentLengthOut = val.toInt();
              }
            }
          }
          line = "";
        } else if (line.length() < 1024) {
          line += static_cast<char>(b);
        }
      } else if (n < 0) {
        break;
      } else {
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    } else {
      if (!client.connected()) {
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }

  if (!headersDone) {
    char sslErr[96] = {};
    int tlsCode = client.lastError(sslErr, sizeof(sslErr));
    errOut = (tlsCode != 0 && sslErr[0] != '\0') ? String(sslErr) : String("Header read timeout");
    client.stop();
    return false;
  }

  return true;
}

} // namespace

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
    TlsLock::setOtaPaused(true);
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
      TlsLock::setOtaPaused(false);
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
  OtaCheckResult res = self->fetchManifestOnWorker();
  if (self->_stateMutex && xSemaphoreTake(self->_stateMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
    self->_lastCheckResult = res;
    self->_checkRunning = false;
    xSemaphoreGive(self->_stateMutex);
  } else {
    self->_checkRunning = false;
  }
  vTaskDelete(nullptr);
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

  BaseType_t ok = xTaskCreatePinnedToCore(
    checkOtaTask,
    "OtaCheckTask",
    12288,
    this,
    1,
    nullptr,
    0
  );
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

    int code = 0;
    int contentLen = -1;
    String loc;
    String errDetail;

    bool ok = openHttpsGet(*client, url, "application/json", 12000, code, loc, contentLen, errDetail);
    Serial.printf("[OTA] Check hop %d -> HTTP %d (heap=%u, internal=%u, psram=%u)\n",
                  hop, code,
                  static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  static_cast<unsigned>(ESP.getFreePsram()));

    if (!ok) {
      Serial.printf("[OTA] Check hop %d failed: %s\n", hop, errDetail.c_str());
      client->stop();
      res.error = "Manifest fetch failed: " + errDetail;
      return res;
    }

    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
      client->stop();
      if (loc.isEmpty()) {
        res.error = "Empty redirect Location";
        return res;
      }
      url = resolveRedirectLocation(url, loc);
      continue;
    }

    if (code == 200) {
      constexpr size_t MAX_MANIFEST_BYTES = 16384;
      body = "";
      if (contentLen > 0 && static_cast<size_t>(contentLen) <= MAX_MANIFEST_BYTES) {
        body.reserve(static_cast<size_t>(contentLen) + 1);
      }

      uint8_t buf[512];
      uint32_t lastDataMs = millis();
      while (body.length() < MAX_MANIFEST_BYTES) {
        if (contentLen > 0 && body.length() >= static_cast<size_t>(contentLen)) {
          break;
        }
        int avail = client->available();
        if (avail > 0) {
          size_t want = min<size_t>(sizeof(buf), static_cast<size_t>(avail));
          size_t room = MAX_MANIFEST_BYTES - body.length();
          if (want > room) want = room;
          int n = client->read(buf, want);
          if (n > 0) {
            body.concat(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
            lastDataMs = millis();
            vTaskDelay(1);
          } else {
            vTaskDelay(pdMS_TO_TICKS(5));
          }
        } else {
          if (!client->connected()) {
            break;
          }
          if ((millis() - lastDataMs) >= 12000) {
            client->stop();
            res.error = "Manifest body read timeout";
            return res;
          }
          vTaskDelay(pdMS_TO_TICKS(5));
        }
      }
      client->stop();
      gotBody = !body.isEmpty();
      if (!gotBody) {
        res.error = "Empty OTA manifest body";
        return res;
      }
      break;
    }

    client->stop();
    res.error = "Manifest HTTP error " + String(code);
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
  TlsLock::setOtaPaused(true);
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
    TlsLock::setOtaPaused(false);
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

    int code = 0;
    int contentLen = -1;
    String loc;
    String errDetail;

    bool ok = openHttpsGet(*client, url, "*/*", 20000, code, loc, contentLen, errDetail);
    Serial.printf("[OTA] Asset hop %d (cmd=%d) -> HTTP %d (len=%d, heap=%u, internal=%u, psram=%u)\n",
                  hop, cmd, code, contentLen,
                  static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  static_cast<unsigned>(ESP.getFreePsram()));

    if (!ok) {
      Serial.printf("[OTA] Asset hop %d failed: %s\n", hop, errDetail.c_str());
      client->stop();
      errOut = "Asset fetch failed: " + errDetail;
      return false;
    }

    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
      client->stop();
      if (loc.isEmpty()) {
        errOut = "Empty redirect Location";
        return false;
      }
      url = resolveRedirectLocation(url, loc);
      continue;
    }

    if (code != 200 || contentLen <= 0) {
      client->stop();
      errOut = "Asset HTTP error " + String(code);
      return false;
    }

    // Keep internal-SRAM HUB75 DMA active so live OTA progress renders during flash writes
    if (cmd == U_SPIFFS) {
      LittleFS.end();
    }

    if (!Update.begin(static_cast<size_t>(contentLen), cmd)) {
      client->stop();
      errOut = String("Update.begin failed: ") + Update.errorString();
      return false;
    }
    if (expectedMd5.length() == 32 && !Update.setMD5(expectedMd5.c_str())) {
      Update.abort();
      client->stop();
      errOut = "Invalid expected MD5 checksum";
      return false;
    }

    constexpr size_t CHUNK_SIZE = 2048;
    std::unique_ptr<uint8_t[]> chunk(new uint8_t[CHUNK_SIZE]);
    if (!chunk) {
      Update.abort();
      client->stop();
      errOut = "Out of memory allocating OTA buffer";
      return false;
    }

    size_t totalWritten = 0;
    const size_t expectedTotal = static_cast<size_t>(contentLen);
    uint32_t lastDataMs = millis();

    while (totalWritten < expectedTotal) {
      int avail = client->available();
      if (avail > 0) {
        size_t want = min<size_t>(CHUNK_SIZE, static_cast<size_t>(avail));
        size_t remain = expectedTotal - totalWritten;
        if (want > remain) want = remain;
        int n = client->read(chunk.get(), want);
        if (n > 0) {
          size_t w = Update.write(chunk.get(), static_cast<size_t>(n));
          if (w != static_cast<size_t>(n)) {
            errOut = String("Flash write failed: ") + Update.errorString();
            Update.abort();
            client->stop();
            return false;
          }
          totalWritten += w;
          lastDataMs = millis();
          uint32_t scaled = progStart + ((static_cast<uint64_t>(totalWritten) * progSpan) / expectedTotal);
          _progress = static_cast<uint8_t>(min<uint32_t>(100, scaled));
          vTaskDelay(1);
        } else {
          vTaskDelay(pdMS_TO_TICKS(5));
        }
      } else {
        if (!client->connected()) {
          break;
        }
        if ((millis() - lastDataMs) >= 20000) {
          errOut = "Asset download timed out";
          Update.abort();
          client->stop();
          return false;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    }

    client->stop();
    if (totalWritten != expectedTotal || !Update.end(true)) {
      errOut = String("Flash write failed: ") + Update.errorString();
      if (Update.isRunning()) {
        Update.abort();
      }
      return false;
    }
    return true;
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
      TlsLock::setOtaPaused(false);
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
    TlsLock::setOtaPaused(false);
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
