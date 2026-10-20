// Power test sequence (-DPOWER_TEST); see power_test.h.
//
//   Power test
//   Step 3 of 9
//   CPU 240 -> 80 MHz
//   Read the meter now (14 s left)
//   <earlier steps, still in effect>

#ifdef POWER_TEST

#include <Arduino.h>
#include <WiFi.h>
#include <esp_attr.h>
#include <lvgl.h>

#include "power_test.h"

#include "board_pins.h"
#include "display.h"
#include "sensor.h"
#include "settings.h"
#include "ui_theme.h"

namespace {

// The SEN66's fan and CO2 settle first, and Wi-Fi joins, so the baseline is
// the normal steady state.
constexpr uint32_t kSettleMs = 60000;
constexpr uint32_t kStepMs = 40000;
// The last part of each step is the one to read: the meter's own averaging
// has caught up with the change by then.
constexpr uint32_t kReadWindowMs = 20000;
constexpr uint32_t kDoneMagic = 0x504F5752;  // "POWR"

// Survives the restart at the end (not a power cut), so the board then runs
// normally instead of starting the test again.
RTC_NOINIT_ATTR uint32_t testDone;

bool running = false;
bool wifiOff = false;
uint32_t startedAt = 0;
int current = -1;  // index into kSteps, -1 while settling

struct Step {
  const char* name;
  void (*apply)();
};

const Step kSteps[] = {
    {"Baseline (as normal)", [] {}},
    {"Camera powered down", [] { digitalWrite(PIN_CAM_PWDN, HIGH); }},
    {"CPU 240 -> 80 MHz", [] { setCpuFrequencyMhz(80); }},
    {"Wi-Fi max power save", [] { WiFi.setSleep(WIFI_PS_MAX_MODEM); }},
    {"Wi-Fi off",
     [] {
       wifiOff = true;
       WiFi.disconnect(true);
       WiFi.mode(WIFI_OFF);
     }},
    {"SEN66 idle", [] { sensorRequestIdle(true); }},
    {"Backlight 10%", [] { displaySetBrightness(26); }},
    {"Backlight off", [] { displaySetBrightness(0); }},
    {"Panel asleep",
     [] {
       // The screen is already dark: a blink marks the start of this step.
       displaySetBrightness(255);
       delay(400);
       displaySetBrightness(0);
       displaySetSleep(true);
     }},
};
constexpr int kStepCount = sizeof kSteps / sizeof *kSteps;

lv_obj_t* stepLabel;
lv_obj_t* nameLabel;
lv_obj_t* hintLabel;
lv_obj_t* doneLabel;

lv_obj_t* addLabel(lv_obj_t* parent, const lv_font_t* font, lv_color_t color) {
  lv_obj_t* label = lv_label_create(parent);
  lv_obj_set_width(label, lv_pct(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_label_set_text(label, "");
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color, 0);
  return label;
}

void buildScreen() {
  lv_obj_t* screen = uiScreen();
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(screen, 6, 0);
  lv_label_set_text(addLabel(screen, &lv_font_montserrat_14, kMutedText),
                    "Power test");
  stepLabel = addLabel(screen, &lv_font_montserrat_28, lv_color_white());
  nameLabel = addLabel(screen, &lv_font_montserrat_20, lv_color_white());
  hintLabel = addLabel(screen, &lv_font_montserrat_14, lv_color_white());
  doneLabel = addLabel(screen, &lv_font_montserrat_12, kMutedText);
  lv_screen_load(screen);
}

void showProgress(uint32_t elapsed) {
  static uint32_t shownSecond = UINT32_MAX;
  if (elapsed / 1000 == shownSecond) return;  // redraw once a second
  shownSecond = elapsed / 1000;

  if (current < 0) {
    lv_label_set_text_fmt(stepLabel, "Step - of %d", kStepCount);
    lv_label_set_text(nameLabel, "Settling");
    lv_label_set_text_fmt(hintLabel, "Baseline starts in %lu s",
                          static_cast<unsigned long>((kSettleMs - elapsed + 999) / 1000));
    lv_obj_set_style_text_color(hintLabel, bandColor(Band::Moderate), 0);
    return;
  }
  const uint32_t left = kStepMs - (elapsed - kSettleMs) % kStepMs;
  lv_label_set_text_fmt(stepLabel, "Step %d of %d", current + 1, kStepCount);
  lv_label_set_text(nameLabel, kSteps[current].name);
  if (left <= kReadWindowMs) {
    lv_label_set_text_fmt(hintLabel, "Read the meter now (%lu s left)",
                          static_cast<unsigned long>((left + 999) / 1000));
    lv_obj_set_style_text_color(hintLabel, bandColor(Band::Good), 0);
  } else {
    lv_label_set_text_fmt(hintLabel, "Settling; read in %lu s",
                          static_cast<unsigned long>((left - kReadWindowMs + 999) / 1000));
    lv_obj_set_style_text_color(hintLabel, bandColor(Band::Moderate), 0);
  }
}

void showApplied() {
  char text[200] = "Still on: ";
  for (int i = 1; i < current; i++) {
    strlcat(text, kSteps[i].name, sizeof text);
    if (i + 1 < current) strlcat(text, ", ", sizeof text);
  }
  lv_label_set_text(doneLabel, current > 1 ? text : "");
}

}  // namespace

void powerTestBegin() {
  if (testDone == kDoneMagic) {
    testDone = 0;
    Serial.println("[power] test already ran before this restart; running normally");
    return;
  }
  // Baseline: the camera powered, as the board leaves it without firmware.
  digitalWrite(PIN_CAM_PWDN, LOW);
  buildScreen();
  running = true;
  startedAt = millis();
  Serial.printf("[power] test: %lu s settle, then %d steps of %lu s; backlight %u/255\n",
                static_cast<unsigned long>(kSettleMs / 1000), kStepCount,
                static_cast<unsigned long>(kStepMs / 1000), settings().backlight);
}

void powerTestPoll() {
  if (!running) return;
  const uint32_t elapsed = millis() - startedAt;
  const int step = elapsed < kSettleMs ? -1 : static_cast<int>((elapsed - kSettleMs) / kStepMs);
  if (step >= kStepCount) {
    Serial.println("[power] test done; restarting into normal operation");
    Serial.flush();
    testDone = kDoneMagic;
    ESP.restart();
  }
  if (step != current) {
    current = step;
    kSteps[current].apply();
    Serial.printf("[power] step %d/%d: %s\n", current + 1, kStepCount, kSteps[current].name);
    showApplied();
  }
  showProgress(elapsed);
}

bool powerTestWifiOff() { return wifiOff; }

#endif  // POWER_TEST
