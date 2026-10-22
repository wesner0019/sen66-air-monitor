#pragma once

// Wi-Fi station plus a setup hotspot, mDNS, and the wall clock set by SNTP.
//
// Credentials live in NVS (settings.cpp), set from the web page; a
// include/secrets.h, if present, only seeds them on first boot. When no
// network is saved, or the saved one has been unreachable for 90 s, the
// board opens an open hotspot "SEN66-Setup" whose DNS sends every name to
// the setup page (phones pop it up). It closes 30 s after the station is
// back. The board has no battery-backed RTC of its own: after a power cut the
// clock is unknown until SNTP answers, unless a DS3231 module (ds3231.cpp)
// sets it at boot.

#include <stddef.h>
#include <stdint.h>
#include <sys/time.h>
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

// The device's "Wi-Fi setup" button: opens the hotspot even while joined,
// for 10 minutes or until a newly saved network has been joined for 30 s.
void netStartSetup();
void netStopSetup();

// Networks from the last scan, strongest first, one entry per name. The
// hotspot scans as it opens, before a phone can join: a scan takes the
// radio off the hotspot's channel for a few seconds.
struct WifiNetwork {
  char ssid[33];
  int8_t rssi;
  bool secure;
};
size_t wifiNetworks(const WifiNetwork** list);
bool wifiScanning();  // a scan is running or about to start
void netRescan();

// How a setup-hotspot session is going, for the device's setup screen and
// the setup page.
enum class SetupStep : uint8_t {
  Off,              // no hotspot
  WaitingForPhone,  // hotspot up, nobody on it
  PhoneJoined,      // a phone is on it; no network saved yet this session
  Joining,          // a network was just saved; trying it
  Joined,           // joined it; the hotspot closes shortly
  WrongPassword,    // the network refused the password (most likely)
  NotFound,         // no network of that name in range (2.4 GHz only)
  Failed,           // any other refusal
  Done,             // hotspot closed after joining
};
struct SetupStatus {
  SetupStep step;
  int phones;            // devices on the hotspot
  uint32_t secondsLeft;  // until the hotspot closes; 0 = until Wi-Fi works
  char ssid[33];         // the saved network
};
SetupStatus setupStatus();

// True when the clock holds a plausible time: set by SNTP this boot, or kept
// across a reset (then possibly a minute or more off until SNTP runs).
bool clockValid();

// True once the clock is accurate this boot: SNTP has set it, or the DS3231
// did at boot.
bool clockSynced();

// Sets the clock from the DS3231 at boot; false (and nothing set) once SNTP
// has synced, or for a time before 2026.
bool clockSetFromRtc(const timeval& tv);

// SNTP syncs this boot (about one an hour while online); the DS3231 is
// rewritten after each.
uint32_t clockSntpSyncs();

// Where this boot's time came from: "sntp", "rtc" (DS3231, until SNTP
// answers), "kept" (across a reset; can be a minute or more off), "none".
const char* clockSource();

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
