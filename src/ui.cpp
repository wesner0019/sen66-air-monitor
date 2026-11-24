// Screens:
//   dashboard - Full layout: 3x3 tiles (CO2, PM1, PM2.5 / PM4, PM10, VOC /
//               NOx, temperature, humidity), each tinted by its air-quality
//               band or comfort level. Large layout: the first tile of the
//               tileOrder setting across the screen in big type with its band
//               word, the next three under it. Swipe left or right to switch
//               (saved, like the web page's Layout tab). Tap a tile for its
//               trend chart (trend.cpp); tap anywhere else for
//               details (the header, while the setup hotspot is up: Wi-Fi
//               setup, wifisetup.cpp).
//   details   - every SEN66 output plus sensor health; tap to go back.
//
// Layout uses LVGL grid/flex, so it follows the display rotation without
// hard-coded coordinates. The built-in fonts have no "u" micro sign or
// superscript 3, hence "ug/m3".

#include <Arduino.h>
#include <lvgl.h>
#include <math.h>

#include "ui.h"

#include "aq_bands.h"
#include "calibrate.h"
#include "config.h"
#include "display.h"
#include "history.h"
#include "net_time.h"
#include "power.h"
#include "settings.h"
#include "trend.h"
#include "ui_theme.h"
#include "wifisetup.h"

// The Large layout's big number (src/font_reading_88.c, made by
// tools/make_big_font.py): digits, '.', '-' and space only.
extern "C" {
LV_FONT_DECLARE(font_reading_88)
}

namespace {

struct Tile {
  lv_obj_t* box;
  lv_obj_t* name;
  lv_obj_t* value;
  lv_obj_t* band;  // "Good", "Comfortable", ...: only on the Large layout's big tile
};

// One per Metric, indexed by Metric; where each sits in the grid is the
// tileOrder setting (placeTiles()).
Tile tiles[kMetricCount];
// Names (the temperature unit is added by applySettings()) and decimals.
const char* const kTileNames[] = {"CO2 ppm",   "PM1.0 ug/m3", "PM2.5 ug/m3",
                                  "PM4.0 ug/m3", "PM10 ug/m3", "VOC index",
                                  "NOx index", "Temp",        "Humidity %"};
const int kTileDecimals[] = {0, 1, 1, 1, 1, 0, 0, 1, 0};
static_assert(sizeof kTileNames / sizeof *kTileNames == kMetricCount, "one name per Metric");
static_assert(sizeof kTileDecimals / sizeof *kTileDecimals == kMetricCount,
              "one entry per Metric");
constexpr int kGridColumns = 3;
lv_obj_t* dashboard;
lv_obj_t* tileGrid;
lv_obj_t* details;
lv_obj_t* titleLabel;  // "Air Quality" until the clock is set, then the time
lv_obj_t* wifiIcon;  // hidden when Wi-Fi is not configured
lv_obj_t* batteryLabel;  // symbol + percent; hidden without a battery monitor
lv_obj_t* statusPill;
lv_obj_t* statusText;
lv_obj_t* detailValues;

float toF(float c) { return c * 9.0f / 5.0f + 32.0f; }

void formatValue(char* out, size_t size, float value, int decimals) {
  if (isnan(value)) {
    strlcpy(out, "--", size);
  } else {
    snprintf(out, size, "%.*f", decimals, value);
  }
}

void onTap(lv_event_t* e) {
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  lv_screen_load(target == dashboard ? details : dashboard);
}

// True while the setup hotspot is up and still needed: not in the 30 s it
// stays up after the saved network has been joined.
bool setupPending() {
  return wifiSetupActive() && setupStatus().step != SetupStep::Joined;
}

// The header reads "Join SEN66-Setup" while the hotspot is up; a tap on it
// then shows how. Otherwise it is part of the dashboard's "details" tap.
void onTitleTap(lv_event_t*) {
  if (setupPending()) {
    wifiSetupOpen();
  } else {
    lv_screen_load(details);
  }
}

void onTileTap(lv_event_t* e) {
  const auto metric = static_cast<Metric>(
      reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
  trendOpen(metric);
}

lv_obj_t* makeScreen() {
  lv_obj_t* scr = uiScreen();
  lv_obj_add_event_cb(scr, onTap, LV_EVENT_CLICKED, nullptr);
  return scr;
}

// Makes a tile open its metric's trend chart. Clicks on a clickable tile do
// not bubble, so the screen's "details" tap does not also fire.
void linkTrend(Tile& t, Metric metric) {
  lv_obj_set_clickable(t.box, true);
  lv_obj_add_event_cb(t.box, onTileTap, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<uintptr_t>(metric)));
  // Feedback while the finger is down; setTile() only styles the default
  // state, so this survives updates.
  lv_obj_set_style_border_color(t.box, lv_color_white(), LV_STATE_PRESSED);
}

// Name top left, value below it. At 3x3 a tile is ~61 px tall, which leaves
// no room for a band label under the value: the tint and border carry it.
// The Large layout's big tile has the room, and shows it top right (see
// styleTile()). Its grid cell is set by placeTiles().
Tile makeTile(lv_obj_t* grid, const char* name) {
  Tile t;
  t.box = lv_obj_create(grid);
  lv_obj_set_clickable(t.box, false);
  lv_obj_set_scrollable(t.box, false);
  lv_obj_set_style_bg_color(t.box, kTileBg, 0);
  // The default theme's card style sets a dark text color that children
  // inherit, which hid the value label on the dark tile.
  lv_obj_set_style_text_color(t.box, lv_color_white(), 0);
  lv_obj_set_style_border_width(t.box, 2, 0);
  lv_obj_set_style_border_color(t.box, bandColor(Band::Unknown), 0);
  lv_obj_set_style_radius(t.box, 8, 0);
  lv_obj_set_style_pad_all(t.box, 5, 0);

  t.name = lv_label_create(t.box);
  lv_label_set_text(t.name, name);
  lv_obj_set_style_text_font(t.name, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(t.name, kTileNameText, 0);
  lv_obj_align(t.name, LV_ALIGN_TOP_LEFT, 0, 0);

  t.value = lv_label_create(t.box);
  lv_label_set_text(t.value, "--");

  t.band = lv_label_create(t.box);
  lv_label_set_text(t.band, "");
  lv_obj_set_style_text_font(t.band, &lv_font_montserrat_20, 0);
  lv_obj_align(t.band, LV_ALIGN_TOP_RIGHT, 0, 0);
  return t;
}

// Small: a 3x3 cell or one of the three under the big tile. Big: the Large
// layout's top tile, 308 x ~127 px, the value in the 88 px digit font
// (65 px tall digits) under a 20 px name and band word.
void styleTile(Tile& t, bool big) {
  lv_obj_set_style_pad_all(t.box, big ? 8 : 5, 0);
  lv_obj_set_style_text_font(t.name, big ? &lv_font_montserrat_20 : &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_font(t.value, big ? &font_reading_88 : &lv_font_montserrat_28, 0);
  if (big) {
    lv_obj_align(t.value, LV_ALIGN_CENTER, 0, 12);
  } else {
    lv_obj_align(t.value, LV_ALIGN_BOTTOM_MID, 0, 3);
  }
  lv_obj_set_hidden(t.band, !big);
}

// `label` is the band word for the big tile ("" when there is no reading).
void setTile(Tile& t, float value, int decimals, Band band, const char* label) {
  char text[16];
  formatValue(text, sizeof text, value, decimals);
  lv_label_set_text(t.value, text);

  const lv_color_t color = bandColor(band);
  lv_label_set_text(t.band, label);
  lv_obj_set_style_text_color(t.band, color, 0);
  lv_obj_set_style_border_color(t.box, color, 0);
  // Tint, not fill: white text stays readable on every band, yellow included.
  lv_obj_set_style_bg_color(
      t.box, band == Band::Unknown ? kTileBg : lv_color_mix(color, kTileBg, 70),
      0);
}


void onSwipe(lv_event_t* e);

void buildDashboard() {
  dashboard = makeScreen();
  lv_obj_set_scrollable(dashboard, false);
  // Swipes on the tiles bubble up to here (a screen is where they stop).
  lv_obj_add_event_cb(dashboard, onSwipe, LV_EVENT_GESTURE, nullptr);
  lv_obj_set_flex_flow(dashboard, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(dashboard, 6, 0);

  lv_obj_t* header = uiContainer(dashboard);
  lv_obj_set_size(header, lv_pct(100), 26);
  // Clock/title (takes the free space) | Wi-Fi icon | battery | status pill.
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_left(header, 2, 0);
  lv_obj_set_style_pad_column(header, 10, 0);

  titleLabel = lv_label_create(header);
  lv_label_set_text(titleLabel, "Air Quality");
  lv_obj_set_style_text_font(titleLabel, &lv_font_montserrat_20, 0);
  lv_obj_set_flex_grow(titleLabel, 1);
  lv_label_set_long_mode(titleLabel, LV_LABEL_LONG_DOT);  // never a 2nd line
  lv_obj_set_clickable(titleLabel, true);
  lv_obj_add_event_cb(titleLabel, onTitleTap, LV_EVENT_CLICKED, nullptr);

  wifiIcon = lv_label_create(header);
  lv_label_set_text(wifiIcon, LV_SYMBOL_WIFI);
  lv_obj_set_style_text_font(wifiIcon, &lv_font_montserrat_20, 0);

  batteryLabel = lv_label_create(header);
  lv_label_set_text(batteryLabel, "");
  lv_obj_set_style_text_font(batteryLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_hidden(batteryLabel, true);

  statusPill = uiContainer(header);
  lv_obj_set_size(statusPill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(statusPill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(statusPill, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(statusPill, 10, 0);
  lv_obj_set_style_pad_ver(statusPill, 3, 0);
  statusText = lv_label_create(statusPill);
  lv_obj_set_style_text_font(statusText, &lv_font_montserrat_12, 0);

  // Rows and columns are set by placeTiles(), from the layout setting.
  tileGrid = uiContainer(dashboard);
  lv_obj_set_width(tileGrid, lv_pct(100));
  lv_obj_set_flex_grow(tileGrid, 1);
  lv_obj_set_style_pad_column(tileGrid, 6, 0);
  lv_obj_set_style_pad_row(tileGrid, 6, 0);

  for (size_t m = 0; m < kMetricCount; m++) {
    tiles[m] = makeTile(tileGrid, kTileNames[m]);
    linkTrend(tiles[m], static_cast<Metric>(m));
  }
}

// Puts each tile where its position in the tileOrder setting says. Full:
// row by row in 3x3. Large: position 0 is the big tile across the top (two
// thirds of the height), 1-3 the row under it, the rest hidden (a hidden
// child takes no grid cell).
void placeTiles() {
  // LVGL keeps pointers to these, hence static.
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                 LV_GRID_TEMPLATE_LAST};
  static const int32_t fullRows[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                     LV_GRID_TEMPLATE_LAST};
  static const int32_t largeRows[] = {LV_GRID_FR(2), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  const Settings& s = settings();
  const bool large = s.screenLayout == ScreenLayout::Large;
  lv_obj_set_grid_dsc_array(tileGrid, cols, large ? largeRows : fullRows);
  for (size_t pos = 0; pos < kMetricCount; pos++) {
    Tile& t = tiles[s.tileOrder[pos]];
    const bool shown = !large || pos < kLargeLayoutTiles;
    lv_obj_set_hidden(t.box, !shown);
    styleTile(t, large && pos == 0);
    if (!shown) continue;
    if (!large) {
      lv_obj_set_grid_cell(t.box, LV_GRID_ALIGN_STRETCH, pos % kGridColumns, 1,
                           LV_GRID_ALIGN_STRETCH, pos / kGridColumns, 1);
    } else if (pos == 0) {
      lv_obj_set_grid_cell(t.box, LV_GRID_ALIGN_STRETCH, 0, kGridColumns,
                           LV_GRID_ALIGN_STRETCH, 0, 1);
    } else {
      lv_obj_set_grid_cell(t.box, LV_GRID_ALIGN_STRETCH, pos - 1, 1,
                           LV_GRID_ALIGN_STRETCH, 1, 1);
    }
  }
}

// A left or right swipe anywhere on the dashboard switches Full <-> Large
// and saves it. LVGL still sends CLICKED when a swipe ends on a tile (it
// only holds that back after a scroll), which would open a trend chart, so
// the rest of this touch is dropped.
void onSwipe(lv_event_t*) {
  lv_indev_t* indev = lv_indev_active();
  if (!indev) return;
  const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
  if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) return;
  lv_indev_wait_release(indev);
  Settings next = settings();
  next.screenLayout =
      next.screenLayout == ScreenLayout::Large ? ScreenLayout::Full : ScreenLayout::Large;
  char error[64];
  if (settingsUpdate(next, error, sizeof error)) {
    placeTiles();  // now, not at the next uiUpdate()
  } else {
    Serial.printf("[ui] layout not saved: %s\n", error);
  }
}

void buildDetails() {
  details = makeScreen();

  lv_obj_t* title = lv_label_create(details);
  lv_label_set_text(title, "Details");  // tap empty space to go back
  lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(title, kMutedText, 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

  // Buttons top right. Real buttons: their clicks do not bubble to the
  // screen's "go back".
  lv_obj_t* buttons = uiContainer(details);
  lv_obj_set_size(buttons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(buttons, 6, 0);
  lv_obj_align(buttons, LV_ALIGN_TOP_RIGHT, 0, -4);
  auto makeButton = [&](const char* text, lv_event_cb_t cb) {
    lv_obj_t* button = lv_button_create(buttons);
    lv_obj_set_style_bg_color(button, kTileBg, 0);
    lv_obj_set_style_border_color(button, kMutedText, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_hor(button, 10, 0);
    lv_obj_set_style_pad_ver(button, 4, 0);
    lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
  };
  // Opens the SEN66-Setup hotspot and the screen that explains it.
  makeButton("Wi-Fi setup", [](lv_event_t*) { wifiSetupOpen(); });
  makeButton("Calibrate CO2", [](lv_event_t*) { calibrateOpen(); });

  // Names and values as two labels with one line per row: aligned columns
  // without a monospace font.
  lv_obj_t* names = lv_label_create(details);
  lv_label_set_text(names,
                    "PM1.0\nPM2.5\nPM4.0\nPM10\nCO2\nVOC index\nNOx index\n"
                    "Temperature\nHumidity\nSensor\nSerial\nSamples\n"
                    "Last error\nUptime\nHistory\nTime\nWi-Fi\nIP\nPower\nBattery\n"
                    "On battery");
  lv_obj_set_style_text_color(names, kMutedText, 0);
  lv_obj_set_style_text_font(names, &lv_font_montserrat_12, 0);
  lv_obj_align(names, LV_ALIGN_TOP_LEFT, 0, 22);

  detailValues = lv_label_create(details);
  lv_label_set_text(detailValues, "");
  lv_obj_set_style_text_font(detailValues, &lv_font_montserrat_12, 0);
  lv_obj_align(detailValues, LV_ALIGN_TOP_LEFT, 96, 22);
}

// Things that only change with settings: layout, tile order, the
// temperature unit.
void applySettings() {
  placeTiles();
  lv_label_set_text(tiles[static_cast<size_t>(Metric::Temp)].name, settings().useFahrenheit
                                           ? "Temp \xC2\xB0""F"
                                           : "Temp \xC2\xB0""C");
}

// Backlight: the day level, or the night level inside the night window
// (which may wrap past midnight). Needs the clock; without it, day level.
void updateBacklight() {
  const Settings& s = settings();
  uint8_t level = s.backlight;
  const time_t now = clockNow();
  if (s.nightDim && now != 0 && s.nightStartMin != s.nightEndMin) {
    tm local;
    localtime_r(&now, &local);
    const uint16_t minute = local.tm_hour * 60 + local.tm_min;
    const bool night = s.nightStartMin < s.nightEndMin
                           ? minute >= s.nightStartMin && minute < s.nightEndMin
                           : minute >= s.nightStartMin || minute < s.nightEndMin;
    if (night) level = s.nightBacklight;
  }
  // On battery, dim after a while without a touch; a touch restores it.
  if (powerSaving() && lv_display_get_inactive_time(nullptr) >= kBatteryDimAfterMs &&
      level > kBatteryDimLevel) {
    level = kBatteryDimLevel;
  }
  static int lastLevel = -1;
  if (level != lastLevel) {
    lastLevel = level;
    displaySetBrightness(level);
  }
}

// The header shows the time once SNTP has set the clock, and how to reach
// the setup page while the setup hotspot is up.
void updateTitle() {
  if (setupPending()) {
    lv_label_set_text_fmt(titleLabel, "Join %s", wifiSetupSsid());
  } else if (clockValid()) {
    char text[12];
    formatClock(text, sizeof text, clockNow());
    lv_label_set_text(titleLabel, text);
  } else {
    lv_label_set_text(titleLabel, "Air Quality");
  }
}

// Signal bands for the Wi-Fi icon, in dBm.
constexpr int kWifiFairDbm = -70;
constexpr int kWifiWeakDbm = -80;
// One RSSI reading swings a few dB, so the icon follows an average with this
// time constant, and changes band only once the average is this far past the
// edge it crosses. On a link sitting at -70 dBm the raw reading flipped the
// icon between white and yellow every refresh (2026-11-10).
constexpr float kWifiSmoothingS = 8.0f;
constexpr float kWifiHysteresisDb = 3.0f;
// A drop shorter than this keeps the icon's colour instead of flashing grey.
constexpr uint32_t kWifiDropGraceMs = 10000;

enum class Signal : uint8_t { Good, Fair, Weak };  // worse is larger

Signal plainSignal(float dbm) {
  return dbm >= kWifiFairDbm ? Signal::Good : dbm >= kWifiWeakDbm ? Signal::Fair : Signal::Weak;
}

// The band for dbm, but `was` holds until dbm is kWifiHysteresisDb past the
// edge being crossed: down at -73 / -83, back up at -67 / -77.
Signal signalFor(float dbm, Signal was) {
  const Signal worse = plainSignal(dbm + kWifiHysteresisDb);
  const Signal better = plainSignal(dbm - kWifiHysteresisDb);
  if (worse > was) return worse;
  if (better < was) return better;
  return was;
}

// Header Wi-Fi icon: white with a good signal, yellow/orange as it weakens,
// grey while disconnected or reconnecting, blue while the setup hotspot is
// up, hidden when no network is saved and no hotspot is up.
void updateWifi() {
  if (!wifiConfigured() && !wifiSetupActive()) {
    lv_obj_set_hidden(wifiIcon, true);
    return;
  }
  lv_obj_set_hidden(wifiIcon, false);

  static float avgDbm = NAN;  // NAN until a reading since the last join
  static Signal signal = Signal::Good;
  static uint32_t lastSampleMs = 0;
  static uint32_t lastJoinedMs = 0;
  static bool everJoined = false;
  const uint32_t now = millis();
  bool joined = false;  // connected, or dropped for less than the grace time
  if (wifiConnected()) {
    joined = true;
    everJoined = true;
    lastJoinedMs = now;
    const int rssi = wifiRssi();
    if (rssi < 0) {  // 0: no reading yet
      if (isnan(avgDbm)) {
        avgDbm = rssi;
        signal = plainSignal(avgDbm);
      } else {
        const float k = 1.0f - expf(-static_cast<float>(now - lastSampleMs) / (kWifiSmoothingS * 1000.0f));
        avgDbm += k * (rssi - avgDbm);
        signal = signalFor(avgDbm, signal);
      }
      lastSampleMs = now;
    }
  } else if (everJoined && now - lastJoinedMs < kWifiDropGraceMs) {
    joined = true;
  } else {
    avgDbm = NAN;  // the next join starts a fresh average
  }

  lv_color_t color = kMutedText;
  if (setupPending()) {
    color = lv_color_hex(0x58A6FF);  // blue: setup hotspot is up
  } else if (joined && !isnan(avgDbm)) {
    color = signal == Signal::Good   ? lv_color_white()
            : signal == Signal::Fair ? bandColor(Band::Moderate)
                                     : bandColor(Band::Poor);
  }
  lv_obj_set_style_text_color(wifiIcon, color, 0);
  const bool lit = joined || wifiSetupActive();
  lv_obj_set_style_opa(wifiIcon, lit ? LV_OPA_COVER : LV_OPA_50, 0);
}

// Header battery: while charging on USB the charge symbol, with the counted
// percent once there is one (the voltage alone reads high then; the word
// "Charging" does not fit beside a 12-hour clock and "Warming up", the time
// wrapped); otherwise a level symbol and percent. Hidden without a monitor,
// and while the setup hint needs the room.
void updateBattery() {
  const BatteryStatus b = batteryStatus();
  const bool shown = (b.monitor || powerSource() == PowerSource::Battery) && !setupPending();
  lv_obj_set_hidden(batteryLabel, !shown);
  if (!shown) return;
  const float pct = b.percent;
  if (b.charging) {
    if (isnan(pct)) {
      lv_label_set_text(batteryLabel, LV_SYMBOL_CHARGE);
    } else {
      lv_label_set_text_fmt(batteryLabel, LV_SYMBOL_CHARGE " %d%%", static_cast<int>(lroundf(pct)));
    }
    lv_obj_set_style_text_color(batteryLabel, lv_color_white(), 0);
    return;
  }
  const char* symbol = isnan(pct) || pct > 80 ? LV_SYMBOL_BATTERY_FULL
                       : pct > 55              ? LV_SYMBOL_BATTERY_3
                       : pct > 30              ? LV_SYMBOL_BATTERY_2
                       : pct > 10              ? LV_SYMBOL_BATTERY_1
                                               : LV_SYMBOL_BATTERY_EMPTY;
  if (isnan(pct)) {
    lv_label_set_text_fmt(batteryLabel, "%s --", symbol);
  } else {
    lv_label_set_text_fmt(batteryLabel, "%s %d%%", symbol, static_cast<int>(lroundf(pct)));
  }
  const lv_color_t color = isnan(pct) || pct > 20 ? lv_color_white()
                           : pct > 10             ? bandColor(Band::Poor)
                                                  : bandColor(Band::Bad);
  lv_obj_set_style_text_color(batteryLabel, color, 0);
}

void formatPower(char* out, size_t size, const BatteryStatus& b) {
  switch (powerSource()) {
    case PowerSource::Unknown: strlcpy(out, "USB (no battery monitor)", size); break;
    case PowerSource::Battery: strlcpy(out, "Battery, saving power", size); break;
    case PowerSource::Usb:
      if (b.charging) {
        snprintf(out, size, "USB, charging %.0f mA", -b.currentMa);
      } else {
        strlcpy(out, "USB", size);
      }
      break;
  }
}

void updateStatus(const SensorSnapshot& snap) {
  const bool stale = snap.readingAtMs != 0 &&
                     millis() - snap.readingAtMs > kStaleAfterMs;
  const char* text = stale ? "Stale" : sensorStateLabel(snap.state);
  Band band = Band::Unknown;
  if (stale || snap.state == SensorState::Error) {
    band = Band::Bad;
  } else if (snap.state == SensorState::Running) {
    band = Band::Good;
  } else if (snap.state == SensorState::WarmingUp) {
    band = Band::Moderate;
  }
  lv_label_set_text(statusText, text);
  lv_obj_set_style_bg_color(statusPill, bandColor(band), 0);
}

void updateDetails(const SensorSnapshot& snap) {
  const AirReading& r = snap.reading;
  char pm1[12], pm25[12], pm4[12], pm10[12], co2[12], voc[12], nox[12],
      tc[12], tf[12], rh[12];
  formatValue(pm1, sizeof pm1, r.pm1, 1);
  formatValue(pm25, sizeof pm25, r.pm25, 1);
  formatValue(pm4, sizeof pm4, r.pm4, 1);
  formatValue(pm10, sizeof pm10, r.pm10, 1);
  formatValue(co2, sizeof co2, r.co2, 0);
  formatValue(voc, sizeof voc, r.voc, 0);
  formatValue(nox, sizeof nox, r.nox, 0);
  formatValue(tc, sizeof tc, r.tempC, 1);
  formatValue(tf, sizeof tf, isnan(r.tempC) ? NAN : toF(r.tempC), 1);
  formatValue(rh, sizeof rh, r.rh, 1);

  const uint32_t up = millis() / 1000;
  char lastError[30];
  strlcpy(lastError, snap.lastError[0] ? snap.lastError : "none",
          sizeof lastError);

  char history[40];
  const uint32_t savedAt = historyLastSaveMs();
  if (savedAt == 0) {
    snprintf(history, sizeof history, "%s, not saved yet", historyStatus());
  } else {
    snprintf(history, sizeof history, "%s, saved %lus ago", historyStatus(),
             static_cast<unsigned long>((millis() - savedAt) / 1000));
  }

  char clock[28], wifi[32], ip[16];
  formatDateTime(clock, sizeof clock);
  formatWifiStatus(wifi, sizeof wifi);
  formatIp(ip, sizeof ip);

  const BatteryStatus b = batteryStatus();
  char power[32], battery[32] = "--", onBattery[40] = "--";
  formatPower(power, sizeof power, b);
  if (b.monitor) {
    char level[12] = "charging";
    if (!isnan(b.percent) || !b.charging) formatValue(level, sizeof level, b.percent, 0);
    snprintf(battery, sizeof battery, "%.2f V  %s%s  %.0f mA %s", b.volts, level,
             isnan(b.percent) ? "" : "%", fabsf(b.currentMa), b.currentMa >= 0 ? "out" : "in");
  }
  if (powerSource() == PowerSource::Battery && b.monitor) {
    snprintf(onBattery, sizeof onBattery, "%luh %02lum, %.0f mAh, ~%.0f h left",
             static_cast<unsigned long>(b.onBatteryS / 3600),
             static_cast<unsigned long>(b.onBatteryS / 60 % 60), b.mAhUsed, b.hoursLeft);
  }

  lv_label_set_text_fmt(
      detailValues,
      "%s ug/m3\n%s ug/m3\n%s ug/m3\n%s ug/m3\n%s ppm\n%s\n%s\n"
      "%s \xC2\xB0""C / %s \xC2\xB0""F\n%s %%\n%s\n%s\n%lu  (%lu errors)\n"
      "%s\n%luh %02lum %02lus\n%s\n%s\n%s\n%s\n%s\n%s\n%s",
      pm1, pm25, pm4, pm10, co2, voc, nox, tc, tf, rh,
      sensorStateLabel(snap.state), snap.serial[0] ? snap.serial : "--",
      static_cast<unsigned long>(snap.samples),
      static_cast<unsigned long>(snap.errors), lastError,
      static_cast<unsigned long>(up / 3600),
      static_cast<unsigned long>(up / 60 % 60),
      static_cast<unsigned long>(up % 60), history, clock, wifi, ip, power, battery,
      onBattery);
}

}  // namespace

void uiBegin() {
  buildDashboard();
  buildDetails();
  trendBuild(dashboard);
  calibrateBuild(details);
  wifiSetupBuild(dashboard);
  applySettings();
  lv_screen_load(dashboard);
#ifdef WIFI_SETUP_AT_BOOT  // -D build flag: layout checks via /api/screen.bmp
  wifiSetupOpen();
#endif
}

void uiUpdate(const SensorSnapshot& snap) {
  static uint32_t appliedVersion = 0;
  if (appliedVersion != settingsVersion()) {
    appliedVersion = settingsVersion();
    applySettings();
  }
  const Settings& s = settings();
  const AirReading& r = snap.reading;
  for (size_t m = 0; m < kAirMetricCount; m++) {
    const float v = metricValue(r, static_cast<Metric>(m));
    const Band band = bandFor(v, s.limits[m]);
    setTile(tiles[m], v, kTileDecimals[m], band, band == Band::Unknown ? "" : bandLabel(band));
  }

  // Comfort is judged in degC / %RH; only the shown number follows the unit.
  const size_t temp = static_cast<size_t>(Metric::Temp);
  const size_t rh = static_cast<size_t>(Metric::Rh);
  const float shownTemp =
      s.useFahrenheit && !isnan(r.tempC) ? toF(r.tempC) : r.tempC;
  const Comfort tempComfort = comfortFor(r.tempC, s.tempComfortC);
  const Comfort rhComfort = comfortFor(r.rh, s.humidityComfort);
  setTile(tiles[temp], shownTemp, kTileDecimals[temp], comfortBand(tempComfort),
          temperatureLabel(tempComfort));
  setTile(tiles[rh], r.rh, kTileDecimals[rh], comfortBand(rhComfort), humidityLabel(rhComfort));

  updateBacklight();
  updateTitle();
  updateWifi();
  updateBattery();
  updateStatus(snap);
  updateDetails(snap);
  trendRefresh();
  calibrateRefresh(snap);
  wifiSetupRefresh();
}
