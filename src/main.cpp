#include <Arduino.h>
#include <lvgl.h>

#include "display.h"
#include "sensor.h"
#include "ui.h"

namespace {
// Samples arrive ~1/s; refreshing at 2x keeps the status pill and uptime
// current without redrawing every frame.
constexpr uint32_t kUiRefreshMs = 500;
}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println("\nsen66-air-monitor starting");

  displayBegin();
  uiBegin();
  sensorBegin();
}

void loop() {
  static uint32_t lastUi = 0;
  if (millis() - lastUi >= kUiRefreshMs) {
    lastUi = millis();
    uiUpdate(sensorSnapshot());
  }
  const uint32_t idleMs = lv_timer_handler();
  delay(idleMs < 5 ? idleMs : 5);
}
