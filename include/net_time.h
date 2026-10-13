#pragma once

// Wi-Fi (station) and the wall clock, set by SNTP once Wi-Fi is up. The
// board has no battery-backed RTC, so after every power-up the clock is
// unknown until SNTP answers (typically a few seconds after Wi-Fi joins).

#include <stddef.h>
#include <stdint.h>
#include <time.h>

// Starts joining Wi-Fi and SNTP; never blocks. Without include/secrets.h it
// only sets the time zone.
void netBegin();

// Logs Wi-Fi joins/drops and the moment the clock is first set. Call from
// loop(); cheap.
void netPoll();

// True when include/secrets.h was present at build time.
bool wifiConfigured();

// For the header icon: joined right now, and signal strength in dBm (0 when
// not joined).
bool wifiConnected();
int wifiRssi();

// True once SNTP has set the clock.
bool clockValid();

// Current time in epoch seconds, or 0 while the clock is not valid.
time_t clockNow();

// "2:32 PM" / "14:32" (per kUse24HourClock); "--:--" for t == 0.
void formatClock(char* out, size_t size, time_t t);

// For the details screen.
void formatWifiStatus(char* out, size_t size);  // "HomeNet -58 dBm", "connecting"...
void formatIp(char* out, size_t size);          // "192.168.1.23" or "--"
void formatDateTime(char* out, size_t size);    // "Oct 12 2:32:05 PM" or "not synced"
