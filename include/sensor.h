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
  char co2Calibration[48] = "";  // status of the last calibration, if any
  char vocBaseline[48] = "";     // whether the VOC learning survived the last restart
};

// Starts the sensor task. Call once from setup(). altitudeMeters feeds the
// SEN66's CO2 pressure compensation.
void sensorBegin(uint16_t altitudeMeters);

// Changes the altitude; the sensor task applies it in idle mode (a ~3 s
// measurement pause, and the VOC/NOx warm-up restarts).
void sensorRequestAltitude(uint16_t meters);

// Thread-safe copy of the latest state.
SensorSnapshot sensorSnapshot();

// Forced CO2 recalibration: the sensor task stops measuring, tells the
// SEN66 that the current CO2 level is targetPpm, and restarts. Use after
// 10+ minutes in a steady reference (fresh air, or beside a trusted meter).
// The correction is stored in the sensor and survives power cycles. Watch
// SensorSnapshot::co2Calibration for the result.
void sensorRequestCo2Calibration(uint16_t targetPpm);

// Idle mode: stops measuring (fan, laser, CO2 and gas heaters off; 3.3 mA vs
// 90 mA measuring) until called again with false. Samples stop, so the
// snapshot goes stale; on resume the warm-up starts over.
void sensorRequestIdle(bool idle);

// Idle mode before the board turns off (poweroff.h), waiting for the SEN66
// to stop: it would otherwise go on measuring at 90 mA by itself. False if
// it had not stopped after timeoutMs.
bool sensorStopForOff(uint32_t timeoutMs);

// The VOC index's learned baseline (the SEN66's "VOC algorithm state") is
// lost by the device reset at every start, and takes hours to relearn. The
// sensor task saves it to NVS every 5 minutes and puts it back after a
// restart if it is at most 10 minutes old (Sensirion: restore only after a
// short interruption). This asks for a save now, before a planned restart;
// true once saved, false after timeoutMs (sensor not running, or no clock).
bool sensorSaveVocState(uint32_t timeoutMs);

const char* sensorStateLabel(SensorState state);
