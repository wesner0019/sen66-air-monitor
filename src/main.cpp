#include <Arduino.h>
#include <lvgl.h>

#include "display.h"
#include "history.h"
#include "sensor.h"
#include "ui.h"

namespace {
// Samples arrive ~1/s; refreshing at 2x keeps the status pill and uptime
// current without redrawing every frame, and rarely misses a sample for
// the trend history (a missed one only thins a 15 s average).
constexpr uint32_t kUiRefreshMs = 500;
}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println("\nsen66-air-monitor starting");

  historyBegin(millis());
  displayBegin();
  uiBegin();
  sensorBegin();
}

void loop() {
  static uint32_t lastUi = 0;
  static uint32_t lastSample = 0;

  historyTick(millis());
  if (millis() - lastUi >= kUiRefreshMs) {
    lastUi = millis();
    const SensorSnapshot snap = sensorSnapshot();
    if (snap.samples != lastSample) {
      lastSample = snap.samples;
      historyAdd(snap.reading);
    }
    uiUpdate(snap);
  }
  const uint32_t idleMs = lv_timer_handler();
  delay(idleMs < 5 ? idleMs : 5);
}
