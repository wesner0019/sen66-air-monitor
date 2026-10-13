#pragma once

// Long-term log on LittleFS (the same partition as history.bin), separate
// from the 1 h / 24 h rings in history.cpp:
//
//  - 5-minute averages of all nine SEN66 outputs, one file per UTC month
//    (/log/m202610.bin, 20-byte records). The oldest months are deleted to
//    stay within the space budget: ~14 months of 5-minute detail.
//  - Hourly averages, one file per UTC year (/log/h2026.bin, 22-byte
//    records), 3 years kept. These feed the 30-day and 1-year views.
//
// Records are only written while the wall clock is valid. Owned by loop():
// no locking. A power cut loses at most the current 5 minutes.

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "sensor.h"

enum class LogField : uint8_t { Pm1, Pm25, Pm4, Pm10, Co2, Voc, Nox, TempC, Rh };
constexpr size_t kLogFields = 9;

// Call after LittleFS is mounted (i.e. after historyLoad()).
void longLogBegin();

// Feeds one SEN66 sample into the current 5-minute and hourly windows.
void longLogAdd(const AirReading& r);

// Closes windows whose time is up and appends their averages. now = epoch
// seconds, 0 while the clock is not set (then nothing happens).
void longLogTick(time_t now);

// Averages the log over [from, from + buckets * bucketSeconds) into
// out[field * buckets + bucket] (NAN where there is no data). Reads the
// hourly files when bucketSeconds >= 3600, else the 5-minute files.
void longLogSeries(time_t from, uint32_t bucketSeconds, size_t buckets,
                   float* out);

// Changes whenever a record is written; lets charts skip recomputing.
uint32_t longLogVersion();

// Months that have 5-minute data, oldest first.
struct LogMonth {
  uint16_t year;
  uint8_t month;
  uint32_t records;
};
size_t longLogMonths(LogMonth* out, size_t max);

// Writes one month of 5-minute records as CSV text through `emit`, in
// chunks. False if there is no such month.
bool longLogCsv(uint16_t year, uint8_t month,
                void (*emit)(const char* text, size_t len, void* ctx),
                void* ctx);

// "since Oct 13, 2026 (4 days)", or why nothing is logged yet.
void longLogStatus(char* out, size_t size);
