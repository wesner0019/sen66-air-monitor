#include <Arduino.h>
#include <LittleFS.h>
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
  uint32_t next = 0;  // slot for the next completed bucket, i.e. the oldest
  float sum[kMetricCount] = {};
  uint16_t count[kMetricCount] = {};  // <= 360 samples per 6 min bucket
  uint32_t bucketStartMs = 0;
};

Ring rings[kRangeCount];
uint32_t version = 0;
uint32_t savedVersion = 0;
uint32_t lastSaveMs = 0;
bool mounted = false;
const char* status = "new";

// The saved file is FileHeader, SaveStamp, then the raw `rings` array. Any
// change to Ring's layout or the bucket sizes changes the header, and a
// mismatched file is discarded rather than misread.
constexpr const char* kPath = "/history.bin";
constexpr const char* kTmpPath = "/history.tmp";
constexpr uint32_t kMagic = 0x48514153;  // "SAQH"
constexpr uint16_t kFormat = 3;  // 2: adds SaveStamp; 3: + temperature, humidity

struct FileHeader {
  uint32_t magic;
  uint16_t format;
  uint16_t ringBytes;
  uint32_t bucketMs[kRangeCount];
};

// When the save happened, so the next boot can work out how long the board
// was off and leave a gap of the right length.
struct SaveStamp {
  uint32_t epoch;                     // wall clock at save; 0 = not set
  uint32_t bucketAgeMs[kRangeCount];  // how far into its bucket each ring was
};

// Restored data waits here until the clock is known (historyResume).
bool pending = false;
SaveStamp loadedStamp = {};

FileHeader expectedHeader() {
  FileHeader h = {kMagic, kFormat, sizeof(Ring), {}};
  for (size_t i = 0; i < kRangeCount; i++) h.bucketMs[i] = kBucketMs[i];
  return h;
}

bool sameHeader(const FileHeader& a, const FileHeader& b) {
  return memcmp(&a, &b, sizeof a) == 0;
}

// Format 2 (until 2026-10-13): the same ring with only the four air
// metrics. Read and widened so an update keeps the existing history; the
// new temperature/humidity series start empty.
constexpr size_t kV2Metrics = 4;
struct RingV2 {
  float values[kV2Metrics][kStored];
  uint32_t next;
  float sum[kV2Metrics];
  uint16_t count[kV2Metrics];
  uint32_t bucketStartMs;
};

bool isV2Header(const FileHeader& h) {
  FileHeader v2 = expectedHeader();
  v2.format = 2;
  v2.ringBytes = sizeof(RingV2);
  return sameHeader(h, v2);
}

// Reads format-2 rings from `f` into `rings`; false on a short read.
bool readV2Rings(File& f) {
  static RingV2 old;  // ~3.9 KB, kept off the 8 KB loop stack
  for (Ring& ring : rings) {
    if (f.read(reinterpret_cast<uint8_t*>(&old), sizeof old) != sizeof old) {
      return false;
    }
    for (size_t m = 0; m < kMetricCount; m++) {
      for (size_t i = 0; i < kStored; i++) {
        ring.values[m][i] = m < kV2Metrics ? old.values[m][i] : NAN;
      }
      ring.sum[m] = m < kV2Metrics ? old.sum[m] : 0;
      ring.count[m] = m < kV2Metrics ? old.count[m] : 0;
    }
    ring.next = old.next;
    ring.bucketStartMs = old.bucketStartMs;
  }
  return true;
}

float valueOf(const AirReading& r, size_t metric) {
  switch (static_cast<Metric>(metric)) {
    case Metric::Co2: return r.co2;
    case Metric::Pm25: return r.pm25;
    case Metric::Voc: return r.voc;
    case Metric::Nox: return r.nox;
    case Metric::Temp: return r.tempC;
    case Metric::Rh: return r.rh;
  }
  return NAN;
}

float average(const Ring& ring, size_t metric) {
  return ring.count[metric] ? ring.sum[metric] / ring.count[metric] : NAN;
}

bool hasSamples(const Ring& ring) {
  for (uint16_t c : ring.count) {
    if (c) return true;
  }
  return false;
}

void closeBucket(Ring& ring) {
  for (size_t m = 0; m < kMetricCount; m++) {
    ring.values[m][ring.next] = average(ring, m);
    ring.sum[m] = 0;
    ring.count[m] = 0;
  }
  ring.next = (ring.next + 1) % kStored;
}

bool mount() {
  if (!mounted) {
    // formatOnFail: the first boot finds a blank partition and formats it.
    mounted = LittleFS.begin(true);
    if (!mounted) {
      Serial.println("[history] LittleFS mount failed");
      status = "flash error";
    }
  }
  return mounted;
}

template <typename T>
bool readInto(File& f, T& dst) {
  return f.read(reinterpret_cast<uint8_t*>(&dst), sizeof dst) == sizeof dst;
}

template <typename T>
bool writeFrom(File& f, const T& src) {
  return f.write(reinterpret_cast<const uint8_t*>(&src), sizeof src) ==
         sizeof src;
}

// Time unknown: one empty bucket marks the restart, off time counts as zero.
void resumeWithoutClock(Ring& ring, uint32_t nowMs) {
  if (hasSamples(ring)) closeBucket(ring);  // keep the partial bucket
  closeBucket(ring);                        // the restart gap
  ring.bucketStartMs = nowMs;
}

// Time known: every bucket that ended while the board was off becomes a gap,
// and the new in-progress bucket stays on the old bucket grid.
void resumeWithClock(Ring& ring, uint32_t bucketMs, uint32_t ageMs,
                     uint64_t offMs, uint32_t nowMs) {
  const uint64_t sinceStart = ageMs + offMs;  // since the saved bucket began
  uint64_t ended = sinceStart / bucketMs;
  if (ended > 0) {
    closeBucket(ring);  // the saved partial bucket, with its samples
    ended--;
  }
  for (uint64_t n = 0; n < ended && n < kStored; n++) closeBucket(ring);
  // Unsigned wrap is fine: historyTick() only ever looks at nowMs - start.
  ring.bucketStartMs = nowMs - static_cast<uint32_t>(sinceStart % bucketMs);
}

}  // namespace

void historyBegin(uint32_t nowMs) {
  // Field by field: a `Ring{}` temporary would put ~3.8 KB on the 8 KB loop
  // stack, and this also runs from a touch event (Clear).
  for (Ring& ring : rings) {
    for (size_t m = 0; m < kMetricCount; m++) {
      for (float& v : ring.values[m]) v = NAN;
      ring.sum[m] = 0;
      ring.count[m] = 0;
    }
    ring.next = 0;
    ring.bucketStartMs = nowMs;
  }
  pending = false;
  version++;
}

bool historyLoad(uint32_t nowMs) {
  if (!mount()) return false;
  File f = LittleFS.open(kPath, "r");
  if (!f) {
    Serial.println("[history] no saved history");
    status = "new";
    return false;
  }

  FileHeader header;
  bool ok = readInto(f, header);
  if (ok && sameHeader(header, expectedHeader())) {
    ok = readInto(f, loadedStamp) && readInto(f, rings);
  } else if (ok && isV2Header(header)) {
    ok = readInto(f, loadedStamp) && readV2Rings(f);
    if (ok) Serial.println("[history] converted saved history from format 2");
  } else {
    ok = false;
  }
  f.close();
  for (const Ring& ring : rings) ok = ok && ring.next < kStored;
  if (!ok) {
    Serial.println("[history] saved history unreadable or old format; starting empty");
    historyBegin(nowMs);
    status = "new (bad file)";
    return false;
  }

  // Shown on the charts right away, but not extended until historyResume().
  pending = true;
  version++;
  savedVersion = version;
  status = "restoring";
  Serial.println("[history] loaded; waiting for the clock");
  return true;
}

bool historyPending() { return pending; }

void historyResume(uint32_t nowMs, time_t epochNow) {
  if (!pending) return;
  pending = false;

  // A "now" a little before the save happens when the clock is the one kept
  // across a reset (it runs slow until SNTP corrects it); that means the
  // board was barely off, so count it as zero rather than unknown.
  constexpr uint32_t kBehindToleranceS = 600;
  const uint32_t now32 = static_cast<uint32_t>(epochNow);
  const bool timed = loadedStamp.epoch != 0 && epochNow != 0 &&
                     now32 + kBehindToleranceS >= loadedStamp.epoch;
  const uint64_t offMs =
      timed && now32 > loadedStamp.epoch
          ? static_cast<uint64_t>(now32 - loadedStamp.epoch) * 1000
          : 0;
  for (size_t i = 0; i < kRangeCount; i++) {
    if (timed) {
      resumeWithClock(rings[i], kBucketMs[i], loadedStamp.bucketAgeMs[i],
                      offMs, nowMs);
    } else {
      resumeWithoutClock(rings[i], nowMs);
    }
  }
  version++;
  if (timed) {
    status = "restored";
    Serial.printf("[history] restored; board was off ~%lu s\n",
                  static_cast<unsigned long>(offMs / 1000));
  } else {
    status = "restored (no clock)";
    Serial.println("[history] restored without a clock; off time unknown");
  }
}

bool historySave(uint32_t nowMs, time_t epochNow) {
  if (pending || version == savedVersion || !mount()) return false;
  const uint32_t started = millis();

  SaveStamp stamp = {static_cast<uint32_t>(epochNow), {}};
  for (size_t i = 0; i < kRangeCount; i++) {
    stamp.bucketAgeMs[i] = nowMs - rings[i].bucketStartMs;
  }

  // Write a temp file and rename it over the old one, so a power cut
  // mid-write leaves the previous save intact.
  File f = LittleFS.open(kTmpPath, "w");
  if (!f) {
    Serial.println("[history] save failed: open");
    return false;
  }
  bool ok = writeFrom(f, expectedHeader()) && writeFrom(f, stamp) &&
            writeFrom(f, rings);
  f.close();
  if (ok && !LittleFS.rename(kTmpPath, kPath)) {
    // Fallback in case the VFS refuses to replace an existing file.
    LittleFS.remove(kPath);
    ok = LittleFS.rename(kTmpPath, kPath);
  }
  if (!ok) {
    Serial.println("[history] save failed: write");
    return false;
  }
  savedVersion = version;
  lastSaveMs = millis();
  Serial.printf("[history] saved in %lu ms (this boot: %s, clock %s)\n",
                static_cast<unsigned long>(millis() - started), status,
                epochNow ? "set" : "unset");
  return true;
}

void historyClear(uint32_t nowMs) {
  historyBegin(nowMs);
  if (mount()) LittleFS.remove(kPath);
  savedVersion = version;
  lastSaveMs = 0;
  status = "cleared";
  Serial.println("[history] cleared");
}

void historyAdd(const AirReading& r) {
  if (pending) return;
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
  if (pending) return;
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

const char* historyStatus() { return status; }

uint32_t historyLastSaveMs() { return lastSaveMs; }

uint32_t historyBucketSeconds(TrendRange range) {
  return kBucketMs[static_cast<size_t>(range)] / 1000;
}
