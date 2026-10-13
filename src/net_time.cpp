#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_sntp.h>

#include "net_time.h"

#include "config.h"
#include "settings.h"

// secrets.h only seeds the stored credentials on the first boot that has
// none; after that the web page owns them.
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

constexpr const char* kNtpServer1 = "pool.ntp.org";
constexpr const char* kNtpServer2 = "time.google.com";
// time.google.com's published anycast address. Needs no DNS, so the clock
// still sets on a network whose DNS is broken (seen on Home_IOT, 2026-10-12:
// joined fine, every lookup failed).
constexpr const char* kNtpServer3 = "216.239.35.0";
// If the clock is still unset this long after joining, log why it might be.
constexpr uint32_t kSntpDiagnoseMs = 20000;

// Setup hotspot: opened when the saved network has not been reachable for
// this long (or none is saved), closed once the station has been connected
// for kApCloseAfterMs. Open network, only up while needed.
constexpr const char* kApSsid = "SEN66-Setup";
constexpr uint32_t kApFallbackMs = 90000;
constexpr uint32_t kApCloseAfterMs = 30000;
// With the hotspot up, the station retries this often. Each attempt scans
// channels and briefly drops hotspot clients, so not continuously.
constexpr uint32_t kApStaRetryMs = 60000;

char ssid[33] = "";
char password[65] = "";
bool apActive = false;
DNSServer dns;  // answers every name with the hotspot's IP (captive portal)
bool mdnsStarted = false;
uint32_t disconnectedSince = 0;  // millis() when the station last lost/started
uint32_t connectedSince = 0;
uint32_t lastStaAttempt = 0;
uint32_t reconnectAt = 0;  // pending credential change, 0 = none
// Set by SNTP's callback. clockValid() alone is not enough after a reset:
// the time then comes from the RTC's RC oscillator and was ~1 min behind
// after ~11 h (2026-10-13) until SNTP corrected it.
volatile bool synced = false;

void onTimeSync(struct timeval*) { synced = true; }

void formatTime12or24(char* out, size_t size, const tm& t, bool seconds) {
  if (settings().use24HourClock) {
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

void startMdns() {
  if (mdnsStarted) return;
  mdnsStarted = MDNS.begin(kHostname);
  if (mdnsStarted) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("[net] mDNS: http://%s.local\n", kHostname);
  }
}

void joinStation() {
  if (ssid[0] == '\0') return;
  WiFi.begin(ssid, password);
  lastStaAttempt = millis();
  Serial.printf("[net] joining %s\n", ssid);
}

void startAp() {
  if (apActive) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(kApSsid);
  // Manual, spaced station retries while the hotspot is up (see above).
  WiFi.setAutoReconnect(false);
  dns.start(53, "*", WiFi.softAPIP());
  apActive = true;
  startMdns();
  Serial.printf("[net] setup hotspot %s up at %s\n", kApSsid,
                WiFi.softAPIP().toString().c_str());
}

void stopAp() {
  if (!apActive) return;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  apActive = false;
  Serial.println("[net] setup hotspot closed");
}

void logClock() {
  // After a reset (not a power cut) the ESP32 keeps the time of day, so the
  // clock can be valid within a second of boot, before Wi-Fi has joined.
  // After power loss it waits for SNTP.
  static bool logged = false;
  if (logged || !clockValid()) return;
  logged = true;
  char text[28];
  formatDateTime(text, sizeof text);
  Serial.printf("[net] clock valid at %lu ms after boot: %s\n",
                static_cast<unsigned long>(millis()), text);
}

}  // namespace

void netBegin() {
  netApplyTimeZone();
  wifiCredentials(ssid, sizeof ssid, password, sizeof password);
#if HAVE_SECRETS
  if (ssid[0] == '\0') {
    saveWifiCredentials(kWifiSsid, kWifiPassword);
    wifiCredentials(ssid, sizeof ssid, password, sizeof password);
    Serial.println("[net] Wi-Fi credentials copied from secrets.h");
  }
#endif
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kHostname);
  WiFi.setAutoReconnect(true);
  disconnectedSince = millis();
  if (ssid[0]) {
    joinStation();
  } else {
    Serial.println("[net] no Wi-Fi saved");
    startAp();
  }
}

void netPoll() {
  static bool wasConnected = false;
  static bool sntpStarted = false;
  static bool diagnosed = false;
  const uint32_t now = millis();

  if (reconnectAt && static_cast<int32_t>(now - reconnectAt) >= 0) {
    reconnectAt = 0;
    WiFi.disconnect();
    disconnectedSince = now;
    joinStation();
  }

  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected != wasConnected) {
    wasConnected = connected;
    if (connected) {
      connectedSince = now;
      Serial.printf("[net] joined %s, IP %s, gateway %s, DNS %s, %d dBm\n",
                    WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                    WiFi.gatewayIP().toString().c_str(),
                    WiFi.dnsIP(0).toString().c_str(),
                    static_cast<int>(WiFi.RSSI()));
      startMdns();
      // Started once, after the network is up; SNTP then re-syncs hourly
      // on its own, across reconnects.
      if (!sntpStarted) {
        sntpStarted = true;
        sntp_set_time_sync_notification_cb(onTimeSync);
        configTzTime(settings().timeZone, kNtpServer1, kNtpServer2, kNtpServer3);
      }
    } else {
      disconnectedSince = now;
      Serial.println("[net] Wi-Fi lost; reconnecting");
    }
  }

  if (!connected && !apActive && now - disconnectedSince >= kApFallbackMs) {
    startAp();
  }
  if (apActive) {
    dns.processNextRequest();
    if (connected && now - connectedSince >= kApCloseAfterMs) stopAp();
    if (!connected && ssid[0] && now - lastStaAttempt >= kApStaRetryMs) {
      joinStation();
    }
  }

  if (connected && !diagnosed && !clockValid() &&
      now - connectedSince >= kSntpDiagnoseMs) {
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
  logClock();
}

void netApplyTimeZone() {
  setenv("TZ", settings().timeZone, 1);
  tzset();
}

void netSetWifi(const char* newSsid, const char* newPassword) {
  saveWifiCredentials(newSsid, newPassword);
  strlcpy(ssid, newSsid, sizeof ssid);
  strlcpy(password, newPassword, sizeof password);
  // Give the web server a moment to send its reply over the old link.
  reconnectAt = millis() + 1500;
}

bool wifiConfigured() { return ssid[0] != '\0'; }

bool wifiConnected() { return WiFi.status() == WL_CONNECTED; }

int wifiRssi() { return wifiConnected() ? WiFi.RSSI() : 0; }

bool wifiSetupActive() { return apActive; }

const char* wifiSetupSsid() { return kApSsid; }

bool clockValid() { return time(nullptr) >= kValidAfter; }

bool clockSynced() { return synced; }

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

void formatDate(char* out, size_t size, time_t t) {
  if (t == 0) {
    strlcpy(out, "--", size);
    return;
  }
  tm local;
  localtime_r(&t, &local);
  strftime(out, size, "%b %d", &local);
}

void formatWifiStatus(char* out, size_t size) {
  if (WiFi.status() == WL_CONNECTED) {
    snprintf(out, size, "%.18s %d dBm", WiFi.SSID().c_str(),
             static_cast<int>(WiFi.RSSI()));
  } else if (apActive) {
    snprintf(out, size, "setup: join %s", kApSsid);
  } else if (!wifiConfigured()) {
    strlcpy(out, "no network saved", size);
  } else {
    switch (WiFi.status()) {
      case WL_NO_SSID_AVAIL: strlcpy(out, "network not found", size); break;
      case WL_CONNECT_FAILED: strlcpy(out, "join failed (password?)", size); break;
      case WL_CONNECTION_LOST: strlcpy(out, "connection lost", size); break;
      default: strlcpy(out, "connecting...", size); break;
    }
  }
}

void formatIp(char* out, size_t size) {
  if (WiFi.status() == WL_CONNECTED) {
    strlcpy(out, WiFi.localIP().toString().c_str(), size);
  } else if (apActive) {
    strlcpy(out, WiFi.softAPIP().toString().c_str(), size);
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
