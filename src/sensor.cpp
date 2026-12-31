#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

#include <atomic>

#include "sensor.h"

#include <SensirionI2cSen66.h>
#include <Wire.h>

#include "board_pins.h"
#include "config.h"
#include "net_time.h"

namespace {

// Datasheet (PS_DS_SEN6x v1.0): 100 kbit/s max, no clock stretching.
constexpr uint32_t kI2cHz = 100000;
// Wait after power-on before the first I2C transaction.
constexpr uint32_t kPowerUpMs = 100;
// New values every ~1 s; checking at 2x that keeps lag under half a second
// without reading the same sample twice (data-ready clears on read).
constexpr uint32_t kCheckPeriodMs = 500;
// Consecutive I2C failures before the sensor is reset from scratch.
constexpr uint8_t kFailuresBeforeRestart = 5;
constexpr uint32_t kRestartBackoffMs = 5000;
// PM settles in 30 s, CO2 after ~6 s, NOx after ~11 s. VOC/NOx index
// accuracy and CO2 calibration take hours to days; that is not modelled.
constexpr uint32_t kWarmUpMs = 60000;
// VOC baseline backup (sensorSaveVocState()). NVS wear at one 12-byte write
// per 5 min is negligible.
constexpr uint32_t kVocSaveEveryMs = 5 * 60 * 1000;
constexpr long kVocRestoreMaxAgeS = 10 * 60;
constexpr const char* kVocNs = "sen66";
constexpr const char* kVocKey = "vocstate";
struct SavedVocState {
  uint32_t savedAt;  // epoch seconds
  uint8_t state[8];
};

SensirionI2cSen66 sen66;
SemaphoreHandle_t lock;
SensorSnapshot shared;  // guarded by lock
// Pending CO2 calibration target in ppm, 0 = none. Set by the UI, taken by
// the sensor task, which owns all I2C traffic to the SEN66.
std::atomic<uint16_t> calibrationTarget{0};
// Altitude for CO2 pressure compensation, and whether a change is pending
// (applied in idle mode by the sensor task).
std::atomic<uint16_t> altitudeM{0};
std::atomic<bool> altitudeChanged{false};
// Wanted measurement state; the task stops or restarts the SEN66 to match.
std::atomic<bool> idleWanted{false};
// What the task has done about it: true once the SEN66 has stopped.
std::atomic<bool> idleNow{false};
// A save of the VOC state asked for by sensorSaveVocState(); vocSaves counts
// completed saves so the caller can wait for its own.
std::atomic<bool> vocSaveWanted{false};
std::atomic<uint32_t> vocSaves{0};

template <typename F>
void update(F&& change) {
  xSemaphoreTake(lock, portMAX_DELAY);
  change(shared);
  xSemaphoreGive(lock);
}

void recordError(const char* what, int16_t code) {
  char detail[48];
  errorToString(code, detail, sizeof detail);
  update([&](SensorSnapshot& s) {
    s.errors++;
    snprintf(s.lastError, sizeof s.lastError, "%s: %s", what, detail);
  });
  Serial.printf("[sen66] %s failed: %s\n", what, detail);
}

float scaled(uint16_t raw, float divisor) {
  return raw == 0xFFFF ? NAN : raw / divisor;
}

float scaled(int16_t raw, float divisor) {
  return raw == 0x7FFF ? NAN : raw / divisor;
}

// VOC/NOx index are specified as 1..500. On hardware both read 0 for the
// first ~30-40 s after a reset, until the sensor's gas-index algorithm has
// produced a value, so 0 means "not available yet", not "clean air".
float gasIndex(int16_t raw) {
  const float index = scaled(raw, 10.0f);
  return index < 1.0f ? NAN : index;
}

void setVocBaseline(const char* text) {
  update([&](SensorSnapshot& s) { strlcpy(s.vocBaseline, text, sizeof s.vocBaseline); });
  Serial.printf("[sen66] VOC baseline: %s\n", text);
}

// Reads the VOC algorithm state (allowed while measuring) and stores it with
// the time. Needs the clock, to judge its age when restoring.
bool saveVocState() {
  if (!clockValid()) return false;
  SavedVocState saved{};
  const int16_t err = sen66.getVocAlgorithmState(saved.state, sizeof saved.state);
  if (err) {
    recordError("getVocAlgorithmState", err);
    return false;
  }
  saved.savedAt = static_cast<uint32_t>(clockNow());
  Preferences prefs;
  bool ok = prefs.begin(kVocNs, false);
  if (ok) ok = prefs.putBytes(kVocKey, &saved, sizeof saved) == sizeof saved;
  prefs.end();
  if (ok) vocSaves.fetch_add(1);
  return ok;
}

// Idle mode only (after the device reset); applied when measuring starts.
void restoreVocState() {
  SavedVocState saved{};
  Preferences prefs;
  const bool have = prefs.begin(kVocNs, true) &&
                    prefs.getBytes(kVocKey, &saved, sizeof saved) == sizeof saved;
  prefs.end();
  char text[48];
  const long age = clockValid() ? static_cast<long>(clockNow()) - static_cast<long>(saved.savedAt) : -1;
  if (!have) {
    strlcpy(text, "learning from the start (none saved)", sizeof text);
  } else if (!clockValid()) {
    strlcpy(text, "learning from the start (no clock)", sizeof text);
  } else if (age < 0 || age > kVocRestoreMaxAgeS) {
    snprintf(text, sizeof text, "learning from the start (saved %ld min ago)", age / 60);
  } else if (const int16_t err = sen66.setVocAlgorithmState(saved.state, sizeof saved.state)) {
    recordError("setVocAlgorithmState", err);
    strlcpy(text, "learning from the start (restore failed)", sizeof text);
  } else {
    snprintf(text, sizeof text, "kept (saved %ld s before this start)", age);
  }
  setVocBaseline(text);
}

// Resets the sensor into a known state and starts continuous measurement.
bool startSensor() {
  update([](SensorSnapshot& s) { s.state = SensorState::Starting; });

  // Device Reset only works in idle mode. After an ESP32 reboot the sensor
  // (still powered) may be mid-measurement, so stop first. An error here
  // just means it was already idle.
  sen66.stopMeasurement();

  int16_t err = sen66.deviceReset();  // driver waits the 1.2 s itself
  if (err) {
    recordError("deviceReset", err);
    return false;
  }

  int8_t serial[32] = {0};
  err = sen66.getSerialNumber(serial, sizeof serial);
  if (err) {
    recordError("getSerialNumber", err);
    return false;
  }
  update([&](SensorSnapshot& s) {
    strlcpy(s.serial, reinterpret_cast<const char*>(serial), sizeof s.serial);
  });
  Serial.printf("[sen66] serial %s\n", reinterpret_cast<const char*>(serial));

  // CO2 pressure compensation. Idle mode only, and volatile, so it is set
  // after every reset. Not fatal: without it CO2 just reads a few % low.
  err = sen66.setSensorAltitude(altitudeM.load());
  if (err) recordError("setSensorAltitude", err);

  restoreVocState();

  err = sen66.startContinuousMeasurement();
  if (err) {
    recordError("startContinuousMeasurement", err);
    return false;
  }
  return true;
}

// Forced CO2 recalibration (FRC): only accepted in idle mode, >= 600 ms
// after stopping. The driver's stopMeasurement() already waits 1.4 s and the
// FRC itself ~0.5 s. Stopping also restarts the VOC/NOx warm-up.
void calibrateCo2(uint16_t target) {
  Serial.printf("[sen66] CO2 calibration to %u ppm\n", target);
  update([&](SensorSnapshot& s) {
    s.state = SensorState::Starting;
    snprintf(s.co2Calibration, sizeof s.co2Calibration,
             "Calibrating to %u ppm...", target);
  });

  int16_t err = sen66.stopMeasurement();
  uint16_t raw = 0xFFFF;
  if (!err) err = sen66.performForcedCo2Recalibration(target, raw);

  char status[48];
  if (err) {
    recordError("CO2 calibration", err);
    strlcpy(status, "Failed: I2C error (see Last error)", sizeof status);
  } else if (raw == 0xFFFF) {
    strlcpy(status, "Failed: refused (measure 3+ min first)", sizeof status);
  } else {
    // Correction = returned value - 0x8000, in ppm.
    snprintf(status, sizeof status, "Done: %+d ppm, set to %u",
             static_cast<int>(raw) - 0x8000, target);
  }

  err = sen66.startContinuousMeasurement();
  if (err) recordError("startContinuousMeasurement", err);
  update([&](SensorSnapshot& s) {
    strlcpy(s.co2Calibration, status, sizeof s.co2Calibration);
  });
  Serial.printf("[sen66] %s\n", status);
}

void logReading(const AirReading& r) {
  Serial.printf(
      "[sen66] pm1=%.1f pm2.5=%.1f pm4=%.1f pm10=%.1f rh=%.1f t=%.2f "
      "voc=%.0f nox=%.0f co2=%.0f\n",
      r.pm1, r.pm25, r.pm4, r.pm10, r.rh, r.tempC, r.voc, r.nox, r.co2);
}

void sensorTask(void*) {
  vTaskDelay(pdMS_TO_TICKS(kPowerUpMs));

  for (;;) {
    if (!startSensor()) {
      update([](SensorSnapshot& s) { s.state = SensorState::Error; });
      vTaskDelay(pdMS_TO_TICKS(kRestartBackoffMs));
      continue;
    }

    uint32_t startedAt = millis();
    uint32_t vocSavedAt = millis();
    uint8_t failures = 0;
    bool idle = false;  // startSensor() leaves it measuring
    idleNow.store(false);
    TickType_t wake = xTaskGetTickCount();

    while (failures < kFailuresBeforeRestart) {
      vTaskDelayUntil(&wake, pdMS_TO_TICKS(kCheckPeriodMs));

      if (altitudeChanged.exchange(false)) {
        // Altitude can only be set in idle mode.
        sen66.stopMeasurement();
        const int16_t aerr = sen66.setSensorAltitude(altitudeM.load());
        if (aerr) recordError("setSensorAltitude", aerr);
        const int16_t serr = sen66.startContinuousMeasurement();
        if (serr) recordError("startContinuousMeasurement", serr);
        Serial.printf("[sen66] altitude set to %u m\n", altitudeM.load());
        startedAt = millis();
        idle = false;  // measuring again; idle is re-applied below if wanted
        idleNow.store(false);
        wake = xTaskGetTickCount();
        continue;
      }
      if (const uint16_t target = calibrationTarget.exchange(0)) {
        calibrateCo2(target);
        startedAt = millis();  // back to warming up
        idle = false;
        idleNow.store(false);
        wake = xTaskGetTickCount();
        continue;
      }
      if (idleWanted.load() != idle) {
        idle = !idle;
        const int16_t ierr =
            idle ? sen66.stopMeasurement() : sen66.startContinuousMeasurement();
        if (ierr) recordError(idle ? "stopMeasurement" : "startContinuousMeasurement", ierr);
        idleNow.store(idle && !ierr);
        Serial.println(idle ? "[sen66] idle (not measuring)" : "[sen66] measuring again");
        startedAt = millis();
        wake = xTaskGetTickCount();
        continue;
      }
      // Allowed while measuring or idle (then it is the state at the stop).
      if (vocSaveWanted.exchange(false) || millis() - vocSavedAt >= kVocSaveEveryMs) {
        vocSavedAt = millis();
        saveVocState();
      }
      if (idle) continue;

      uint8_t padding = 0;
      bool ready = false;
      int16_t err = sen66.getDataReady(padding, ready);
      if (err) {
        failures++;
        recordError("getDataReady", err);
        continue;
      }
      if (!ready) continue;

      // The integer read exposes the "not available" sentinels; the float
      // read would turn them into plausible-looking numbers (6553.5 ug/m3).
      uint16_t pm1, pm25, pm4, pm10, co2;
      int16_t rh, temp, voc, nox;
      err = sen66.readMeasuredValuesAsIntegers(pm1, pm25, pm4, pm10, rh, temp,
                                               voc, nox, co2);
      if (err) {
        failures++;
        recordError("readMeasuredValues", err);
        continue;
      }
      failures = 0;

      AirReading r;
      r.pm1 = scaled(pm1, 10.0f);
      r.pm25 = scaled(pm25, 10.0f);
      r.pm4 = scaled(pm4, 10.0f);
      r.pm10 = scaled(pm10, 10.0f);
      r.rh = scaled(rh, 100.0f);
      r.tempC = scaled(temp, 200.0f);
      r.voc = gasIndex(voc);
      r.nox = gasIndex(nox);
      r.co2 = scaled(co2, 1.0f);

      const bool warm = millis() - startedAt >= kWarmUpMs;
      update([&](SensorSnapshot& s) {
        s.state = warm ? SensorState::Running : SensorState::WarmingUp;
        s.reading = r;
        s.readingAtMs = millis();
        s.samples++;
      });
      if (kLogEverySample) logReading(r);
    }

    update([](SensorSnapshot& s) { s.state = SensorState::Error; });
    Serial.println("[sen66] too many failures, restarting sensor");
    vTaskDelay(pdMS_TO_TICKS(kRestartBackoffMs));
  }
}

}  // namespace

void sensorBegin(uint16_t altitudeMeters) {
  altitudeM.store(altitudeMeters);
  lock = xSemaphoreCreateMutex();
  // Own I2C controller (Wire1): the SEN66 is capped at 100 kHz and must not
  // share an address space with the board's onboard I2C devices.
  Wire1.begin(PIN_SEN66_SDA, PIN_SEN66_SCL, kI2cHz);
  sen66.begin(Wire1, SEN66_I2C_ADDR_6B);
  // Core 0: loop() and LVGL run on core 1.
  xTaskCreatePinnedToCore(sensorTask, "sen66", 4096, nullptr, 1, nullptr, 0);
}

SensorSnapshot sensorSnapshot() {
  xSemaphoreTake(lock, portMAX_DELAY);
  SensorSnapshot copy = shared;
  xSemaphoreGive(lock);
  return copy;
}

const char* sensorStateLabel(SensorState state) {
  switch (state) {
    case SensorState::Starting: return "Starting";
    case SensorState::WarmingUp: return "Warming up";
    case SensorState::Running: return "OK";
    case SensorState::Error: return "Sensor error";
  }
  return "?";
}

void sensorRequestCo2Calibration(uint16_t targetPpm) {
  calibrationTarget.store(targetPpm);
}

void sensorRequestIdle(bool idle) { idleWanted.store(idle); }

bool sensorStopForOff(uint32_t timeoutMs) {
  idleWanted.store(true);
  for (const uint32_t start = millis(); millis() - start < timeoutMs; delay(20)) {
    if (idleNow.load()) return true;
  }
  return false;
}

bool sensorSaveVocState(uint32_t timeoutMs) {
  const uint32_t before = vocSaves.load();
  vocSaveWanted.store(true);
  for (const uint32_t start = millis(); millis() - start < timeoutMs; delay(20)) {
    if (vocSaves.load() != before) return true;
  }
  return false;
}

void sensorRequestAltitude(uint16_t meters) {
  altitudeM.store(meters);
  altitudeChanged.store(true);
}
