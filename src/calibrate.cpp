// Calibrate CO2 screen (forced recalibration):
//
//   Calibrate CO2
//   <how-to text>
//   Sensor now: 400 ppm
//        [ - ]   430 ppm   [ + ]       <- hold to repeat
//   [ Cancel ]            [ Calibrate ]
//   <status of the last calibration>
//
// No tap-anywhere-to-leave here, so adjusting the target cannot exit by
// accident; Cancel goes back.

#include <Arduino.h>
#include <lvgl.h>
#include <math.h>

#include "calibrate.h"

#include "config.h"
#include "ui_theme.h"

namespace {

constexpr uint16_t kStepPpm = 5;
constexpr uint16_t kMinPpm = 400;
constexpr uint16_t kMaxPpm = 2000;

lv_obj_t* screen;
lv_obj_t* backTo;
lv_obj_t* nowLabel;
lv_obj_t* targetLabel;
lv_obj_t* statusLabel;
uint16_t target = kFreshAirCo2Ppm;

void showTarget() { lv_label_set_text_fmt(targetLabel, "%u ppm", target); }

void onMinus(lv_event_t*) {
  if (target >= kMinPpm + kStepPpm) target -= kStepPpm;
  showTarget();
}

void onPlus(lv_event_t*) {
  if (target + kStepPpm <= kMaxPpm) target += kStepPpm;
  showTarget();
}

void onCancel(lv_event_t*) { lv_screen_load(backTo); }

void onCalibrate(lv_event_t*) {
  sensorRequestCo2Calibration(target);
  lv_label_set_text_fmt(statusLabel, "Requested: set CO2 to %u ppm...", target);
}

lv_obj_t* makeButton(lv_obj_t* parent, const char* text, lv_color_t bg,
                     lv_event_cb_t cb, bool repeat = false) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_set_style_bg_color(button, bg, 0);
  lv_obj_set_style_border_color(button, kMutedText, 0);
  lv_obj_set_style_border_width(button, 1, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_set_style_radius(button, 8, 0);
  lv_obj_set_style_pad_hor(button, 16, 0);
  lv_obj_set_style_pad_ver(button, 8, 0);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, nullptr);
  if (repeat) lv_obj_add_event_cb(button, cb, LV_EVENT_LONG_PRESSED_REPEAT, nullptr);
  lv_obj_t* label = lv_label_create(button);
  lv_label_set_text(label, text);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
  lv_obj_center(label);
  return button;
}

// A row container: children laid out left to right, vertically centered.
lv_obj_t* makeRow(lv_obj_t* parent, lv_flex_align_t main) {
  lv_obj_t* row = uiContainer(parent);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, main, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 12, 0);
  return row;
}

}  // namespace

void calibrateBuild(lv_obj_t* backScreen) {
  backTo = backScreen;
  screen = uiScreen();
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(screen, 6, 0);

  lv_obj_t* title = lv_label_create(screen);
  lv_label_set_text(title, "Calibrate CO2");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);

  lv_obj_t* help = lv_label_create(screen);
  lv_obj_set_width(help, lv_pct(100));
  lv_label_set_long_mode(help, LV_LABEL_LONG_WRAP);
  lv_label_set_text(help,
                    "Leave the monitor 10+ min in fresh air (or beside a "
                    "trusted meter), away from people. Set the true CO2 "
                    "level, then press Calibrate.");
  lv_obj_set_style_text_font(help, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(help, kMutedText, 0);

  nowLabel = lv_label_create(screen);
  lv_obj_set_style_text_font(nowLabel, &lv_font_montserrat_14, 0);

  lv_obj_t* adjust = makeRow(screen, LV_FLEX_ALIGN_CENTER);
  makeButton(adjust, LV_SYMBOL_MINUS, kTileBg, onMinus, true);
  targetLabel = lv_label_create(adjust);
  lv_obj_set_style_text_font(targetLabel, &lv_font_montserrat_28, 0);
  makeButton(adjust, LV_SYMBOL_PLUS, kTileBg, onPlus, true);
  showTarget();

  lv_obj_t* actions = makeRow(screen, LV_FLEX_ALIGN_SPACE_BETWEEN);
  makeButton(actions, "Cancel", kTileBg, onCancel);
  makeButton(actions, "Calibrate", bandColor(Band::Good), onCalibrate);

  statusLabel = lv_label_create(screen);
  lv_obj_set_width(statusLabel, lv_pct(100));
  lv_label_set_text(statusLabel, "");
  lv_obj_set_style_text_font(statusLabel, &lv_font_montserrat_12, 0);
}

void calibrateOpen() { lv_screen_load(screen); }

void calibrateRefresh(const SensorSnapshot& snap) {
  if (lv_screen_active() != screen) return;
  if (isnan(snap.reading.co2)) {
    lv_label_set_text(nowLabel, "Sensor now: -- ppm");
  } else {
    lv_label_set_text_fmt(nowLabel, "Sensor now: %.0f ppm", snap.reading.co2);
  }
  if (snap.co2Calibration[0]) lv_label_set_text(statusLabel, snap.co2Calibration);
}
