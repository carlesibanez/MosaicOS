#pragma once

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "core/ConfigManager.h"
#include "display/DisplayEngine.h"

enum class OtaCheckState : uint8_t {
  IDLE = 0,
  CHECKING,
  UP_TO_DATE,
  UPDATE_AVAILABLE,
  ERROR
};

struct OtaCheckResult {
  OtaCheckState state = OtaCheckState::IDLE;
  bool ok = false;
  bool updateAvailable = false;
  String latestVersion;
  String binUrl;
  String firmwareMd5;
  String littlefsUrl;
  String littlefsMd5;
  String notes;
  String error;
};

class OtaManager {
public:
  void begin(AsyncWebServer& server, DisplayEngine& display, ConfigManager& cfg);
  void loop(uint32_t nowMs);

  bool startGithubCheck();
  OtaCheckResult checkSnapshot() const;
  bool startPullOta(String& errOut);

  bool isUpdating() const { return _updating; }
  uint8_t progress() const { return _progress; }
  uint8_t rebootCountdownSec() const { return _rebootCountdownSec; }
  String targetVersion() const;
  String lastError() const;

private:
  static void checkOtaTask(void* param);
  static void pullOtaTask(void* param);
  static int compareSemver(const String& a, const String& b);
  static String normalizeVersion(String raw);
  static String resolveRedirectLocation(const String& currentUrl, const String& location);

  OtaCheckResult fetchManifestOnWorker();
  bool flashPartitionFromUrl(
    const String& url,
    const String& expectedMd5,
    int cmd,
    uint8_t progStart,
    uint8_t progSpan,
    String& errOut
  );
  void setLastError(const String& err);
  void setTargetVersion(const String& ver);

  DisplayEngine* _display = nullptr;
  ConfigManager* _cfg = nullptr;
  bool _rollbackConfirmed = false;
  uint32_t _bootMs = 0;

  volatile bool _updating = false;
  volatile uint8_t _progress = 0;
  volatile uint8_t _rebootCountdownSec = 0;

  String _pendingBinUrl;
  String _pendingFirmwareMd5;
  String _pendingLittlefsUrl;
  String _pendingLittlefsMd5;

  mutable SemaphoreHandle_t _stateMutex = nullptr;
  bool _checkRunning = false;
  bool _checkTaskUsesCaps = false;
  OtaCheckResult _lastCheckResult;
  String _targetVersion;
  String _lastError;
};
