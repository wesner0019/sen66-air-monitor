#include <Arduino.h>
#include <Wire.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

#include "ds3231.h"

#include "civil.h"
#include "net_time.h"

namespace {

constexpr uint8_t kAddr = 0x68;  // fixed
// Seconds, minutes, hours, weekday, date, month, year: BCD, one byte each.
constexpr uint8_t kRegTime = 0x00;
constexpr uint8_t kRegStatus = 0x0F;
// OSF: the oscillator stopped at some point since the flag was cleared (first
// power-up, or a power cut with no or a flat coin cell), so the time is
// wrong. Writing the time clears it.
constexpr uint8_t kStatusOsf = 0x80;
// The 32K pin's square wave, on at power-up. The module pulls that pin up to
// VCC, so it wastes ~0.35 mA; turned off.
constexpr uint8_t kStatusEn32k = 0x08;
constexpr uint8_t kHours12 = 0x40;  // hours register in 12-hour mode
constexpr uint8_t kHoursPm = 0x20;

constexpr uint32_t kProbeMs = 30000;
// The RTC counts whole seconds and restarts that count when the seconds
// register is written (the rest must follow within 1 s: one 7-byte write),
// so after an SNTP sync it is written in the first 50 ms of a second
// (checked every loop pass), or anyway after 3 s.
constexpr suseconds_t kWriteWindowUs = 50000;
constexpr uint32_t kWriteWaitMs = 3000;
// Drift at an SNTP sync is logged from this size up (and always at the first
// sync of a boot); whole seconds, so 1 s is rounding.
constexpr long kDriftLogS = 2;

bool found = false;
uint32_t lastProbe = 0;
uint32_t syncsWritten = 0;  // clockSntpSyncs() when the RTC was last written
bool waiting = false;       // an SNTP sync is waiting for a second boundary
uint32_t waitingSince = 0;
bool loggedDrift = false;

bool readRegs(uint8_t reg, uint8_t* buf, size_t len) {
  Wire.beginTransmission(kAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint16_t>(kAddr), len) != len) return false;
  for (size_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

bool writeRegs(uint8_t reg, const uint8_t* buf, size_t len) {
  Wire.beginTransmission(kAddr);
  Wire.write(reg);
  Wire.write(buf, len);
  return Wire.endTransmission() == 0;
}

int fromBcd(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }

uint8_t toBcd(int v) { return static_cast<uint8_t>((v / 10) << 4 | v % 10); }

// The RTC's time in epoch seconds; false on an I2C error, OSF, or registers
// that do not hold a date.
bool readTime(time_t& out) {
  uint8_t status;
  uint8_t r[7];
  if (!readRegs(kRegStatus, &status, 1) || (status & kStatusOsf)) return false;
  if (!readRegs(kRegTime, r, sizeof r)) return false;
  const int sec = fromBcd(r[0] & 0x7F);
  const int min = fromBcd(r[1] & 0x7F);
  const int hour = (r[2] & kHours12)
                       ? fromBcd(r[2] & 0x1F) % 12 + ((r[2] & kHoursPm) ? 12 : 0)
                       : fromBcd(r[2] & 0x3F);
  const int day = fromBcd(r[4] & 0x3F);
  const int month = fromBcd(r[5] & 0x1F);  // bit 7 is the century; 2000-2099 only
  const int year = 2000 + fromBcd(r[6]);
  if (sec > 59 || min > 59 || hour > 23 || day < 1 || day > 31 || month < 1 ||
      month > 12) {
    return false;
  }
  out = static_cast<time_t>(daysFromCivil(year, month, day) * 86400 + hour * 3600 +
                            min * 60 + sec);
  return true;
}

// Sets the RTC (24-hour mode, UTC), clears OSF and the alarm flags, keeps
// the 32K pin off.
bool writeTime(time_t t) {
  tm u;
  gmtime_r(&t, &u);
  const uint8_t r[7] = {toBcd(u.tm_sec),  toBcd(u.tm_min),        toBcd(u.tm_hour),
                        static_cast<uint8_t>(u.tm_wday + 1),      toBcd(u.tm_mday),
                        toBcd(u.tm_mon + 1), toBcd(u.tm_year - 100)};
  const uint8_t status = 0;
  return writeRegs(kRegTime, r, sizeof r) && writeRegs(kRegStatus, &status, 1);
}

void logTime(const char* what, time_t t) {
  tm u;
  gmtime_r(&t, &u);
  char text[24];
  strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S", &u);
  Serial.printf("[rtc] %s %s UTC\n", what, text);
}

void probe() {
  lastProbe = millis();
  // Address-only probe first, as for the INA228: a register read of an
  // absent device makes the core log an I2C error every 30 s.
  Wire.beginTransmission(kAddr);
  if (Wire.endTransmission() != 0) return;
  uint8_t status;
  if (!readRegs(kRegStatus, &status, 1)) return;
  found = true;
  if (status & kStatusEn32k) {
    const uint8_t off = status & kStatusOsf;  // OSF as read: only writing the time clears it
    writeRegs(kRegStatus, &off, 1);
  }
  time_t t;
  if (status & kStatusOsf) {
    Serial.println("[rtc] DS3231 found, but it lost the time (no coin cell, or a flat "
                   "one); waiting for SNTP");
  } else if (!readTime(t)) {
    Serial.println("[rtc] DS3231 found, but it holds no valid date; waiting for SNTP");
  } else if (clockSntpSyncs() > 0) {
    logTime("DS3231 found; SNTP already set the clock. RTC reads", t);
  } else if (clockSetFromRtc({t, 500000})) {  // whole seconds: aim mid-second
    logTime("DS3231 found; clock set to", t);
  } else {
    logTime("DS3231 found, but its time is too early to be real; waiting for SNTP:", t);
  }
}

}  // namespace

void ds3231Begin() {
  probe();
  if (!found) {
    Serial.println("[rtc] no DS3231 at 0x68: after a power cut the clock waits for SNTP");
  }
}

void ds3231Poll() {
  const uint32_t now = millis();
  if (!found) {
    if (now - lastProbe >= kProbeMs) probe();
    return;
  }
  const uint32_t syncs = clockSntpSyncs();
  if (syncs == syncsWritten) return;
  if (!waiting) {
    waiting = true;
    waitingSince = now;
  }
  timeval tv;
  gettimeofday(&tv, nullptr);
  if (tv.tv_usec > kWriteWindowUs && now - waitingSince < kWriteWaitMs) return;

  time_t was;
  const bool hadTime = readTime(was);
  if (!writeTime(tv.tv_sec)) {
    Serial.println("[rtc] DS3231 stopped answering");
    found = false;
    waiting = false;
    return;
  }
  syncsWritten = syncs;
  waiting = false;
  if (!hadTime) {
    logTime("set from SNTP (it had no valid time):", tv.tv_sec);
  } else {
    const long off = static_cast<long>(was - tv.tv_sec);
    if (!loggedDrift || labs(off) >= kDriftLogS) {
      Serial.printf("[rtc] set from SNTP; it was %+ld s off\n", off);
    }
  }
  loggedDrift = true;
}

bool ds3231Found() { return found; }
