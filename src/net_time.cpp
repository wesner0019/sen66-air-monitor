#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_sntp.h>
#include <sys/time.h>

#include <algorithm>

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
// Started from the device's Wi-Fi setup button: stays up this long (or until
// a newly saved network has been joined for kApCloseAfterMs), even while the
// station is connected.
constexpr uint32_t kManualSetupMs = 10 * 60 * 1000;
// Network list for the setup page. A scan that cannot start (the station is
// mid-join) is retried this often.
constexpr size_t kMaxNetworks = 20;
constexpr uint32_t kScanRetryMs = 5000;

// What the station's last attempt on a newly saved network came to.
enum class JoinResult : uint8_t { None, Joining, Joined, WrongPassword, NotFound, Failed };

char ssid[33] = "";
char password[65] = "";
bool apActive = false;
DNSServer dns;  // answers every name with the hotspot's IP (captive portal)
bool mdnsStarted = false;
uint32_t disconnectedSince = 0;  // millis() when the station last lost/started
uint32_t connectedSince = 0;
uint32_t lastStaAttempt = 0;
uint32_t reconnectAt = 0;  // pending credential change, 0 = none
uint32_t manualUntil = 0;  // millis() deadline of a button-started hotspot, 0 = none
WifiNetwork networks[kMaxNetworks];
size_t networkCount = 0;
bool scanWanted = false;  // start a scan at scanAt
bool scanRunning = false;
uint32_t scanAt = 0;
uint32_t scanStartedAt = 0;
// Set from the Wi-Fi event task when a saved network accepts or refuses us;
// None outside a save.
volatile JoinResult joinResult = JoinResult::None;
bool sessionJoined = false;  // this hotspot session ended by joining a network
// Counted by SNTP's callback (every sync, about hourly). clockValid() alone is
// not enough after a reset: the time then comes from the ESP32's own RTC,
// whose RC oscillator was ~1 min behind after ~11 h (2026-10-13) until SNTP
// corrected it.
volatile uint32_t syncs = 0;
bool fromRtc = false;  // set from the DS3231 at boot (ds3231.cpp)

void onTimeSync(struct timeval*) { syncs = syncs + 1; }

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

// Station disconnect reasons, as the setup screen words them. Wrong
// passwords mostly show up as handshake timeouts, not AUTH_FAIL.
JoinResult classifyRefusal(uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
      return JoinResult::WrongPassword;
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
      return JoinResult::NotFound;
    default:
      return JoinResult::Failed;
  }
}

// Copies a finished scan: one entry per name (its strongest access point),
// at most kMaxNetworks, strongest first.
void keepScanResults(int found) {
  size_t count = 0;
  for (int i = 0; i < found; i++) {
    const String name = WiFi.SSID(i);
    if (name.isEmpty() || name.length() >= sizeof networks[0].ssid) continue;
    const int8_t rssi = static_cast<int8_t>(WiFi.RSSI(i));
    size_t j = 0;
    while (j < count && strcmp(networks[j].ssid, name.c_str()) != 0) j++;
    if (j < count) {
      networks[j].rssi = std::max(networks[j].rssi, rssi);
      continue;
    }
    if (count == kMaxNetworks) {
      // Full: replace the weakest, if this one is stronger.
      j = std::min_element(networks, networks + count,
                           [](const WifiNetwork& a, const WifiNetwork& b) {
                             return a.rssi < b.rssi;
                           }) -
          networks;
      if (networks[j].rssi >= rssi) continue;
    } else {
      count++;
    }
    strlcpy(networks[j].ssid, name.c_str(), sizeof networks[j].ssid);
    networks[j].rssi = rssi;
    networks[j].secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  std::sort(networks, networks + count,
            [](const WifiNetwork& a, const WifiNetwork& b) { return a.rssi > b.rssi; });
  networkCount = count;
}

void pollScan(uint32_t now) {
  if (scanRunning) {
    const int16_t found = WiFi.scanComplete();
    if (found == WIFI_SCAN_RUNNING) return;
    scanRunning = false;
    if (found < 0) {
      Serial.println("[net] network scan failed; retrying");
      scanWanted = true;
      scanAt = now + kScanRetryMs;
      return;
    }
    keepScanResults(found);
    WiFi.scanDelete();
    Serial.printf("[net] scan found %u networks in %lu ms\n",
                  static_cast<unsigned>(networkCount),
                  static_cast<unsigned long>(now - scanStartedAt));
    return;
  }
  if (!scanWanted || static_cast<int32_t>(now - scanAt) < 0) return;
  if (WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING) {
    scanWanted = false;
    scanRunning = true;
    scanStartedAt = now;
  } else {
    scanAt = now + kScanRetryMs;  // radio busy, e.g. joining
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
  joinResult = JoinResult::None;
  sessionJoined = false;
  // List networks now, while no phone is on the hotspot to be stalled by it.
  scanWanted = true;
  scanAt = millis() + 500;
  startMdns();
  Serial.printf("[net] setup hotspot %s up at %s\n", kApSsid,
                WiFi.softAPIP().toString().c_str());
}

void stopAp() {
  if (!apActive) return;
  manualUntil = 0;
  sessionJoined = joinResult == JoinResult::Joined && wifiConnected();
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
  // Log phones joining/leaving the setup hotspot (count only).
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        Serial.printf("[net] a device joined the setup hotspot (%d connected)\n",
                      WiFi.softAPgetStationNum());
      },
      ARDUINO_EVENT_WIFI_AP_STACONNECTED);
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        Serial.printf("[net] a device left the setup hotspot (%d connected)\n",
                      WiFi.softAPgetStationNum());
      },
      ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
  // Why the station dropped or was refused, logged once per new reason so a
  // flaky router does not flood the log; and the result of a saved network.
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t info) {
        static uint8_t lastLogged = 0;
        const uint8_t reason = info.wifi_sta_disconnected.reason;
        if (reason == WIFI_REASON_ASSOC_LEAVE) return;  // our own disconnect()
        if (joinResult != JoinResult::None) joinResult = classifyRefusal(reason);
        if (reason != lastLogged) {
          lastLogged = reason;
          Serial.printf("[net] station refused/dropped: %s (%u)\n",
                        WiFi.STA.disconnectReasonName(
                            static_cast<wifi_err_reason_t>(reason)),
                        reason);
        }
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        if (joinResult != JoinResult::None) joinResult = JoinResult::Joined;
      },
      ARDUINO_EVENT_WIFI_STA_GOT_IP);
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
    // Also restarts the hotspot's 30 s close-after-join countdown, in case
    // the disconnect is not seen below before the new join.
    connectedSince = now;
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
    if (manualUntil) {
      // Button-started: up until its deadline, unless the station is down
      // (then it simply stays up as the fallback hotspot).
      if (static_cast<int32_t>(now - manualUntil) >= 0) {
        Serial.println("[net] setup hotspot timed out");
        manualUntil = 0;
        if (connected) stopAp();
      }
    } else if (connected && !reconnectAt && now - connectedSince >= kApCloseAfterMs) {
      // Not while a just-saved network is still to be joined: the station
      // is then usually still on the old one, which would close the hotspot
      // before the phone hears how the new one went (seen 2026-10-20).
      stopAp();
    }
    // millis(), not `now`: a join just above (after a save) stamps
    // lastStaAttempt later than `now`, and `now - lastStaAttempt` would wrap
    // and start a second join on top of it (seen 2026-10-20).
    if (!connected && ssid[0] && millis() - lastStaAttempt >= kApStaRetryMs &&
        !scanRunning) {
      joinStation();
    }
  }
  pollScan(now);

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
  // A new network ends a button-started session: the hotspot then closes 30 s
  // after the station has joined, as in the automatic case.
  manualUntil = 0;
  joinResult = JoinResult::Joining;
  // Give the web server a moment to send its reply over the old link.
  reconnectAt = millis() + 1500;
}

bool wifiConfigured() { return ssid[0] != '\0'; }

bool wifiConnected() { return WiFi.status() == WL_CONNECTED; }

int wifiRssi() { return wifiConnected() ? WiFi.RSSI() : 0; }

bool wifiSetupActive() { return apActive; }

void netStartSetup() {
  startAp();
  manualUntil = millis() + kManualSetupMs;
  if (manualUntil == 0) manualUntil = 1;  // 0 means "none"
  Serial.println("[net] setup hotspot started from the device (10 min)");
}

void netStopSetup() {
  // Stopped by hand: if the station is down, the automatic fallback brings
  // the hotspot back after another 90 s.
  disconnectedSince = millis();
  stopAp();
}

const char* wifiSetupSsid() { return kApSsid; }

size_t wifiNetworks(const WifiNetwork** list) {
  *list = networks;
  return networkCount;
}

bool wifiScanning() { return scanWanted || scanRunning; }

void netRescan() {
  scanWanted = true;
  scanAt = millis();
}

SetupStatus setupStatus() {
  SetupStatus s{};
  strlcpy(s.ssid, ssid, sizeof s.ssid);
  if (!apActive) {
    s.step = sessionJoined ? SetupStep::Done : SetupStep::Off;
    return s;
  }
  s.phones = WiFi.softAPgetStationNum();
  const uint32_t now = millis();
  if (manualUntil) {
    const int32_t left = static_cast<int32_t>(manualUntil - now);
    s.secondsLeft = left > 0 ? (left + 999) / 1000 : 0;
  } else if (wifiConnected()) {
    const uint32_t up = now - connectedSince;
    s.secondsLeft = up < kApCloseAfterMs ? (kApCloseAfterMs - up + 999) / 1000 : 0;
  }
  switch (joinResult) {
    case JoinResult::None:
      s.step = s.phones ? SetupStep::PhoneJoined : SetupStep::WaitingForPhone;
      break;
    case JoinResult::Joining: s.step = SetupStep::Joining; break;
    case JoinResult::Joined: s.step = SetupStep::Joined; break;
    case JoinResult::WrongPassword: s.step = SetupStep::WrongPassword; break;
    case JoinResult::NotFound: s.step = SetupStep::NotFound; break;
    case JoinResult::Failed: s.step = SetupStep::Failed; break;
  }
  return s;
}

bool clockValid() { return time(nullptr) >= kValidAfter; }

bool clockSynced() { return syncs > 0 || fromRtc; }

bool clockSetFromRtc(const timeval& tv) {
  if (syncs > 0 || tv.tv_sec < kValidAfter) return false;
  settimeofday(&tv, nullptr);
  fromRtc = true;
  return true;
}

uint32_t clockSntpSyncs() { return syncs; }

const char* clockSource() {
  if (syncs > 0) return "sntp";
  if (fromRtc) return "rtc";
  return clockValid() ? "kept" : "none";
}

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
