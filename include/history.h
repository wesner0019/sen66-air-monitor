#pragma once

// Rolling history for the trend charts: per metric, one ring of bucket
// averages per time range. Fed and read only from loop() (the UI thread),
// so there is no locking. RAM only: history starts empty after a reboot.

#include <stddef.h>
#include <stdint.h>

#include "sensor.h"

enum class Metric : uint8_t { Co2, Pm25, Voc, Nox };
constexpr size_t kMetricCount = 4;

enum class TrendRange : uint8_t { Hour, Day };
constexpr size_t kRangeCount = 2;

// Points per chart in both ranges: 1 h at 15 s per point, 24 h at 6 min.
constexpr size_t kTrendPoints = 240;

void historyBegin(uint32_t nowMs);

// Adds one SEN66 sample to the in-progress bucket of every range. NAN
// fields are skipped, so a bucket's average only covers real readings.
void historyAdd(const AirReading& r);

// Closes every bucket whose time is up. A bucket with no samples (sensor
// down) becomes a gap. Call every loop.
void historyTick(uint32_t nowMs);

// kTrendPoints values, oldest -> newest, NAN where there is no data. The
// newest point is the in-progress bucket, so the right edge is "now".
void historyCopy(Metric metric, TrendRange range, float out[kTrendPoints]);

// Changes whenever history does; lets the chart skip redundant redraws.
uint32_t historyVersion();
