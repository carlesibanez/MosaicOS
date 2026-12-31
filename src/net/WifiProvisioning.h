#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <WiFi.h>
#include "core/ConfigManager.h"
#include "core/TimeManager.h"

enum class WifiState : uint8_t {
  AP_SETUP = 0,
  STA_CONNECTING,
  STA_CONNECTED,
  STA_LOST
};

class WifiProvisioning {
public:
  void begin(ConfigManager& cfg, TimeManager& timeMgr);
  void loop(uint32_t nowMs);

  void enterApSetup();
  void connectToSavedSta(bool showSplashToast = true, bool fromProvisioning = false);
  void scheduleStaConnect(const String& ssid, const String& pass, const String& hostname, Language lang);

  WifiState state() const { return _state; }
  bool isApMode() const { return _state == WifiState::AP_SETUP; }
  bool isStaConnected() const { return _state == WifiState::STA_CONNECTED; }
  bool apClientConnected() const { return _apClients > 0; }

  bool isConnectedToastActive(uint32_t nowMs) const { return nowMs < _connectedToastUntilMs; }
  bool isConnectionLostActive(uint32_t nowMs) const { return _state == WifiState::STA_LOST && nowMs < _connectionLostUntilMs; }

  String ipString() const;
  int rssi() const;
  void writeScanJson(JsonDocument& doc);

private:
  void startMdns();
  void onWifiEvent(arduino_event_id_t event, arduino_event_info_t info);

  ConfigManager* _cfg = nullptr;
  TimeManager* _timeMgr = nullptr;
  DNSServer _dns;
  bool _dnsRunning = false;

  WifiState _state = WifiState::AP_SETUP;
  volatile uint8_t _apClients = 0;
  volatile bool _gotIpFlag = false;
  volatile bool _disconnectedFlag = false;

  bool _pendingConnect = false;
  uint32_t _pendingConnectAtMs = 0;

  bool _fromProvisioning = false;
  uint32_t _connectStartMs = 0;

  bool _everConnected = false;
  uint32_t _lastReconnectAttemptMs = 0;
  uint32_t _connectedToastUntilMs = 0;
  uint32_t _connectionLostUntilMs = 0;
  bool _mdnsStarted = false;
};
