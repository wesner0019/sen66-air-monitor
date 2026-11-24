#pragma once

// User settings, editable from the web page and stored in NVS (flash) so
// they survive reboots and firmware updates. config.h / aq_bands.h hold the
// defaults used until something is saved.
//
// Owned by the loop() task: the web server and the UI both run there. The
// sensor task never reads these; altitude changes reach it as a request.

#include <stddef.h>
#include <stdint.h>

#include "aq_bands.h"
#include "history.h"

// Dashboard style. Full: all nine tiles, 3x3. Large: the first tile in
// tileOrder across the screen in big type, the next three under it.
enum class ScreenLayout : uint8_t { Full, Large };
constexpr size_t kLargeLayoutTiles = 4;

struct Settings {
  BandLimits limits[kAirMetricCount];  // indexed by Metric: CO2, PM1..PM10, VOC, NOx
  bool useFahrenheit;
  bool use24HourClock;
  char timeZone[48];        // POSIX TZ string
  uint8_t backlight;        // 1..255
  bool nightDim;            // dim the backlight between nightStart and nightEnd
  uint16_t nightStartMin;   // minutes after midnight, local time
  uint16_t nightEndMin;
  uint8_t nightBacklight;   // 1..255
  uint16_t altitudeM;       // for CO2 pressure compensation
  ComfortRange tempComfortC;     // degC
  ComfortRange humidityComfort;  // %RH
  // Dashboard (and web page) tile order: position -> Metric, row by row.
  // Each Metric exactly once.
  uint8_t tileOrder[kMetricCount];
  // Battery capacity, for the time-left estimate: one 18650 is ~3000 mAh,
  // two in parallel ~6000. uint32_t, not uint16_t: a uint16_t would fit in
  // the previous layout's tail padding, and saved layouts are told apart by
  // size.
  uint32_t batteryMah;
  // Appended 2026-11-23. One byte, but after the uint32_t it still grows
  // sizeof(Settings) by 4 (tail padding), so the size tells it apart.
  ScreenLayout screenLayout;
};

// Loads saved settings over the defaults. Call first thing in setup().
void settingsBegin();

const Settings& settings();

// Validates, saves and applies. On failure returns false and fills `error`;
// nothing changes.
bool settingsUpdate(const Settings& next, char* error, size_t errorSize);

// Changes whenever settings change; lets the UI refresh what it caches.
uint32_t settingsVersion();

// Wi-Fi credentials, stored separately. Empty SSID = none saved.
void wifiCredentials(char* ssid, size_t ssidSize, char* password,
                     size_t passwordSize);
void saveWifiCredentials(const char* ssid, const char* password);
