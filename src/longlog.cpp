#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <math.h>

#include "longlog.h"

namespace {

constexpr uint32_t kFiveMinS = 300;
constexpr uint32_t kHourS = 3600;
constexpr int16_t kNoData = INT16_MIN;
constexpr const char* kDir = "/log";
constexpr int kHourlyYearsKept = 3;

// Stored value = round(value * scale), as int16. PM in 0.1 ug/m3, CO2 in
// ppm (clamped at 32767), VOC/NOx index in 0.1, temperature in 0.01 degC,
// humidity in 0.01 %RH.
constexpr float kScale[kLogFields] = {10, 10, 10, 10, 1, 10, 10, 100, 100};
const char* const kCsvHeader =
    "time_local,epoch,pm1_ugm3,pm2_5_ugm3,pm4_ugm3,pm10_ugm3,co2_ppm,"
    "voc_index,nox_index,temp_c,rh_pct\n";
constexpr int kCsvDecimals[kLogFields] = {1, 1, 1, 1, 0, 0, 0, 2, 2};

// 5-minute record: slot = minutes-since-month-start / 5 (UTC month).
struct __attribute__((packed)) MonthRecord {
  uint16_t slot;
  int16_t v[kLogFields];
};
// Hourly record: absolute time, since a file spans a whole year.
struct __attribute__((packed)) HourRecord {
  uint32_t epoch;
  int16_t v[kLogFields];
};
static_assert(sizeof(MonthRecord) == 20, "file format");
static_assert(sizeof(HourRecord) == 22, "file format");

// Space kept free of 5-minute files: hourly files for 3 years, history.bin
// and its temp copy, and ~10% for LittleFS's copy-on-write.
constexpr size_t kHourlyReserve = 3 * 8784 * sizeof(HourRecord) + 8 * 4096;
constexpr size_t kOtherReserve = 64 * 1024;

struct Window {
  time_t start = 0;
  double sum[kLogFields] = {};
  uint16_t count[kLogFields] = {};
};

Window five;
Window hour;
bool ready = false;
uint32_t version = 0;
size_t monthlyBudget = 0;
time_t firstRecord = 0;  // oldest 5-minute record on flash, 0 = none

// Days since 1970-01-01 for a civil date (H. Hinnant's algorithm).
int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

time_t monthStart(int year, int month) {
  return static_cast<time_t>(daysFromCivil(year, month, 1) * 86400);
}

void yearMonth(time_t t, int& year, int& month) {
  tm u;
  gmtime_r(&t, &u);
  year = u.tm_year + 1900;
  month = u.tm_mon + 1;
}

void monthPath(char* out, size_t size, int year, int month) {
  snprintf(out, size, "%s/m%04d%02d.bin", kDir, year, month);
}

void hourPath(char* out, size_t size, int year) {
  snprintf(out, size, "%s/h%04d.bin", kDir, year);
}

float fieldValue(const AirReading& r, size_t f) {
  switch (static_cast<LogField>(f)) {
    case LogField::Pm1: return r.pm1;
    case LogField::Pm25: return r.pm25;
    case LogField::Pm4: return r.pm4;
    case LogField::Pm10: return r.pm10;
    case LogField::Co2: return r.co2;
    case LogField::Voc: return r.voc;
    case LogField::Nox: return r.nox;
    case LogField::TempC: return r.tempC;
    case LogField::Rh: return r.rh;
  }
  return NAN;
}

int16_t encode(double value, size_t f) {
  const double scaled = round(value * kScale[f]);
  if (scaled > 32767) return 32767;
  if (scaled < -32767) return -32767;
  return static_cast<int16_t>(scaled);
}

float decode(int16_t raw, size_t f) {
  return raw == kNoData ? NAN : raw / kScale[f];
}

// Window averages; false if the window saw no samples at all.
bool averages(const Window& w, int16_t out[kLogFields]) {
  bool any = false;
  for (size_t f = 0; f < kLogFields; f++) {
    if (w.count[f]) {
      out[f] = encode(w.sum[f] / w.count[f], f);
      any = true;
    } else {
      out[f] = kNoData;
    }
  }
  return any;
}

bool append(const char* path, const void* record, size_t size) {
  File f = LittleFS.open(path, "a");
  if (!f) return false;
  const bool ok = f.write(static_cast<const uint8_t*>(record), size) == size;
  f.close();
  return ok;
}

struct Entry {
  char name[16];
  size_t size;
};

// Lists /log (at most `max` entries).
size_t listDir(Entry* out, size_t max) {
  size_t n = 0;
  File dir = LittleFS.open(kDir);
  if (!dir || !dir.isDirectory()) return 0;
  for (File f = dir.openNextFile(); f && n < max; f = dir.openNextFile()) {
    strlcpy(out[n].name, f.name(), sizeof out[n].name);
    out[n].size = f.size();
    f.close();
    n++;
  }
  return n;
}

// Deletes the oldest 5-minute months beyond the budget and hourly years
// beyond kHourlyYearsKept. Names sort chronologically (mYYYYMM / hYYYY).
void enforceBudget(int currentYear) {
  static Entry entries[64];
  const size_t n = listDir(entries, 64);
  // Insertion sort by name.
  for (size_t i = 1; i < n; i++) {
    for (size_t j = i; j > 0 && strcmp(entries[j - 1].name, entries[j].name) > 0; j--) {
      const Entry tmp = entries[j];
      entries[j] = entries[j - 1];
      entries[j - 1] = tmp;
    }
  }
  size_t monthlyTotal = 0;
  for (size_t i = 0; i < n; i++) {
    if (entries[i].name[0] == 'm') monthlyTotal += entries[i].size;
  }
  char path[32];
  for (size_t i = 0; i < n; i++) {
    const Entry& e = entries[i];
    if (e.name[0] == 'm' && monthlyTotal > monthlyBudget) {
      snprintf(path, sizeof path, "%s/%s", kDir, e.name);
      LittleFS.remove(path);
      monthlyTotal -= e.size;
      Serial.printf("[log] budget: deleted %s\n", e.name);
    } else if (e.name[0] == 'h' && atoi(e.name + 1) <= currentYear - kHourlyYearsKept) {
      snprintf(path, sizeof path, "%s/%s", kDir, e.name);
      LittleFS.remove(path);
      Serial.printf("[log] deleted %s (older than %d years)\n", e.name, kHourlyYearsKept);
    }
  }
}

// Time of the first record in the oldest month file, for the status line.
void findFirstRecord() {
  firstRecord = 0;
  LogMonth months[1];
  if (longLogMonths(months, 1) == 0) return;
  char path[32];
  monthPath(path, sizeof path, months[0].year, months[0].month);
  File f = LittleFS.open(path, "r");
  MonthRecord r;
  if (f && f.read(reinterpret_cast<uint8_t*>(&r), sizeof r) == sizeof r) {
    firstRecord = monthStart(months[0].year, months[0].month) +
                  static_cast<time_t>(r.slot) * kFiveMinS;
  }
}

void writeFive(const Window& w) {
  // Packed records: go through aligned locals rather than member pointers.
  int16_t v[kLogFields];
  if (!averages(w, v)) return;
  MonthRecord r;
  memcpy(r.v, v, sizeof v);
  int year, month;
  yearMonth(w.start, year, month);
  r.slot = static_cast<uint16_t>((w.start - monthStart(year, month)) / kFiveMinS);
  char path[32];
  monthPath(path, sizeof path, year, month);
  const bool newFile = !LittleFS.exists(path);
  if (!append(path, &r, sizeof r)) {
    Serial.printf("[log] write to %s failed\n", path);
    return;
  }
  version++;
  if (firstRecord == 0) firstRecord = w.start;
  if (newFile) {
    Serial.printf("[log] started %s\n", path);
    enforceBudget(year);
  }
}

void writeHour(const Window& w) {
  int16_t v[kLogFields];
  if (!averages(w, v)) return;
  HourRecord r;
  memcpy(r.v, v, sizeof v);
  r.epoch = static_cast<uint32_t>(w.start);
  int year, month;
  yearMonth(w.start, year, month);
  char path[32];
  hourPath(path, sizeof path, year);
  if (append(path, &r, sizeof r)) version++;
}

void accumulate(Window& w, const AirReading& r) {
  for (size_t f = 0; f < kLogFields; f++) {
    const float v = fieldValue(r, f);
    if (isnan(v)) continue;
    w.sum[f] += v;
    w.count[f]++;
  }
}

}  // namespace

void longLogBegin() {
  // LittleFS is normally mounted by history already; begin() is a no-op then.
  if (!LittleFS.begin(true)) {
    Serial.println("[log] LittleFS unavailable; long-term log off");
    return;
  }
  if (!LittleFS.exists(kDir)) LittleFS.mkdir(kDir);
  const size_t total = LittleFS.totalBytes();
  const size_t reserved = kHourlyReserve + kOtherReserve + total / 10;
  monthlyBudget = total > reserved ? total - reserved : 0;
  ready = true;
  findFirstRecord();
  Serial.printf("[log] ready: %u KB for 5-minute data (~%u months)\n",
                static_cast<unsigned>(monthlyBudget / 1024),
                static_cast<unsigned>(monthlyBudget / (31 * 288 * sizeof(MonthRecord))));
}

void longLogAdd(const AirReading& r) {
  if (!ready || five.start == 0) return;
  accumulate(five, r);
  accumulate(hour, r);
}

void longLogTick(time_t now) {
  if (!ready || now == 0) return;
  const time_t fiveStart = now - now % kFiveMinS;
  const time_t hourStart = now - now % kHourS;
  if (five.start == 0) {
    // First valid clock this boot: the current windows start partway.
    five.start = fiveStart;
    hour.start = hourStart;
    int year, month;
    yearMonth(now, year, month);
    enforceBudget(year);
    return;
  }
  if (fiveStart != five.start) {
    writeFive(five);
    five = Window{};
    five.start = fiveStart;
  }
  if (hourStart != hour.start) {
    writeHour(hour);
    hour = Window{};
    hour.start = hourStart;
  }
}

void longLogSeries(time_t from, uint32_t bucketSeconds, size_t buckets,
                   float* out) {
  const size_t cells = kLogFields * buckets;
  for (size_t i = 0; i < cells; i++) out[i] = 0;
  // Counts beside the sums; PSRAM when available (up to ~13 KB).
  uint16_t* counts = static_cast<uint16_t*>(
      heap_caps_calloc(cells, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
  if (!counts) counts = static_cast<uint16_t*>(calloc(cells, sizeof(uint16_t)));
  if (!counts) {
    for (size_t i = 0; i < cells; i++) out[i] = NAN;
    return;
  }
  const time_t to = from + static_cast<time_t>(buckets) * bucketSeconds;
  auto add = [&](time_t t, const int16_t* v) {
    if (t < from || t >= to) return;
    const size_t b = static_cast<size_t>((t - from) / bucketSeconds);
    for (size_t f = 0; f < kLogFields; f++) {
      if (v[f] == kNoData) continue;
      out[f * buckets + b] += decode(v[f], f);
      counts[f * buckets + b]++;
    }
  };

  if (ready && bucketSeconds >= kHourS) {
    int y0, y1, m;
    yearMonth(from, y0, m);
    yearMonth(to - 1, y1, m);
    for (int year = y0; year <= y1; year++) {
      char path[32];
      hourPath(path, sizeof path, year);
      File f = LittleFS.open(path, "r");
      if (!f) continue;
      HourRecord recs[32];
      size_t got;
      while ((got = f.read(reinterpret_cast<uint8_t*>(recs), sizeof recs)) > 0) {
        for (size_t i = 0; i < got / sizeof(HourRecord); i++) {
          int16_t v[kLogFields];
          memcpy(v, recs[i].v, sizeof v);
          add(static_cast<time_t>(recs[i].epoch), v);
        }
      }
      f.close();
    }
  } else if (ready) {
    int year, month;
    yearMonth(from, year, month);
    while (monthStart(year, month) < to) {
      char path[32];
      monthPath(path, sizeof path, year, month);
      File f = LittleFS.open(path, "r");
      if (f) {
        const time_t base = monthStart(year, month);
        MonthRecord recs[32];
        size_t got;
        while ((got = f.read(reinterpret_cast<uint8_t*>(recs), sizeof recs)) > 0) {
          for (size_t i = 0; i < got / sizeof(MonthRecord); i++) {
            int16_t v[kLogFields];
            memcpy(v, recs[i].v, sizeof v);
            add(base + static_cast<time_t>(recs[i].slot) * kFiveMinS, v);
          }
        }
        f.close();
      }
      if (++month > 12) {
        month = 1;
        year++;
      }
    }
  }

  for (size_t i = 0; i < cells; i++) {
    out[i] = counts[i] ? out[i] / counts[i] : NAN;
  }
  free(counts);
}

uint32_t longLogVersion() { return version; }

size_t longLogMonths(LogMonth* out, size_t max) {
  if (!ready) return 0;
  static Entry entries[64];
  const size_t n = listDir(entries, 64);
  size_t count = 0;
  for (size_t i = 0; i < n && count < max; i++) {
    unsigned yyyymm = 0;
    if (sscanf(entries[i].name, "m%6u.bin", &yyyymm) != 1) continue;
    out[count++] = {static_cast<uint16_t>(yyyymm / 100),
                    static_cast<uint8_t>(yyyymm % 100),
                    static_cast<uint32_t>(entries[i].size / sizeof(MonthRecord))};
  }
  // Oldest first.
  for (size_t i = 1; i < count; i++) {
    for (size_t j = i; j > 0 &&
                       out[j - 1].year * 100 + out[j - 1].month >
                           out[j].year * 100 + out[j].month;
         j--) {
      const LogMonth tmp = out[j];
      out[j] = out[j - 1];
      out[j - 1] = tmp;
    }
  }
  return count;
}

bool longLogCsv(uint16_t year, uint8_t month,
                void (*emit)(const char* text, size_t len, void* ctx),
                void* ctx) {
  if (!ready) return false;
  char path[32];
  monthPath(path, sizeof path, year, month);
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  const time_t base = monthStart(year, month);
  static char buf[1200];
  size_t used = strlcpy(buf, kCsvHeader, sizeof buf);
  MonthRecord recs[32];
  size_t got;
  while ((got = f.read(reinterpret_cast<uint8_t*>(recs), sizeof recs)) > 0) {
    for (size_t i = 0; i < got / sizeof(MonthRecord); i++) {
      const time_t t = base + static_cast<time_t>(recs[i].slot) * kFiveMinS;
      tm local;
      localtime_r(&t, &local);
      used += strftime(buf + used, sizeof buf - used, "%Y-%m-%d %H:%M,", &local);
      used += snprintf(buf + used, sizeof buf - used, "%lu",
                       static_cast<unsigned long>(t));
      for (size_t fi = 0; fi < kLogFields; fi++) {
        if (recs[i].v[fi] == kNoData) {
          buf[used++] = ',';
        } else {
          used += snprintf(buf + used, sizeof buf - used, ",%.*f",
                           kCsvDecimals[fi], decode(recs[i].v[fi], fi));
        }
      }
      buf[used++] = '\n';
      if (used > sizeof buf - 160) {  // a row is < 120 chars
        emit(buf, used, ctx);
        used = 0;
      }
    }
  }
  f.close();
  if (used) emit(buf, used, ctx);
  return true;
}

void longLogStatus(char* out, size_t size) {
  if (!ready) {
    strlcpy(out, "off (flash unavailable)", size);
  } else if (firstRecord == 0) {
    strlcpy(out, five.start ? "started; first record within 5 min"
                            : "waiting for the clock",
            size);
  } else {
    tm local;
    localtime_r(&firstRecord, &local);
    char date[24];
    strftime(date, sizeof date, "%b %d, %Y", &local);
    snprintf(out, size, "since %s", date);
  }
}
