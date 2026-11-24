#include <Arduino.h>
#include <Preferences.h>

#include <cstddef>

#include "settings.h"

#include "config.h"

namespace {

// NVS namespaces (max 15 chars). Settings are one blob, so adding a field
// changes its size. Known older layouts (SettingsV1..V5) are converted; any
// other size is ignored (defaults used).
constexpr const char* kSettingsNs = "aqm";
constexpr const char* kSettingsKey = "settings";
constexpr const char* kWifiNs = "wifi";

Settings current;
uint32_t version = 1;

// Older layouts, read and widened so an update keeps the operator's settings.
// Both have four limits, in this order: CO2, PM2.5, VOC, NOx.
constexpr size_t kOldLimits = 4;
constexpr Metric kOldLimitOrder[kOldLimits] = {Metric::Co2, Metric::Pm25,
                                               Metric::Voc, Metric::Nox};

// Saved until 2026-10-13: no comfort ranges.
struct SettingsV1 {
  BandLimits limits[kOldLimits];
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

// Saved until 2026-10-20: no PM1 / PM4 / PM10 limits.
struct SettingsV2 {
  BandLimits limits[kOldLimits];
  bool useFahrenheit;
  bool use24HourClock;
  char timeZone[48];
  uint8_t backlight;
  bool nightDim;
  uint16_t nightStartMin;
  uint16_t nightEndMin;
  uint8_t nightBacklight;
  uint16_t altitudeM;
  ComfortRange tempComfortC;
  ComfortRange humidityComfort;
};

// Saved until 2026-10-20 (later the same day): all seven limits, no tile
// order. Settings starts with this layout, so it is copied over the front of
// Settings as is.
struct SettingsV3 {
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
  ComfortRange tempComfortC;
  ComfortRange humidityComfort;
};
static_assert(offsetof(Settings, tileOrder) == sizeof(SettingsV3),
              "Settings must start with the SettingsV3 layout");

// Saved until 2026-10-26: no battery capacity. Settings is this plus
// batteryMah, so it too is copied over the front as is.
struct SettingsV4 {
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
  ComfortRange tempComfortC;
  ComfortRange humidityComfort;
  uint8_t tileOrder[kMetricCount];
};
static_assert(offsetof(Settings, batteryMah) == sizeof(SettingsV4),
              "Settings must start with the SettingsV4 layout");

// Saved until 2026-11-23: no screen layout. Settings is this plus
// screenLayout, so it is copied over the front as is.
struct SettingsV5 {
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
  ComfortRange tempComfortC;
  ComfortRange humidityComfort;
  uint8_t tileOrder[kMetricCount];
  uint32_t batteryMah;
};
static_assert(offsetof(Settings, screenLayout) == sizeof(SettingsV5),
              "Settings must start with the SettingsV5 layout");

// A saved blob is recognized by its size alone.
static_assert(sizeof(SettingsV1) != sizeof(SettingsV2) &&
                  sizeof(SettingsV1) != sizeof(SettingsV3) &&
                  sizeof(SettingsV2) != sizeof(SettingsV3) &&
                  sizeof(SettingsV3) != sizeof(SettingsV4) &&
                  sizeof(SettingsV4) != sizeof(SettingsV5) &&
                  sizeof(SettingsV5) != sizeof(Settings),
              "settings layouts must differ in size");

// The fields every older layout has; newer ones keep their defaults.
template <typename Old>
void copyCommon(Settings& s, const Old& old) {
  for (size_t i = 0; i < kOldLimits; i++) {
    s.limits[static_cast<size_t>(kOldLimitOrder[i])] = old.limits[i];
  }
  s.useFahrenheit = old.useFahrenheit;
  s.use24HourClock = old.use24HourClock;
  memcpy(s.timeZone, old.timeZone, sizeof s.timeZone);
  s.backlight = old.backlight;
  s.nightDim = old.nightDim;
  s.nightStartMin = old.nightStartMin;
  s.nightEndMin = old.nightEndMin;
  s.nightBacklight = old.nightBacklight;
  s.altitudeM = old.altitudeM;
}

Settings defaults() {
  Settings s = {};
  s.limits[static_cast<size_t>(Metric::Co2)] = kCo2Limits;
  s.limits[static_cast<size_t>(Metric::Pm1)] = kPm1Limits;
  s.limits[static_cast<size_t>(Metric::Pm25)] = kPm25Limits;
  s.limits[static_cast<size_t>(Metric::Pm4)] = kPm4Limits;
  s.limits[static_cast<size_t>(Metric::Pm10)] = kPm10Limits;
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
  for (size_t i = 0; i < kMetricCount; i++) s.tileOrder[i] = i;  // Metric order
  s.batteryMah = kBatteryCapacityMah;
  s.screenLayout = ScreenLayout::Full;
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
  static const char* const names[] = {"CO2", "PM1", "PM2.5", "PM4", "PM10", "VOC", "NOx"};
  static_assert(sizeof names / sizeof *names == kAirMetricCount, "one name per limit");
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
  bool placed[kMetricCount] = {};
  for (uint8_t m : s.tileOrder) {
    if (m >= kMetricCount || placed[m]) {
      return fail(error, size, "Tile order must list every reading once");
    }
    placed[m] = true;
  }
  if (s.batteryMah < 100 || s.batteryMah > 50000) {
    return fail(error, size, "Battery capacity must be 100-50000 mAh");
  }
  if (s.screenLayout != ScreenLayout::Full && s.screenLayout != ScreenLayout::Large) {
    return fail(error, size, "Unknown screen layout");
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
    } else if (savedSize == sizeof(SettingsV5)) {
      SettingsV5 v5;
      loaded = prefs.getBytes(kSettingsKey, &v5, sizeof v5) == sizeof v5;
      if (loaded) {
        memcpy(&saved, &v5, sizeof v5);  // screenLayout keeps its default
        Serial.println("[settings] converted saved settings from v5");
      }
    } else if (savedSize == sizeof(SettingsV4)) {
      SettingsV4 v4;
      loaded = prefs.getBytes(kSettingsKey, &v4, sizeof v4) == sizeof v4;
      if (loaded) {
        memcpy(&saved, &v4, sizeof v4);  // batteryMah keeps its default
        Serial.println("[settings] converted saved settings from v4");
      }
    } else if (savedSize == sizeof(SettingsV3)) {
      SettingsV3 v3;
      loaded = prefs.getBytes(kSettingsKey, &v3, sizeof v3) == sizeof v3;
      if (loaded) {
        memcpy(&saved, &v3, sizeof v3);  // tileOrder keeps its default
        Serial.println("[settings] converted saved settings from v3");
      }
    } else if (savedSize == sizeof(SettingsV2)) {
      SettingsV2 v2;
      loaded = prefs.getBytes(kSettingsKey, &v2, sizeof v2) == sizeof v2;
      if (loaded) {
        copyCommon(saved, v2);
        saved.tempComfortC = v2.tempComfortC;
        saved.humidityComfort = v2.humidityComfort;
        Serial.println("[settings] converted saved settings from v2");
      }
    } else if (savedSize == sizeof(SettingsV1)) {
      SettingsV1 v1;
      loaded = prefs.getBytes(kSettingsKey, &v1, sizeof v1) == sizeof v1;
      if (loaded) {
        copyCommon(saved, v1);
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
