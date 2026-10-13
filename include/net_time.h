#pragma once

// Wi-Fi station plus a setup hotspot, mDNS, and the wall clock set by SNTP.
//
// Credentials live in NVS (settings.cpp), set from the web page; a
// include/secrets.h, if present, only seeds them on first boot. When no
// network is saved, or the saved one has been unreachable for 90 s, the
// board opens an open hotspot "SEN66-Setup" whose DNS sends every name to
// the setup page (phones pop it up). It closes 30 s after the station is
// back. The board has no battery-backed RTC, so after a power cut the clock
// is unknown until SNTP answers.

#include <stddef.h>
#include <stdint.h>
#include <time.h>

// Starts joining the saved network (or the hotspot if none); never blocks.
void netBegin();

// Hotspot fallback, credential changes, SNTP start, logging. Call from
// loop(); cheap.
void netPoll();

// Re-applies the time zone from settings (after a change).
void netApplyTimeZone();

// Saves new credentials and rejoins ~1.5 s later, so a web reply can still
// go out over the current link.
void netSetWifi(const char* ssid, const char* password);

bool wifiConfigured();           // a network is saved
bool wifiConnected();            // joined right now
int wifiRssi();                  // dBm, 0 when not joined
bool wifiSetupActive();          // setup hotspot is up
const char* wifiSetupSsid();

// True when the clock holds a plausible time: set by SNTP this boot, or kept
// across a reset (then possibly a minute or more off until SNTP runs).
bool clockValid();

// True once SNTP has set the clock this boot (accurate).
bool clockSynced();

// Current time in epoch seconds, or 0 while the clock is not valid.
time_t clockNow();

// "2:32 PM" / "14:32" (per settings); "--:--" for t == 0.
void formatClock(char* out, size_t size, time_t t);

// "Oct 13" (local date); "--" for t == 0.
void formatDate(char* out, size_t size, time_t t);

// For the details screen.
void formatWifiStatus(char* out, size_t size);  // "HomeNet -58 dBm", "setup: join ..."
void formatIp(char* out, size_t size);          // station IP, hotspot IP, or "--"
void formatDateTime(char* out, size_t size);    // "Oct 12 2:32:05 PM" or "not synced"
