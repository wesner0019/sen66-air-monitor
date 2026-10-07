#pragma once

// SEN66 runs in its own FreeRTOS task: its reset / stop commands block for
// 1.2-1.4 s, which would freeze the touch UI if they ran in loop(). The UI
// takes a copy of the latest snapshot whenever it wants one.

#include <math.h>
#include <stdint.h>

// One SEN66 sample. Any field the sensor reports as "not available yet"
// (warm-up, fault) is NAN, never the raw 0xFFFF / 0x7FFF sentinel.
struct AirReading {
  float pm1 = NAN;     // ug/m3
  float pm25 = NAN;    // ug/m3
  float pm4 = NAN;     // ug/m3
  float pm10 = NAN;    // ug/m3
  float rh = NAN;      // %RH
  float tempC = NAN;   // degC
  float voc = NAN;     // Sensirion VOC index, 1..500
  float nox = NAN;     // Sensirion NOx index, 1..500
  float co2 = NAN;     // ppm
};

enum class SensorState : uint8_t {
  Starting,   // resetting / no sample yet
  WarmingUp,  // sampling, but PM/CO2/NOx are not settled yet
  Running,
  Error,      // repeated I2C failures; the task keeps retrying
};

struct SensorSnapshot {
  SensorState state = SensorState::Starting;
  AirReading reading;
  uint32_t readingAtMs = 0;     // millis() of the latest sample, 0 = none
  uint32_t samples = 0;         // samples since boot
  uint32_t errors = 0;          // I2C errors since boot
  char serial[32] = "";
  char lastError[64] = "";
};

// Starts the sensor task. Call once from setup().
void sensorBegin();

// Thread-safe copy of the latest state.
SensorSnapshot sensorSnapshot();

const char* sensorStateLabel(SensorState state);
