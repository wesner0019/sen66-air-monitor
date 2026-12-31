#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>

#include "board_pins.h"
#include "display.h"
#include "ds3231.h"
#include "history.h"
#include "longlog.h"
#include "net_time.h"
#include "ota.h"
#include "power.h"
#include "power_test.h"
#include "poweroff.h"
#include "sensor.h"
#include "settings.h"
#include "ui.h"
#include "web.h"

namespace {
// Samples arrive ~1/s; refreshing at 2x keeps the status pill and uptime
// current without redrawing every frame, and rarely misses a sample for
// the trend history (a missed one only thins a 15 s average).
constexpr uint32_t kUiRefreshMs = 500;
// How much trend history a power cut can lose. Each save rewrites ~7.7 KB;
// LittleFS spreads that over the 3.4 MB partition, so flash wear is not a
// concern at this rate.
constexpr uint32_t kHistorySaveMs = 60000;
// How long restored history waits for SNTP before joining the present
// without knowing the off time. Samples in the meantime are not recorded;
// the sensor's VOC/NOx are still warming up for the first ~60 s anyway.
constexpr uint32_t kClockWaitMs = 30000;

// Joins restored history to the present once the clock is known, or when
// waiting is pointless (no Wi-Fi configured) or has taken too long.
void resumeHistoryWhenReady() {
  if (!historyPending()) return;
  // clockSynced() (SNTP, or the DS3231 at boot), not clockValid(): after a
  // reset the kept clock can be a minute or more off, which would misplace
  // the off-time gap.
  if (clockSynced() || !wifiConfigured() || millis() >= kClockWaitMs) {
    historyResume(millis(), clockNow());
  }
}

// Everything that answers on the onboard bus, for checking add-on wiring:
// touch 0x15, INA228 0x40, DS3231 0x68 (+ its EEPROM 0x57), IMU 0x6B.
// Address-only probes, which the core does not log as errors.
void logI2cDevices() {
  char found[96] = "";
  size_t used = 0;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0 && used < sizeof found) {
      used += snprintf(found + used, sizeof found - used, " %02X", addr);
    }
  }
  Serial.printf("[i2c] onboard bus (48/47):%s\n", used ? found : " nothing answers");
}
}  // namespace

void setup() {
  // Off and asleep: a wake-up check that finds no USB goes straight back to
  // sleep from here, before anything else powers up (poweroff.h).
  powerOffEarly();
  Serial.begin(115200);
  Serial.println("\nsen66-air-monitor starting");
  // The camera is never used; the board would otherwise keep it powered.
  pinMode(PIN_CAM_PWDN, OUTPUT);
  digitalWrite(PIN_CAM_PWDN, HIGH);

  settingsBegin();  // first: everything below reads settings
  historyBegin(millis());
  historyLoad(millis());
  longLogBegin();  // after historyLoad(), which mounts LittleFS
  netBegin();
  webBegin();
  displayBegin();
  uiBegin();
  powerBegin();  // after displayBegin(): the monitor shares touch's I2C bus
  ds3231Begin();  // same bus; sets the clock before loop() resumes history
  powerOffBegin();  // after both: how long it was off, and what that used
  otaBegin();  // after the clock: it stamps update results
  logI2cDevices();
  sensorBegin(settings().altitudeM);
#ifdef POWER_TEST
  powerTestBegin();
#endif
}

void loop() {
  static uint32_t lastUi = 0;
  static uint32_t lastSample = 0;
  static uint32_t lastSave = millis();

  if (powerOffPoll()) return;  // off: dark until unplugged, then asleep

#ifdef POWER_TEST
  powerTestPoll();
  const bool network = !powerTestWifiOff();  // or netPoll() turns it back on
#else
  constexpr bool network = true;
#endif
  if (network) {
    netPoll();
    webPoll();
    otaPoll();
  }
  powerPoll();
  ds3231Poll();
  resumeHistoryWhenReady();
  historyTick(millis());
  longLogTick(clockNow());
  if (millis() - lastSave >= kHistorySaveMs) {
    lastSave = millis();
    historySave(millis(), clockNow());
  }
  if (millis() - lastUi >= kUiRefreshMs) {
    lastUi = millis();
    const SensorSnapshot snap = sensorSnapshot();
    if (snap.samples != lastSample) {
      lastSample = snap.samples;
      historyAdd(snap.reading);
      longLogAdd(snap.reading);
    }
    uiUpdate(snap);
  }
  const uint32_t idleMs = lv_timer_handler();
  delay(idleMs < 5 ? idleMs : 5);
}
