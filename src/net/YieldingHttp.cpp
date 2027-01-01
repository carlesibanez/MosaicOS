#include "YieldingHttp.h"
#include "TlsLock.h"
#include "version.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <memory>

namespace {

bool parseUrl(const String& url, const char* expectedScheme, uint16_t defaultPort, String& hostOut, uint16_t& portOut, String& pathOut) {
  String prefix = String(expectedScheme) + "://";
  if (!url.startsWith(prefix)) {
    return false;
  }
  const int hostStart = prefix.length();
  int slashIdx = url.indexOf('/', hostStart);
  String authority = (slashIdx >= 0) ? url.substring(hostStart, slashIdx) : url.substring(hostStart);
  pathOut = (slashIdx >= 0) ? url.substring(slashIdx) : String("/");
  if (pathOut.isEmpty()) pathOut = "/";

  int colonIdx = authority.lastIndexOf(':');
  if (colonIdx > 0) {
    hostOut = authority.substring(0, colonIdx);
    int parsedPort = authority.substring(colonIdx + 1).toInt();
    portOut = (parsedPort > 0 && parsedPort <= 65535) ? static_cast<uint16_t>(parsedPort) : defaultPort;
  } else {
    hostOut = authority;
    portOut = defaultPort;
  }
  hostOut.trim();
  return !hostOut.isEmpty();
}

String resolveRedirect(const String& currentUrl, const String& location) {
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

bool writeAll(Client& client, const uint8_t* data, size_t len, uint32_t timeoutMs) {
  size_t sent = 0;
  uint32_t lastActivity = millis();
  while (sent < len) {
    size_t n = client.write(data + sent, len - sent);
    if (n > 0) {
      sent += n;
      lastActivity = millis();
    } else if (!client.connected() || (millis() - lastActivity) >= timeoutMs) {
      return false;
    } else {
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  return true;
}

// Reads HTTP response headers and body strictly without Stream::timedRead() / readStringUntil(),
// yielding cooperatively so Core 0 (IDLE0, lwIP tcpip_thread) and Core 1 (async_tcp) never stall.
bool readResponse(
  Client& client,
  uint32_t timeoutMs,
  size_t maxBodyBytes,
  int& statusCodeOut,
  String& locationOut,
  String& bodyOut
) {
  statusCodeOut = 0;
  locationOut = "";
  bodyOut = "";

  int contentLength = -1;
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
                contentLength = val.toInt();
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
    return false;
  }

  // Skip body read for redirects
  if (statusCodeOut == 301 || statusCodeOut == 302 || statusCodeOut == 303 ||
      statusCodeOut == 307 || statusCodeOut == 308) {
    return true;
  }

  if (maxBodyBytes == 0) {
    return true;
  }

  if (contentLength > 0) {
    size_t reserveLen = min<size_t>(static_cast<size_t>(contentLength) + 1, maxBodyBytes + 1);
    bodyOut.reserve(reserveLen);
  }

  uint8_t buf[512];
  lastActivity = millis();
  while (bodyOut.length() < maxBodyBytes) {
    if (contentLength > 0 && bodyOut.length() >= static_cast<size_t>(contentLength)) {
      break;
    }
    int avail = client.available();
    if (avail > 0) {
      size_t want = min<size_t>(sizeof(buf), static_cast<size_t>(avail));
      size_t room = maxBodyBytes - bodyOut.length();
      if (want > room) want = room;
      int n = client.read(buf, want);
      if (n > 0) {
        bodyOut.concat(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
        lastActivity = millis();
        vTaskDelay(1);
      } else if (n < 0) {
        break;
      } else {
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    } else {
      if (!client.connected()) {
        break;
      }
      if ((millis() - lastActivity) >= timeoutMs) {
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }

  return true;
}

} // namespace

namespace YieldingHttp {

bool httpsGet(
  const String& initialUrl,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs,
  size_t maxBodyBytes,
  const HttpHeader* extraHeaders,
  size_t extraHeaderCount,
  uint8_t maxRedirects
) {
  bodyOut = "";
  httpCodeOut = 0;

  if (TlsLock::isOtaPaused() || WiFi.status() != WL_CONNECTED) {
    return false;
  }

  TlsLock::Guard tlsGuard(15000);
  if (!tlsGuard.locked()) {
    return false;
  }

  String url = initialUrl;
  for (uint8_t hop = 0; hop <= maxRedirects; hop++) {
    String host;
    uint16_t port = 443;
    String path;
    if (!parseUrl(url, "https", 443, host, port, path)) {
      return false;
    }

    std::unique_ptr<WiFiClientSecure> client(new WiFiClientSecure());
    if (!client) {
      return false;
    }
    client->setInsecure();
    client->setTimeout(timeoutMs);    // milliseconds
    client->setHandshakeTimeout(12);  // seconds

    if (!client->connect(host.c_str(), port)) {
      client->stop();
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
    req += "\r\nAccept-Encoding: identity\r\n";
    if (extraHeaders != nullptr) {
      for (size_t i = 0; i < extraHeaderCount; i++) {
        if (extraHeaders[i].name && extraHeaders[i].name[0] != '\0' &&
            extraHeaders[i].value && extraHeaders[i].value[0] != '\0') {
          req += extraHeaders[i].name;
          req += ": ";
          req += extraHeaders[i].value;
          req += "\r\n";
        }
      }
    }
    req += "Connection: close\r\n\r\n";

    if (!writeAll(*client, reinterpret_cast<const uint8_t*>(req.c_str()), req.length(), timeoutMs)) {
      client->stop();
      return false;
    }

    String location;
    bool ok = readResponse(*client, timeoutMs, maxBodyBytes, httpCodeOut, location, bodyOut);
    client->stop();

    if (!ok) {
      return false;
    }

    if (httpCodeOut == 301 || httpCodeOut == 302 || httpCodeOut == 303 ||
        httpCodeOut == 307 || httpCodeOut == 308) {
      if (location.isEmpty() || hop == maxRedirects) {
        return false;
      }
      url = resolveRedirect(url, location);
      continue;
    }

    return httpCodeOut >= 200 && httpCodeOut < 300;
  }

  return false;
}

bool httpGet(
  const String& url,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs,
  size_t maxBodyBytes
) {
  bodyOut = "";
  httpCodeOut = 0;

  if (TlsLock::isOtaPaused() || WiFi.status() != WL_CONNECTED) {
    return false;
  }

  String host;
  uint16_t port = 80;
  String path;
  if (!parseUrl(url, "http", 80, host, port, path)) {
    return false;
  }

  WiFiClient client;
  client.setTimeout(timeoutMs);
  if (!client.connect(host.c_str(), port, timeoutMs)) {
    client.stop();
    return false;
  }

  String hostHeader = (port == 80) ? host : (host + ":" + String(port));
  String req;
  req.reserve(192 + path.length() + hostHeader.length());
  req += "GET ";
  req += path;
  req += " HTTP/1.0\r\nHost: ";
  req += hostHeader;
  req += "\r\nUser-Agent: ";
  req += MOSAICOS_USER_AGENT;
  req += "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";

  if (!writeAll(client, reinterpret_cast<const uint8_t*>(req.c_str()), req.length(), timeoutMs)) {
    client.stop();
    return false;
  }

  String location;
  bool ok = readResponse(client, timeoutMs, maxBodyBytes, httpCodeOut, location, bodyOut);
  client.stop();
  return ok && httpCodeOut >= 200 && httpCodeOut < 300;
}

bool httpPostJson(
  const String& url,
  const String& payload,
  const char* userAgent,
  String& bodyOut,
  int& httpCodeOut,
  uint32_t timeoutMs,
  size_t maxBodyBytes
) {
  bodyOut = "";
  httpCodeOut = 0;

  if (TlsLock::isOtaPaused() || WiFi.status() != WL_CONNECTED) {
    return false;
  }

  String host;
  uint16_t port = 80;
  String path;
  if (!parseUrl(url, "http", 80, host, port, path)) {
    return false;
  }

  WiFiClient client;
  client.setTimeout(timeoutMs);
  if (!client.connect(host.c_str(), port, timeoutMs)) {
    client.stop();
    return false;
  }

  String hostHeader = (port == 80) ? host : (host + ":" + String(port));
  String req;
  req.reserve(256 + path.length() + hostHeader.length());
  req += "POST ";
  req += path;
  req += " HTTP/1.0\r\nHost: ";
  req += hostHeader;
  req += "\r\nUser-Agent: ";
  req += (userAgent && userAgent[0] != '\0') ? userAgent : MOSAICOS_USER_AGENT;
  req += "\r\nContent-Type: application/json\r\nContent-Length: ";
  req += String(payload.length());
  req += "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";

  if (!writeAll(client, reinterpret_cast<const uint8_t*>(req.c_str()), req.length(), timeoutMs) ||
      !writeAll(client, reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length(), timeoutMs)) {
    client.stop();
    return false;
  }

  String location;
  bool ok = readResponse(client, timeoutMs, maxBodyBytes, httpCodeOut, location, bodyOut);
  client.stop();
  return ok && httpCodeOut >= 200 && httpCodeOut < 300;
}

} // namespace YieldingHttp
