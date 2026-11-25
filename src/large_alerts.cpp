#include "large_alerts.h"

#include <stddef.h>

namespace {

constexpr uint32_t kRaiseMs = 10000;
constexpr uint32_t kClearMs = 60000;

// Most harmful first, for readings of the same color. A judgment, not a
// standard: fine particles have the strongest evidence of harm; the gas
// indexes are relative to this room (they catch combustion and solvents,
// but are not concentrations); CO2 at indoor levels mostly dulls; comfort
// comes last. PM1 is part of PM2.5 and PM4 borrows PM2.5's limits, hence
// PM10, which has its own, ahead of PM4.
constexpr Metric kHealthRank[] = {Metric::Pm25, Metric::Pm1, Metric::Pm10,
                                  Metric::Pm4,  Metric::Nox, Metric::Voc,
                                  Metric::Co2,  Metric::Temp, Metric::Rh};
static_assert(sizeof kHealthRank / sizeof *kHealthRank == kMetricCount, "every Metric ranked");

struct State {
  uint8_t held = 0;       // 0 good or unknown, 1 yellow, 2 orange, 3 red
  uint8_t dismissed = 0;  // held when dismissed; counts only above this
  bool rising = false;    // above held, since risingSince
  uint32_t risingSince = 0;
  uint32_t lastAtHeld = 0;  // last time it was at held or worse
};

State states[kMetricCount];  // indexed by Metric

constexpr uint8_t kWorst = 3;

uint8_t levelOf(Band band) {
  return band > Band::Good ? static_cast<uint8_t>(band) - static_cast<uint8_t>(Band::Good) : 0;
}
static_assert(static_cast<uint8_t>(Band::Bad) - static_cast<uint8_t>(Band::Good) == kWorst,
              "three levels above Good");

}  // namespace

void largeAlertsUpdate(const Band (&bands)[kMetricCount], uint32_t nowMs) {
  for (size_t m = 0; m < kMetricCount; m++) {
    State& s = states[m];
    const uint8_t level = levelOf(bands[m]);
    if (level >= s.held) s.lastAtHeld = nowMs;
    if (level <= s.held) {
      s.rising = false;
    } else if (!s.rising) {
      s.rising = true;
      s.risingSince = nowMs;
    } else if (nowMs - s.risingSince >= kRaiseMs) {
      s.rising = false;
      s.held = level;
    }
    if (level < s.held && nowMs - s.lastAtHeld >= kClearMs) {
      s.held = level;
      s.lastAtHeld = nowMs;
    }
    if (s.dismissed > s.held) s.dismissed = s.held;
  }
}

void largeAlertsOrder(const uint8_t (&saved)[kMetricCount], uint8_t (&out)[kMetricCount]) {
  bool placed[kMetricCount] = {};
  size_t n = 0;
  for (uint8_t level = kWorst; level > 0; level--) {
    for (Metric metric : kHealthRank) {
      const size_t m = static_cast<size_t>(metric);
      const State& s = states[m];
      if (s.held != level || s.held <= s.dismissed) continue;
      out[n++] = static_cast<uint8_t>(m);
      placed[m] = true;
    }
  }
  for (uint8_t m : saved) {
    if (!placed[m]) out[n++] = m;
  }
}

void largeAlertsDismiss() {
  for (State& s : states) s.dismissed = s.held;
}
