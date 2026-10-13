#include <Arduino.h>
#include <Preferences.h>

#include "settings.h"

#include "config.h"

namespace {

// NVS namespaces (max 15 chars). Settings are one blob, so adding a field
// changes its size. Known older layouts (SettingsV1) are converted; any other
// size is ignored (defaults used).
constexpr const char* kSettingsNs = "aqm";
constexpr const char* kSettingsKey = "settings";
constexpr const char* kWifiNs = "wifi";

Settings current;
uint32_t version = 1;

// Layout saved until 2026-10-13 (no comfort ranges). Read and widened so an
// update keeps the operator's settings.
struct SettingsV1 {
  BandLimits limits[kAirMetricCount];
  bool useFahrenheit;
  bool use24HourClock;
  char timeZone[48];
  uint8_t backlight;
  bool nightDim;
  uint16_t nightStartMin;
  uint16_t nightEndMin;
  uint8_t nightBacklight;
  uint16_t altitudeM;
};

Settings defaults() {
  Settings s = {};
  s.limits[static_cast<size_t>(Metric::Co2)] = kCo2Limits;
  s.limits[static_cast<size_t>(Metric::Pm25)] = kPm25Limits;
  s.limits[static_cast<size_t>(Metric::Voc)] = kVocLimits;
  s.limits[static_cast<size_t>(Metric::Nox)] = kNoxLimits;
  s.useFahrenheit = kUseFahrenheit;
  s.use24HourClock = kUse24HourClock;
  strlcpy(s.timeZone, kTimeZone, sizeof s.timeZone);
  s.backlight = kBacklightLevel;
  s.nightDim = false;
  s.nightStartMin = 22 * 60;
  s.nightEndMin = 7 * 60;
  s.nightBacklight = 20;
  s.altitudeM = kAltitudeMeters;
  s.tempComfortC = kTempComfortC;
  s.humidityComfort = kHumidityComfort;
  return s;
}

bool fail(char* error, size_t size, const char* message) {
  strlcpy(error, message, size);
  return false;
}

bool rising(const ComfortRange& r) {
  return r.low_far < r.low_ok && r.low_ok < r.high_ok && r.high_ok < r.high_far;
}

bool validate(const Settings& s, char* error, size_t size) {
  static const char* const names[kAirMetricCount] = {"CO2", "PM2.5", "VOC", "NOx"};
  for (size_t m = 0; m < kAirMetricCount; m++) {
    const BandLimits& l = s.limits[m];
    if (!(l.good_max > 0 && l.good_max < l.moderate_max &&
          l.moderate_max < l.poor_max && l.poor_max <= 10000)) {
      char msg[64];
      snprintf(msg, sizeof msg,
               "%s limits must rise: good < moderate < poor", names[m]);
      return fail(error, size, msg);
    }
  }
  if (s.timeZone[0] == '\0') return fail(error, size, "Time zone is empty");
  if (s.backlight == 0 || s.nightBacklight == 0) {
    return fail(error, size, "Brightness must be at least 1");
  }
  if (s.nightStartMin >= 24 * 60 || s.nightEndMin >= 24 * 60) {
    return fail(error, size, "Night times must be within the day");
  }
  if (s.altitudeM > 5000) return fail(error, size, "Altitude must be 0-5000 m");
  if (!rising(s.tempComfortC) || s.tempComfortC.low_far < -20 ||
      s.tempComfortC.high_far > 50) {
    return fail(error, size, "Temperature comfort values must rise, within -20..50 C");
  }
  if (!rising(s.humidityComfort) || s.humidityComfort.low_far < 0 ||
      s.humidityComfort.high_far > 100) {
    return fail(error, size, "Humidity comfort values must rise, within 0..100 %");
  }
  return true;
}

}  // namespace

void settingsBegin() {
  current = defaults();
  Preferences prefs;
  if (prefs.begin(kSettingsNs, true)) {
    const size_t savedSize =
        prefs.isKey(kSettingsKey) ? prefs.getBytesLength(kSettingsKey) : 0;
    Settings saved = defaults();
    bool loaded = false;
    if (savedSize == sizeof(Settings)) {
      loaded = prefs.getBytes(kSettingsKey, &saved, sizeof saved) == sizeof saved;
    } else if (savedSize == sizeof(SettingsV1)) {
      // Older layout: copy its fields, keep the defaults for newer ones.
      SettingsV1 v1;
      loaded = prefs.getBytes(kSettingsKey, &v1, sizeof v1) == sizeof v1;
      if (loaded) {
        memcpy(saved.limits, v1.limits, sizeof saved.limits);
        saved.useFahrenheit = v1.useFahrenheit;
        saved.use24HourClock = v1.use24HourClock;
        memcpy(saved.timeZone, v1.timeZone, sizeof saved.timeZone);
        saved.backlight = v1.backlight;
        saved.nightDim = v1.nightDim;
        saved.nightStartMin = v1.nightStartMin;
        saved.nightEndMin = v1.nightEndMin;
        saved.nightBacklight = v1.nightBacklight;
        saved.altitudeM = v1.altitudeM;
        Serial.println("[settings] converted saved settings from v1");
      }
    }
    if (loaded) {
      char error[64];
      saved.timeZone[sizeof saved.timeZone - 1] = '\0';
      if (validate(saved, error, sizeof error)) {
        current = saved;
      } else {
        Serial.printf("[settings] saved settings invalid (%s); defaults\n", error);
      }
    }
    prefs.end();
  }
  Serial.println("[settings] loaded");
}

const Settings& settings() { return current; }

bool settingsUpdate(const Settings& next, char* error, size_t errorSize) {
  if (!validate(next, error, errorSize)) return false;
  Preferences prefs;
  if (!prefs.begin(kSettingsNs, false) ||
      prefs.putBytes(kSettingsKey, &next, sizeof next) != sizeof next) {
    prefs.end();
    return fail(error, errorSize, "Could not save to flash");
  }
  prefs.end();
  current = next;
  version++;
  Serial.println("[settings] saved");
  return true;
}

uint32_t settingsVersion() { return version; }

void wifiCredentials(char* ssid, size_t ssidSize, char* password,
                     size_t passwordSize) {
  ssid[0] = '\0';
  password[0] = '\0';
  Preferences prefs;
  if (!prefs.begin(kWifiNs, true)) return;  // fails until first saved
  if (prefs.isKey("ssid")) prefs.getString("ssid", ssid, ssidSize);
  if (prefs.isKey("pass")) prefs.getString("pass", password, passwordSize);
  prefs.end();
}

void saveWifiCredentials(const char* ssid, const char* password) {
  Preferences prefs;
  if (!prefs.begin(kWifiNs, false)) return;
  prefs.putString("ssid", ssid);
  prefs.putString("pass", password);
  prefs.end();
  Serial.printf("[settings] Wi-Fi network set to %s\n", ssid);
}
