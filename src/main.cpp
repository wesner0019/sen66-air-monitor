#include <Arduino.h>
#include <lvgl.h>

#include "display.h"
#include "history.h"
#include "longlog.h"
#include "net_time.h"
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
  // clockSynced(), not clockValid(): after a reset the kept clock can be a
  // minute or more off, which would misplace the off-time gap.
  if (clockSynced() || !wifiConfigured() || millis() >= kClockWaitMs) {
    historyResume(millis(), clockNow());
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println("\nsen66-air-monitor starting");

  settingsBegin();  // first: everything below reads settings
  historyBegin(millis());
  historyLoad(millis());
  longLogBegin();  // after historyLoad(), which mounts LittleFS
  netBegin();
  webBegin();
  displayBegin();
  uiBegin();
  sensorBegin(settings().altitudeM);
}

void loop() {
  static uint32_t lastUi = 0;
  static uint32_t lastSample = 0;
  static uint32_t lastSave = millis();

  netPoll();
  webPoll();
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
