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

// PM10 in ug/m3: US EPA AQI breakpoints, same band mapping as PM2.5.
constexpr BandLimits kPm10Limits = {54.0f, 154.0f, 254.0f};

// PM1 and PM4 have no AQI of their own. They start at PM2.5's limits: PM1
// is always <= PM2.5 (so it can only look better) and PM4 sits between
// PM2.5 and PM10. Editable on the web page.
constexpr BandLimits kPm1Limits = kPm25Limits;
constexpr BandLimits kPm4Limits = kPm25Limits;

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

// --- Comfort (temperature, humidity): two-sided, unlike the bands above ---

// Comfortable from low_ok to high_ok; slightly off out to low_far/high_far;
// far off beyond. Temperature in degC, humidity in %RH.
struct ComfortRange {
  float low_far;
  float low_ok;
  float high_ok;
  float high_far;
};

// Indoor comfort, roughly ASHRAE 55 across seasons. Defaults are round in
// degF (63 / 68 / 75 / 80 F) since the monitor's operator reads Fahrenheit.
constexpr ComfortRange kTempComfortC = {17.22f, 20.0f, 23.89f, 26.67f};
// %RH: below ~30 dries skin and airways, above ~60 favors mold and mites.
constexpr ComfortRange kHumidityComfort = {20.0f, 30.0f, 60.0f, 70.0f};

enum class Comfort : uint8_t { Unknown, FarLow, Low, Ok, High, FarHigh };

inline Comfort comfortFor(float value, const ComfortRange& r) {
  if (isnan(value)) return Comfort::Unknown;
  if (value < r.low_far) return Comfort::FarLow;
  if (value < r.low_ok) return Comfort::Low;
  if (value <= r.high_ok) return Comfort::Ok;
  if (value <= r.high_far) return Comfort::High;
  return Comfort::FarHigh;
}

// Colors reuse the air bands by distance from comfortable; the label says
// which direction.
inline Band comfortBand(Comfort c) {
  switch (c) {
    case Comfort::Ok: return Band::Good;
    case Comfort::Low:
    case Comfort::High: return Band::Moderate;
    case Comfort::FarLow:
    case Comfort::FarHigh: return Band::Poor;
    default: return Band::Unknown;
  }
}

inline const char* temperatureLabel(Comfort c) {
  switch (c) {
    case Comfort::FarLow: return "Cold";
    case Comfort::Low: return "Cool";
    case Comfort::Ok: return "Comfortable";
    case Comfort::High: return "Warm";
    case Comfort::FarHigh: return "Hot";
    default: return "";
  }
}

inline const char* humidityLabel(Comfort c) {
  switch (c) {
    case Comfort::FarLow: return "Very dry";
    case Comfort::Low: return "Dry";
    case Comfort::Ok: return "Comfortable";
    case Comfort::High: return "Humid";
    case Comfort::FarHigh: return "Very humid";
    default: return "";
  }
}
