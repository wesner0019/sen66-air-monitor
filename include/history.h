#pragma once

// Rolling history for the trend charts: per metric, one ring of bucket
// averages per time range. Fed and read only from loop() (the UI thread),
// so there is no locking. Persisted to LittleFS (the "spiffs" partition) so
// it survives reboots and firmware updates.

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "sensor.h"

// Air-quality metrics first (their color-band limits are
// Settings::limits[metric]), then comfort. This is also the order of the
// saved history file (format 4) and of the dashboard grid. Temperature is
// stored in degC, humidity in %RH.
enum class Metric : uint8_t { Co2, Pm1, Pm25, Pm4, Pm10, Voc, Nox, Temp, Rh };
constexpr size_t kMetricCount = 9;
constexpr size_t kAirMetricCount = 7;  // Co2..Nox

// One metric of a sample (NAN when the sensor had none).
inline float metricValue(const AirReading& r, Metric metric) {
  switch (metric) {
    case Metric::Co2: return r.co2;
    case Metric::Pm1: return r.pm1;
    case Metric::Pm25: return r.pm25;
    case Metric::Pm4: return r.pm4;
    case Metric::Pm10: return r.pm10;
    case Metric::Voc: return r.voc;
    case Metric::Nox: return r.nox;
    case Metric::Temp: return r.tempC;
    case Metric::Rh: return r.rh;
  }
  return NAN;
}

enum class TrendRange : uint8_t { Hour, Day };
constexpr size_t kRangeCount = 2;

// Points per chart in both ranges: 1 h at 15 s per point, 24 h at 6 min.
constexpr size_t kTrendPoints = 240;

// Empties history (RAM only) and starts the bucket clocks at nowMs.
void historyBegin(uint32_t nowMs);

// Mounts the filesystem and reads the saved history, if any. Restored data
// shows on the charts at once, but history is paused (historyPending()) until
// historyResume() joins it to the present: the board has no battery-backed
// clock, so how long it was off is only known once SNTP sets the time.
bool historyLoad(uint32_t nowMs);
bool historyPending();

// Joins restored history to the present. With epochNow (and a save that
// recorded the time too), every bucket that passed while the board was off
// becomes a gap, so the time axis stays true. With epochNow == 0 the off time
// is unknown and counts as one empty bucket.
void historyResume(uint32_t nowMs, time_t epochNow);

// Writes history to flash if it changed since the last save, stamped with
// epochNow (0 if the clock is not set). Blocks the caller for the duration
// of the flash write (logged). Skipped while a restore is pending.
bool historySave(uint32_t nowMs, time_t epochNow);

// Empties history and deletes the saved copy.
void historyClear(uint32_t nowMs);

// For the details screen: how this boot's history started ("restoring",
// "restored", "restored (no clock)", "new", "new (bad file)", "cleared",
// "flash error") and millis() of the last successful save (0 = none).
const char* historyStatus();
uint32_t historyLastSaveMs();

// Adds one SEN66 sample to the in-progress bucket of every range. NAN
// fields are skipped, so a bucket's average only covers real readings.
void historyAdd(const AirReading& r);

// Closes every bucket whose time is up. A bucket with no samples (sensor
// down) becomes a gap. Call every loop.
void historyTick(uint32_t nowMs);

// kTrendPoints values, oldest -> newest, NAN where there is no data. The
// newest point is the in-progress bucket, so the right edge is "now".
void historyCopy(Metric metric, TrendRange range, float out[kTrendPoints]);

// Seconds per point: 15 for the hour range, 360 for the day range.
uint32_t historyBucketSeconds(TrendRange range);

// Changes whenever history does; lets the chart skip redundant redraws.
uint32_t historyVersion();
