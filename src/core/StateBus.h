#pragma once

#include <Arduino.h>
#include <functional>
#include <vector>

// Lightweight internal event hook so future system-wide Integrations
// (e.g., Home Assistant MQTT Discovery) can observe & control MosaicOS
// without coupling directly to individual Apps.
class StateBus {
public:
  using Listener = std::function<void(const char* topic, const char* payload)>;

  void subscribe(Listener cb) {
    _listeners.push_back(std::move(cb));
  }

  void publish(const char* topic, const char* payload = "") const {
    for (const auto& cb : _listeners) {
      if (cb) cb(topic, payload);
    }
  }

private:
  std::vector<Listener> _listeners;
};
