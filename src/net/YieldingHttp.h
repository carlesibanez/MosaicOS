#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

namespace YieldingHttp {

struct HttpHeader {
  const char* name;
  const char* value;
};

bool httpsGet(
  const String& url,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs = 6000,
  size_t maxBodyBytes = 98304,
  const HttpHeader* extraHeaders = nullptr,
  size_t extraHeaderCount = 0,
  uint8_t maxRedirects = 3
);

bool httpGet(
  const String& url,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs = 6000,
  size_t maxBodyBytes = 16384
);

bool httpPostJson(
  const String& url,
  const String& payload,
  const char* userAgent,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs = 7000,
  size_t maxBodyBytes = 32768
);

} // namespace YieldingHttp
