#include <Arduino.h>
#include <WiFi.h>

#include "net_time.h"

#include "config.h"

#if __has_include("secrets.h")
#include "secrets.h"
#define HAVE_SECRETS 1
#else
#define HAVE_SECRETS 0
#endif

namespace {

// Anything earlier is the ESP32's unset clock (it boots at 1970), not real
// time: 2026-01-01T00:00:00Z.
constexpr time_t kValidAfter = 1767225600;

void formatTime12or24(char* out, size_t size, const tm& t, bool seconds) {
  if (kUse24HourClock) {
    if (seconds) {
      snprintf(out, size, "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
    } else {
      snprintf(out, size, "%02d:%02d", t.tm_hour, t.tm_min);
    }
    return;
  }
  const int hour = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
  const char* ampm = t.tm_hour < 12 ? "AM" : "PM";
  if (seconds) {
    snprintf(out, size, "%d:%02d:%02d %s", hour, t.tm_min, t.tm_sec, ampm);
  } else {
    snprintf(out, size, "%d:%02d %s", hour, t.tm_min, ampm);
  }
}

}  // namespace

constexpr const char* kNtpServer1 = "pool.ntp.org";
constexpr const char* kNtpServer2 = "time.google.com";
// time.google.com's published anycast address. Needs no DNS, so the clock
// still sets on a network whose DNS is broken (seen on Home_IOT, 2026-10-12:
// joined fine, every lookup failed).
constexpr const char* kNtpServer3 = "216.239.35.0";
// If the clock is still unset this long after joining, log why it might be.
constexpr uint32_t kSntpDiagnoseMs = 20000;

void netBegin() {
  setenv("TZ", kTimeZone, 1);
  tzset();
#if HAVE_SECRETS
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kHostname);
  WiFi.setAutoReconnect(true);
  WiFi.begin(kWifiSsid, kWifiPassword);
  Serial.printf("[net] joining %s\n", kWifiSsid);
#else
  Serial.println("[net] no include/secrets.h: Wi-Fi off, clock unset");
#endif
}

void netPoll() {
#if HAVE_SECRETS
  static bool wasConnected = false;
  static bool sntpStarted = false;
  static uint32_t joinedAt = 0;
  static bool diagnosed = false;
  static bool clockLogged = false;
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected != wasConnected) {
    wasConnected = connected;
    if (connected) {
      joinedAt = millis();
      Serial.printf("[net] joined %s, IP %s, gateway %s, DNS %s, %d dBm\n",
                    WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                    WiFi.gatewayIP().toString().c_str(),
                    WiFi.dnsIP(0).toString().c_str(),
                    static_cast<int>(WiFi.RSSI()));
      // Started once, after the network is up; SNTP then re-syncs hourly
      // on its own, across reconnects.
      if (!sntpStarted) {
        sntpStarted = true;
        configTzTime(kTimeZone, kNtpServer1, kNtpServer2, kNtpServer3);
      }
    } else {
      Serial.println("[net] Wi-Fi lost; reconnecting");
    }
  }
  if (connected && !diagnosed && !clockValid() &&
      millis() - joinedAt >= kSntpDiagnoseMs) {
    // Typical causes: a guest/IoT network that blocks internet or NTP
    // (UDP 123), or broken DNS.
    diagnosed = true;
    IPAddress ip;
    if (WiFi.hostByName(kNtpServer1, ip)) {
      Serial.printf("[net] clock not set %lus after joining; %s resolves to %s, "
                    "so NTP (UDP 123) may be blocked\n",
                    static_cast<unsigned long>(kSntpDiagnoseMs / 1000),
                    kNtpServer1, ip.toString().c_str());
    } else {
      Serial.printf("[net] clock not set; DNS lookup of %s failed\n",
                    kNtpServer1);
    }
  }
  // After a reset (not a power cut) the ESP32 keeps the time of day, so the
  // clock can be valid within a second of boot, before Wi-Fi has joined.
  // After power loss it waits for SNTP.
  if (!clockLogged && clockValid()) {
    clockLogged = true;
    char text[28];
    formatDateTime(text, sizeof text);
    Serial.printf("[net] clock valid at %lu ms after boot: %s\n",
                  static_cast<unsigned long>(millis()), text);
  }
#endif
}

bool wifiConfigured() { return HAVE_SECRETS; }

bool wifiConnected() { return HAVE_SECRETS && WiFi.status() == WL_CONNECTED; }

int wifiRssi() { return wifiConnected() ? WiFi.RSSI() : 0; }

bool clockValid() { return time(nullptr) >= kValidAfter; }

time_t clockNow() { return clockValid() ? time(nullptr) : 0; }

void formatClock(char* out, size_t size, time_t t) {
  if (t == 0) {
    strlcpy(out, "--:--", size);
    return;
  }
  tm local;
  localtime_r(&t, &local);
  formatTime12or24(out, size, local, false);
}

void formatWifiStatus(char* out, size_t size) {
  if (!HAVE_SECRETS) {
    strlcpy(out, "off (no secrets.h)", size);
    return;
  }
  switch (WiFi.status()) {
    case WL_CONNECTED:
      snprintf(out, size, "%.18s %d dBm", WiFi.SSID().c_str(),
               static_cast<int>(WiFi.RSSI()));
      break;
    case WL_NO_SSID_AVAIL: strlcpy(out, "network not found", size); break;
    case WL_CONNECT_FAILED: strlcpy(out, "join failed (password?)", size); break;
    case WL_CONNECTION_LOST: strlcpy(out, "connection lost", size); break;
    default: strlcpy(out, "connecting...", size); break;
  }
}

void formatIp(char* out, size_t size) {
  if (HAVE_SECRETS && WiFi.status() == WL_CONNECTED) {
    strlcpy(out, WiFi.localIP().toString().c_str(), size);
  } else {
    strlcpy(out, "--", size);
  }
}

void formatDateTime(char* out, size_t size) {
  const time_t now = clockNow();
  if (now == 0) {
    strlcpy(out, "not synced", size);
    return;
  }
  tm local;
  localtime_r(&now, &local);
  char date[12];
  char clock[16];
  strftime(date, sizeof date, "%b %d", &local);
  formatTime12or24(clock, sizeof clock, local, true);
  snprintf(out, size, "%s %s", date, clock);
}
