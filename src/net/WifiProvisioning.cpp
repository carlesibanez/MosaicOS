#include "WifiProvisioning.h"
#include "version.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <algorithm>
#include <map>
#include <vector>

void WifiProvisioning::begin(ConfigManager& cfg, TimeManager& timeMgr) {
  _cfg = &cfg;
  _timeMgr = &timeMgr;

  WiFi.onEvent([this](arduino_event_id_t event, arduino_event_info_t info) {
    this->onWifiEvent(event, info);
  });

  if (_cfg->system().wifiSsid.isEmpty()) {
    enterApSetup();
  } else {
    connectToSavedSta(true);
  }
}

void WifiProvisioning::onWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  (void)info;
  switch (event) {
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      _apClients = WiFi.softAPgetStationNum();
      break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
      _apClients = WiFi.softAPgetStationNum();
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      _gotIpFlag = true;
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      _disconnectedFlag = true;
      break;
    default:
      break;
  }
}

void WifiProvisioning::enterApSetup() {
  if (_mdnsStarted) {
    MDNS.end();
    _mdnsStarted = false;
  }
  _everConnected = false;
  _pendingConnect = false;
  _fromProvisioning = false;
  _connectStartMs = 0;
  _gotIpFlag = false;
  _disconnectedFlag = false;
  _connectedToastUntilMs = 0;
  _connectionLostUntilMs = 0;
  _state = WifiState::AP_SETUP;

  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);

  IPAddress apIp(192, 168, 4, 1);
  IPAddress mask(255, 255, 255, 0);
  WiFi.softAPConfig(apIp, apIp, mask);
  WiFi.softAP(MOSAICOS_AP_SSID);

  _apClients = WiFi.softAPgetStationNum();
  if (!_dnsRunning) {
    _dns.start(53, "*", apIp);
    _dnsRunning = true;
  }
}

void WifiProvisioning::connectToSavedSta(bool showSplashToast, bool fromProvisioning) {
  (void)showSplashToast;
  if (_dnsRunning) {
    _dns.stop();
    _dnsRunning = false;
  }
  _apClients = 0;
  _gotIpFlag = false;
  _disconnectedFlag = false;
  _connectedToastUntilMs = 0;
  _connectionLostUntilMs = 0;
  _everConnected = false;
  _fromProvisioning = fromProvisioning;
  _connectStartMs = millis();
  _state = WifiState::STA_CONNECTING;

  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  // Always use DHCP (no static IP) and set mDNS/DHCP hostname
  WiFi.setHostname(_cfg->system().hostname.c_str());
  WiFi.setAutoReconnect(false);
  WiFi.begin(_cfg->system().wifiSsid.c_str(), _cfg->system().wifiPass.c_str());
  _lastReconnectAttemptMs = millis();
}

void WifiProvisioning::scheduleStaConnect(const String& ssid, const String& pass, const String& hostname, Language lang) {
  _cfg->systemMutable().wifiSsid = ssid;
  _cfg->systemMutable().wifiPass = pass;
  _cfg->systemMutable().hostname = ConfigManager::sanitizeHostname(hostname);
  _cfg->systemMutable().language = lang;
  _cfg->saveSystem();

  _pendingConnect = true;
  _pendingConnectAtMs = millis() + 450; // Allow HTTP response to flush back to phone before switching radios
}

void WifiProvisioning::startMdns() {
  if (_mdnsStarted) {
    MDNS.end();
  }
  if (MDNS.begin(_cfg->system().hostname.c_str())) {
    MDNS.addService("http", "tcp", 80);
    _mdnsStarted = true;
  }
}

void WifiProvisioning::loop(uint32_t nowMs) {
  if (_dnsRunning) {
    _dns.processNextRequest();
  }

  if (_pendingConnect && static_cast<int32_t>(nowMs - _pendingConnectAtMs) >= 0) {
    _pendingConnect = false;
    connectToSavedSta(true, true);
    return;
  }

  if (_state == WifiState::AP_SETUP) {
    // Keep station count accurate even if an event was missed
    _apClients = WiFi.softAPgetStationNum();
    return;
  }

  if (_gotIpFlag) {
    _gotIpFlag = false;
    _disconnectedFlag = false;
    _fromProvisioning = false;
    _connectStartMs = 0;
    _state = WifiState::STA_CONNECTED;
    _everConnected = true;
    _connectionLostUntilMs = 0;
    _connectedToastUntilMs = nowMs + 5000;
    startMdns();
    _timeMgr->syncNtp();
  }

  if (_disconnectedFlag) {
    _disconnectedFlag = false;
    if (_everConnected) {
      if (_state == WifiState::STA_CONNECTED) {
        _connectionLostUntilMs = nowMs + 5000;
      }
      _state = WifiState::STA_LOST;
    } else {
      // Still connecting on boot (keep showing CONNECTING TO: [SSID])
      _state = WifiState::STA_CONNECTING;
    }
  }

  // Timeout initial connection attempts and fall back to AP setup mode
  if (_state == WifiState::STA_CONNECTING && !_everConnected && _connectStartMs > 0) {
    uint32_t timeoutMs = _fromProvisioning ? 25000UL : 45000UL;
    if ((nowMs - _connectStartMs) >= timeoutMs) {
      Serial.printf("[WifiProvisioning] Connect timeout (%lu ms, fromProvisioning=%d) — returning to AP setup.\n",
                    static_cast<unsigned long>(timeoutMs), _fromProvisioning ? 1 : 0);
      if (_fromProvisioning) {
        _cfg->clearWifiCredentials();
      }
      enterApSetup();
      return;
    }
  }

  // Reconnect loop with 10s interval
  if ((_state == WifiState::STA_CONNECTING || _state == WifiState::STA_LOST) &&
      !_cfg->system().wifiSsid.isEmpty() &&
      (nowMs - _lastReconnectAttemptMs) >= 10000) {
    _lastReconnectAttemptMs = nowMs;
    WiFi.disconnect(false, false);
    WiFi.begin(_cfg->system().wifiSsid.c_str(), _cfg->system().wifiPass.c_str());
  }
}

String WifiProvisioning::ipString() const {
  if (_state == WifiState::AP_SETUP) {
    return MOSAICOS_AP_IP_STR;
  }
  if (_state == WifiState::STA_CONNECTED) {
    return WiFi.localIP().toString();
  }
  return "0.0.0.0";
}

int WifiProvisioning::rssi() const {
  return (_state == WifiState::STA_CONNECTED) ? WiFi.RSSI() : 0;
}

void WifiProvisioning::writeScanJson(JsonDocument& doc) {
  int16_t status = WiFi.scanComplete();
  if (status == WIFI_SCAN_RUNNING) {
    doc["scanning"] = true;
    doc["networks"].to<JsonArray>();
    return;
  }

  if (status == WIFI_SCAN_FAILED) {
    WiFi.scanNetworks(true, false);
    doc["scanning"] = true;
    doc["networks"].to<JsonArray>();
    return;
  }

  // Scan finished (status >= 0): deduplicate by SSID keeping strongest RSSI
  struct NetInfo {
    String ssid;
    int32_t rssi;
    bool secured;
  };

  std::map<String, NetInfo> uniqueNets;
  for (int16_t i = 0; i < status; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    int32_t r = WiFi.RSSI(i);
    bool sec = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    auto it = uniqueNets.find(ssid);
    if (it == uniqueNets.end() || r > it->second.rssi) {
      uniqueNets[ssid] = {ssid, r, sec};
    }
  }
  WiFi.scanDelete();

  std::vector<NetInfo> sorted;
  sorted.reserve(uniqueNets.size());
  for (const auto& kv : uniqueNets) {
    sorted.push_back(kv.second);
  }
  std::sort(sorted.begin(), sorted.end(), [](const NetInfo& a, const NetInfo& b) {
    return a.rssi > b.rssi;
  });

  doc["scanning"] = false;
  JsonArray arr = doc["networks"].to<JsonArray>();
  for (const auto& net : sorted) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = net.ssid;
    o["rssi"] = net.rssi;
    o["secured"] = net.secured;
  }
}
