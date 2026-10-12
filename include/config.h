#pragma once

// User-tunable behaviour. Pins live in board_pins.h, color bands in
// aq_bands.h.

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

// Local time zone as a POSIX TZ string: US Central, with daylight saving
// from the 2nd Sunday in March to the 1st Sunday in November.
constexpr const char* kTimeZone = "CST6CDT,M3.2.0,M11.1.0";

// false: "2:32 PM", true: "14:32".
constexpr bool kUse24HourClock = false;

// Name the board uses on the network (DHCP / router client list).
constexpr const char* kHostname = "sen66-air-monitor";
