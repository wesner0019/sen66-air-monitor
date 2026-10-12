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

// The saved file is the header followed by the raw `rings` array. Any change
// to Ring's layout or the bucket sizes changes the header, and a mismatched
// file is discarded rather than misread.
constexpr const char* kPath = "/history.bin";
constexpr const char* kTmpPath = "/history.tmp";
constexpr uint32_t kMagic = 0x48514153;  // "SAQH"
constexpr uint16_t kFormat = 1;

struct FileHeader {
  uint32_t magic;
  uint16_t format;
  uint16_t ringBytes;
  uint32_t bucketMs[kRangeCount];
};

FileHeader expectedHeader() {
  FileHeader h = {kMagic, kFormat, sizeof(Ring), {}};
  for (size_t i = 0; i < kRangeCount; i++) h.bucketMs[i] = kBucketMs[i];
  return h;
}

bool sameHeader(const FileHeader& a, const FileHeader& b) {
  return memcmp(&a, &b, sizeof a) == 0;
}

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
  const FileHeader expected = expectedHeader();
  bool ok = f.read(reinterpret_cast<uint8_t*>(&header), sizeof header) ==
                sizeof header &&
            sameHeader(header, expected) &&
            f.read(reinterpret_cast<uint8_t*>(rings), sizeof rings) ==
                sizeof rings;
  f.close();
  for (const Ring& ring : rings) ok = ok && ring.next < kStored;
  if (!ok) {
    Serial.println("[history] saved history unreadable or old format; starting empty");
    historyBegin(nowMs);
    status = "new (bad file)";
    return false;
  }

  for (Ring& ring : rings) {
    if (hasSamples(ring)) closeBucket(ring);  // keep the partial bucket
    closeBucket(ring);                        // the restart gap
    ring.bucketStartMs = nowMs;
  }
  version++;
  savedVersion = version;
  status = "restored";
  Serial.println("[history] restored");
  return true;
}

bool historySave() {
  if (version == savedVersion || !mount()) return false;
  const uint32_t started = millis();

  // Write a temp file and rename it over the old one, so a power cut
  // mid-write leaves the previous save intact.
  File f = LittleFS.open(kTmpPath, "w");
  if (!f) {
    Serial.println("[history] save failed: open");
    return false;
  }
  const FileHeader header = expectedHeader();
  bool ok = f.write(reinterpret_cast<const uint8_t*>(&header), sizeof header) ==
                sizeof header &&
            f.write(reinterpret_cast<const uint8_t*>(rings), sizeof rings) ==
                sizeof rings;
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
  Serial.printf("[history] saved %u bytes in %lu ms (this boot: %s)\n",
                static_cast<unsigned>(sizeof header + sizeof rings),
                static_cast<unsigned long>(millis() - started), status);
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

const char* historyStatus() { return status; }

uint32_t historyLastSaveMs() { return lastSaveMs; }
