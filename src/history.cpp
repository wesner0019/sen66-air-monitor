#include <math.h>

#include "history.h"

namespace {

// Completed buckets per ring; the in-progress bucket is the last point.
constexpr size_t kStored = kTrendPoints - 1;

constexpr uint32_t kBucketMs[kRangeCount] = {
    3600UL * 1000 / kTrendPoints,   // 1 h  -> 15 s
    86400UL * 1000 / kTrendPoints,  // 24 h -> 6 min
};

struct Ring {
  float values[kMetricCount][kStored];
  size_t next = 0;  // slot for the next completed bucket, i.e. the oldest
  float sum[kMetricCount] = {};
  uint16_t count[kMetricCount] = {};  // <= 360 samples per 6 min bucket
  uint32_t bucketStartMs = 0;
};

Ring rings[kRangeCount];
uint32_t version = 0;

float valueOf(const AirReading& r, size_t metric) {
  switch (static_cast<Metric>(metric)) {
    case Metric::Co2: return r.co2;
    case Metric::Pm25: return r.pm25;
    case Metric::Voc: return r.voc;
    case Metric::Nox: return r.nox;
  }
  return NAN;
}

float average(const Ring& ring, size_t metric) {
  return ring.count[metric] ? ring.sum[metric] / ring.count[metric] : NAN;
}

void closeBucket(Ring& ring) {
  for (size_t m = 0; m < kMetricCount; m++) {
    ring.values[m][ring.next] = average(ring, m);
    ring.sum[m] = 0;
    ring.count[m] = 0;
  }
  ring.next = (ring.next + 1) % kStored;
}

}  // namespace

void historyBegin(uint32_t nowMs) {
  for (Ring& ring : rings) {
    for (auto& series : ring.values) {
      for (float& v : series) v = NAN;
    }
    ring.bucketStartMs = nowMs;
  }
}

void historyAdd(const AirReading& r) {
  for (Ring& ring : rings) {
    for (size_t m = 0; m < kMetricCount; m++) {
      const float v = valueOf(r, m);
      if (isnan(v)) continue;
      ring.sum[m] += v;
      ring.count[m]++;
    }
  }
  version++;
}

void historyTick(uint32_t nowMs) {
  for (size_t i = 0; i < kRangeCount; i++) {
    Ring& ring = rings[i];
    // Bounded catch-up: past a whole window of stall, every bucket is a gap
    // anyway, so restart the clock instead of looping on.
    for (size_t n = 0;
         n < kTrendPoints && nowMs - ring.bucketStartMs >= kBucketMs[i]; n++) {
      closeBucket(ring);
      ring.bucketStartMs += kBucketMs[i];
      version++;
    }
    if (nowMs - ring.bucketStartMs >= kBucketMs[i]) ring.bucketStartMs = nowMs;
  }
}

void historyCopy(Metric metric, TrendRange range, float out[kTrendPoints]) {
  const Ring& ring = rings[static_cast<size_t>(range)];
  const size_t m = static_cast<size_t>(metric);
  for (size_t i = 0; i < kStored; i++) {
    out[i] = ring.values[m][(ring.next + i) % kStored];
  }
  out[kStored] = average(ring, m);
}

uint32_t historyVersion() { return version; }
