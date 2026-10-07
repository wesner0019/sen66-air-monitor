#pragma once

// Maps a reading to a color band for the dashboard. Pure logic, no Arduino
// or LVGL dependency.
//
// These are display heuristics for a room monitor, not health guidance.
// Tune the table below; nothing else depends on the numbers.

#include <math.h>
#include <stdint.h>

enum class Band : uint8_t { Unknown, Good, Moderate, Poor, Bad };

// Inclusive upper bound of Good, Moderate and Poor. Anything above
// poor_max is Bad.
struct BandLimits {
  float good_max;
  float moderate_max;
  float poor_max;
};

// PM2.5 in ug/m3: US EPA AQI breakpoints (2024 revision). Good, Moderate,
// "Unhealthy for Sensitive Groups" -> Poor, Unhealthy and up -> Bad. The
// AQI is defined on 24h averages; on a 1s reading it is only a guide.
constexpr BandLimits kPm25Limits = {9.0f, 35.4f, 55.4f};

// CO2 in ppm. ~420 outdoors; above ~1000 indoors means poor ventilation.
constexpr BandLimits kCo2Limits = {800.0f, 1000.0f, 1500.0f};

// Sensirion VOC index: 1..500, 100 = this room's own 24h average.
constexpr BandLimits kVocLimits = {150.0f, 250.0f, 400.0f};

// Sensirion NOx index: 1..500, 1 = baseline (no NOx events).
constexpr BandLimits kNoxLimits = {20.0f, 150.0f, 300.0f};

inline Band bandFor(float value, const BandLimits& limits) {
  if (isnan(value)) return Band::Unknown;
  if (value <= limits.good_max) return Band::Good;
  if (value <= limits.moderate_max) return Band::Moderate;
  if (value <= limits.poor_max) return Band::Poor;
  return Band::Bad;
}

inline const char* bandLabel(Band band) {
  switch (band) {
    case Band::Good: return "Good";
    case Band::Moderate: return "Moderate";
    case Band::Poor: return "Poor";
    case Band::Bad: return "Bad";
    default: return "--";
  }
}
