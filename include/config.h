#pragma once

// Build-time defaults. The web page (Settings tab) overrides most of these at
// runtime and stores them in flash (settings.cpp); these apply until saved.
// Pins live in board_pins.h, default color bands in aq_bands.h.

#include <stdint.h>

// Unit for the temperature tile's big number. The tile footer and the
// details screen show the other unit as well.
constexpr bool kUseFahrenheit = true;

// Backlight brightness, 0..255.
constexpr uint8_t kBacklightLevel = 200;

// Print every SEN66 sample (~1/s) on the USB serial port at 115200.
constexpr bool kLogEverySample = true;

// A reading older than this is shown as stale (sensor stopped answering).
constexpr uint32_t kStaleAfterMs = 10000;

// Altitude of the monitor in metres, for the SEN66's CO2 pressure
// compensation (it assumes sea level otherwise and reads ~1% low per 85 m).
// Maple Grove, MN is ~290 m.
constexpr uint16_t kAltitudeMeters = 290;

// Default target for "Calibrate CO2": typical outdoor air in 2026. Adjust
// on the calibration screen when calibrating against a reference instead.
constexpr uint16_t kFreshAirCo2Ppm = 430;

// Local time zone as a POSIX TZ string: US Central, with daylight saving
// from the 2nd Sunday in March to the 1st Sunday in November.
constexpr const char* kTimeZone = "CST6CDT,M3.2.0,M11.1.0";

// false: "2:32 PM", true: "14:32".
constexpr bool kUse24HourClock = false;

// Name the board uses on the network (DHCP / router client list).
constexpr const char* kHostname = "sen66-air-monitor";

// Battery (power.cpp): default capacity for the time-left estimate (one
// 18650; set on the web page), and the on-battery backlight dimming: level
// 26 = 10%, after this long without a touch. Dimming costs ~4 mA vs ~28 mA
// at 78%.
constexpr uint32_t kBatteryCapacityMah = 3000;
constexpr uint8_t kBatteryDimLevel = 26;
constexpr uint32_t kBatteryDimAfterMs = 30000;

// Firmware updates (ota.cpp): the GitHub repository whose releases the
// monitor installs. Each release carries manifest.json and the firmware,
// made by .github/workflows/release.yml.
constexpr const char* kUpdateRepo = "wesner0019/sen66-air-monitor";
