// Screens:
//   dashboard - Full layout: 3x3 tiles (CO2, PM1, PM2.5 / PM4, PM10, VOC /
//               NOx, temperature, humidity), each tinted by its air-quality
//               band or comfort level. Large layout: the first tile of the
//               tileOrder setting across the screen in big type, the next
//               three under it. Hold a tile in Full for the chooser (which
//               of Large's four spots it takes); in Large, hold to swap or
//               step the big one. Yellow, orange and red readings go ahead
//               of that layout until they are good again (large_alerts.h).
//               Swipe
//               left or right to switch layouts (saved, like the web page's
//               Layout tab). Tap a tile for its
//               trend chart (trend.cpp); tap anywhere else for
//               details (the header, while the setup hotspot is up: Wi-Fi
//               setup, wifisetup.cpp). Hold the header 2 s to turn the
//               monitor off (poweroff.h), after a confirm.
//   details   - every SEN66 output plus sensor health; tap to go back.
//
// Layout uses LVGL grid/flex, so it follows the display rotation without
// hard-coded coordinates. The built-in fonts have no "u" micro sign or
// superscript 3, hence "ug/m3".

#include <Arduino.h>
#include <lvgl.h>
#include <math.h>

#include <utility>

#include "ui.h"

#include "aq_bands.h"
#include "calibrate.h"
#include "config.h"
#include "display.h"
#include "history.h"
#include "large_alerts.h"
#include "net_time.h"
#include "ota.h"
#include "power.h"
#include "poweroff.h"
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
  lv_obj_t* unit;  // after the name; only on the Large layout's big tile
  bool big = false;
  Band band = Band::Unknown;  // as last painted (paintTile())
};

// One per Metric, indexed by Metric; where each sits in the grid is the
// tileOrder setting (placeTiles()).
Tile tiles[kMetricCount];
// Small tiles: name and unit together ("Temp" gets its unit in tileName()).
const char* const kTileNames[] = {"CO2 ppm",   "PM1.0 ug/m3", "PM2.5 ug/m3",
                                  "PM4.0 ug/m3", "PM10 ug/m3", "VOC index",
                                  "NOx index", "Temp",        "Humidity %"};
// The big tile: the name, with the unit in its own label after it.
// "Temperature" + "°F" is 13 px wider than the tile at these sizes.
const char* const kBigNames[] = {"CO2",       "PM1.0",     "PM2.5", "PM4.0",   "PM10",
                                 "VOC index", "NOx index", "Temp",  "Humidity"};
const char* const kUnits[] = {"ppm", "ug/m3", "ug/m3", "ug/m3", "ug/m3", "", "", "", "%"};
const int kTileDecimals[] = {0, 1, 1, 1, 1, 0, 0, 1, 0};
static_assert(sizeof kTileNames / sizeof *kTileNames == kMetricCount, "one name per Metric");
static_assert(sizeof kBigNames / sizeof *kBigNames == kMetricCount, "one name per Metric");
static_assert(sizeof kUnits / sizeof *kUnits == kMetricCount, "one unit per Metric");
static_assert(sizeof kTileDecimals / sizeof *kTileDecimals == kMetricCount,
              "one entry per Metric");
constexpr const char* kDegF = "\xC2\xB0""F";
constexpr const char* kDegC = "\xC2\xB0""C";
constexpr int kGridColumns = 3;
// What is on the dashboard now, position -> Metric: the tileOrder setting,
// in Large with problem readings ahead of it. Set by placeTiles().
uint8_t shownOrder[kMetricCount];
lv_obj_t* dashboard;
lv_obj_t* tileGrid;
lv_obj_t* details;
lv_obj_t* titleLabel;  // "Air Quality" until the clock is set, then the time
lv_obj_t* wifiIcon;  // drawWifiIcon(); hidden when Wi-Fi is not configured
lv_obj_t* updatePanel;  // over every screen while an update installs
lv_obj_t* updateLabel;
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

void onTileHold(lv_event_t* e);

// Makes a tile open its metric's trend chart (and, in Large, respond to a
// press and hold). Clicks on a clickable tile do not bubble, so the
// screen's "details" tap does not also fire.
void linkTrend(Tile& t, Metric metric) {
  lv_obj_set_clickable(t.box, true);
  lv_obj_add_event_cb(t.box, onTileTap, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<uintptr_t>(metric)));
  lv_obj_add_event_cb(t.box, onTileHold, LV_EVENT_LONG_PRESSED,
                      reinterpret_cast<void*>(static_cast<uintptr_t>(metric)));
  // Feedback while the finger is down; setTile() only styles the default
  // state, so this survives updates.
  lv_obj_set_style_border_color(t.box, lv_color_white(), LV_STATE_PRESSED);
}

// Name top left, value below it. At 3x3 a tile is ~61 px tall, which leaves
// no room for a band label under the value: the tint and border carry it,
// on the big tile too. Its grid cell is set by placeTiles().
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

  t.unit = lv_label_create(t.box);
  lv_label_set_text(t.unit, "");
  lv_obj_set_style_text_font(t.unit, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(t.unit, kTileNameText, 0);
  lv_obj_set_hidden(t.unit, true);
  return t;
}

const char* tileName(Metric metric, bool big) {
  if (metric == Metric::Temp && !big) {
    return settings().useFahrenheit ? "Temp \xC2\xB0""F" : "Temp \xC2\xB0""C";
  }
  return (big ? kBigNames : kTileNames)[static_cast<size_t>(metric)];
}

const char* tileUnit(Metric metric) {
  if (metric == Metric::Temp) return settings().useFahrenheit ? kDegF : kDegC;
  return kUnits[static_cast<size_t>(metric)];
}

// Width in px of a one-line UTF-8 text (2-byte sequences at most: the
// degree sign) without LVGL's private text helpers.
int32_t textWidth(const char* text, const lv_font_t* font) {
  int32_t width = 0;
  for (const char* p = text; *p;) {
    uint32_t c = static_cast<uint8_t>(*p++);
    if ((c & 0xE0) == 0xC0 && (*p & 0xC0) == 0x80) {
      c = (c & 0x1F) << 6 | (static_cast<uint8_t>(*p++) & 0x3F);
    }
    width += lv_font_get_glyph_width(font, c, 0);
  }
  return width;
}

// Colors for the tile's band and size. Bad is a solid red; the others are a
// tint, not a fill, so the text stays readable on every one of them, yellow
// included.
void paintTile(Tile& t) {
  const bool bad = t.band == Band::Bad;
  const lv_color_t color = bandColor(t.band);
  lv_obj_set_style_border_color(t.box, bad ? kBadBorder : color, 0);
  lv_obj_set_style_bg_color(t.box,
                            bad                          ? kBadFill
                            : t.band == Band::Unknown ? kTileBg
                                                         : lv_color_mix(color, kTileBg, 70),
                            0);
  lv_obj_set_style_text_color(t.name, bad || t.big ? lv_color_white() : kTileNameText, 0);
  lv_obj_set_style_text_color(t.unit, bad ? lv_color_white() : kTileNameText, 0);
}

// Small: a 3x3 cell or one of the three under the big tile. Big: the Large
// layout's top tile (308 x 132 px): the name top left in 40 px white with
// the unit after it in 28 px on the same baseline, and the value centered
// under them in the 88 px digit font (65 px tall digits). Widest line,
// "Humidity %" / "PM2.5 ug/m3": ~225 of the 292 px.
void styleTile(Tile& t, Metric metric, bool big) {
  const char* name = tileName(metric, big);
  t.big = big;
  paintTile(t);
  lv_label_set_text(t.name, name);
  lv_obj_set_style_pad_all(t.box, big ? 6 : 5, 0);
  lv_obj_set_style_text_font(t.name, big ? &lv_font_montserrat_40 : &lv_font_montserrat_12, 0);
  if (!big) {
    lv_obj_align(t.name, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_hidden(t.unit, true);
    lv_obj_set_style_text_font(t.value, &lv_font_montserrat_28, 0);
    lv_obj_align(t.value, LV_ALIGN_BOTTOM_MID, 0, 3);
    return;
  }
  // 40 px Montserrat has 8 px of empty line above its capitals, hence -5.
  // Its baseline is then at 44 - 8 - 5 = 31; the 28 px unit (line 30, base
  // 5) sits on it with its top at 31 - 25 = 6.
  constexpr int32_t kNameX = 2, kNameY = -5, kUnitY = 6, kGap = 8;
  lv_obj_align(t.name, LV_ALIGN_TOP_LEFT, kNameX, kNameY);
  const char* unit = tileUnit(metric);
  lv_label_set_text(t.unit, unit);
  lv_obj_set_hidden(t.unit, unit[0] == '\0');
  lv_obj_align(t.unit, LV_ALIGN_TOP_LEFT, kNameX + textWidth(name, &lv_font_montserrat_40) + kGap,
               kUnitY);
  // Centered in the 77 px under the name's line (68 px tall label).
  lv_obj_set_style_text_font(t.value, &font_reading_88, 0);
  lv_obj_align(t.value, LV_ALIGN_BOTTOM_MID, 0, -3);
}

void setTile(Tile& t, float value, int decimals, Band band) {
  char text[16];
  formatValue(text, sizeof text, value, decimals);
  if (strcmp(lv_label_get_text(t.value), text) != 0) lv_label_set_text(t.value, text);

  if (band != t.band) {
    t.band = band;
    paintTile(t);
  }
}

void onSwipe(lv_event_t* e);

// Header Wi-Fi icon: a wedge and two curved bars over it, lit from the bottom
// up with the signal like a phone's, the rest grey. Drawn here because the
// font's Wi-Fi symbol is one piece and can only be one color.
constexpr int32_t kWifiIconW = 26;
constexpr int32_t kWifiIconH = 20;
constexpr int kWifiBars = 3;
int wifiBarsLit = 0;
lv_color_t wifiLitColor = lv_color_white();

// Covers whatever screen is up while an update downloads and the board
// restarts into it, and takes the touches meanwhile.
void buildUpdatePanel() {
  updatePanel = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(updatePanel);
  lv_obj_set_size(updatePanel, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(updatePanel, kScreenBg, 0);
  lv_obj_set_style_bg_opa(updatePanel, LV_OPA_COVER, 0);
  lv_obj_set_clickable(updatePanel, true);
  lv_obj_set_hidden(updatePanel, true);
  updateLabel = lv_label_create(updatePanel);
  lv_obj_set_width(updateLabel, lv_pct(92));
  lv_label_set_long_mode(updateLabel, LV_LABEL_LONG_MODE_WRAP);  // long development versions
  lv_obj_set_style_text_font(updateLabel, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(updateLabel, lv_color_white(), 0);
  lv_obj_set_style_text_align(updateLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(updateLabel);
}

bool updateInstalling(const OtaStatus& o) {
  return o.phase == OtaPhase::Downloading || o.phase == OtaPhase::Restarting;
}

// --- Turning off: hold the dashboard's top bar, then confirm (poweroff.h) ---

constexpr uint32_t kOffHoldMs = 2000;
constexpr uint32_t kOffHintMs = 500;  // the title says "Hold to turn off" from here
#ifdef OFF_PANEL_AT_BOOT  // -D build flag: the question stays up for /api/screen.bmp
constexpr uint32_t kOffConfirmMs = UINT32_MAX;
#else
constexpr uint32_t kOffConfirmMs = 20000;  // an unanswered question goes away
#endif
lv_obj_t* offPanel;  // over every screen, like the update panel
lv_obj_t* offTitle;
lv_obj_t* offText;
lv_obj_t* offButtons;
lv_obj_t* offYes;
lv_obj_t* offNoText;
uint32_t offShownAt = 0;
uint32_t holdStart = 0;
bool holding = false;   // the bar is held past kOffHintMs right now
bool heldLong = false;  // this press got that far: its release is not a tap

void updateTitle();

bool offPanelShown() { return !lv_obj_is_hidden(offPanel); }

void closeOffPanel() { lv_obj_set_hidden(offPanel, true); }

void openOffPanel() {
  const char* blocked = powerOffBlocked();
  lv_obj_set_hidden(offText, false);
  lv_obj_set_hidden(offButtons, false);
  lv_obj_set_hidden(offYes, blocked != nullptr);
  if (blocked) {
    lv_label_set_text(offTitle, "Not now");
    lv_label_set_text_fmt(offText, "It cannot turn off while %s.", blocked);
    lv_label_set_text(offNoText, "OK");
  } else {
    lv_label_set_text(offTitle, "Turn off?");
    lv_label_set_text(offText,
                      powerOffNeedsRst()
                          ? "The sensor and screen stop. Press RST to turn it back on."
                          : "The sensor and screen stop. It turns back on the next time USB "
                            "is plugged in (within 30 s), or with RST.");
    lv_label_set_text(offNoText, "Cancel");
  }
  offShownAt = millis();
  lv_obj_set_hidden(offPanel, false);
}

void showTurningOff() {
  if (offPanelShown() && lv_obj_is_hidden(offButtons)) return;  // already
  lv_label_set_text(offTitle, "Turning off...");
  lv_obj_set_hidden(offText, true);
  lv_obj_set_hidden(offButtons, true);
  lv_obj_set_hidden(offPanel, false);
}

void onOffYes(lv_event_t*) {
  if (powerOffRequest()) {
    showTurningOff();
  } else {
    openOffPanel();  // an update started meanwhile: say why not
  }
}

lv_obj_t* makeOffButton(lv_obj_t* parent, const char* text, lv_color_t bg, lv_event_cb_t cb,
                        lv_obj_t** label) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_set_size(button, 132, 46);
  lv_obj_set_style_bg_color(button, bg, 0);
  lv_obj_set_style_border_color(button, kMutedText, 0);
  lv_obj_set_style_border_width(button, 1, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* caption = lv_label_create(button);
  lv_label_set_text(caption, text);
  lv_obj_set_style_text_font(caption, &lv_font_montserrat_20, 0);
  lv_obj_center(caption);
  if (label) *label = caption;
  return button;
}

void buildOffPanel() {
  offPanel = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(offPanel);
  lv_obj_set_size(offPanel, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(offPanel, kScreenBg, 0);
  lv_obj_set_style_bg_opa(offPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(offPanel, lv_color_white(), 0);
  lv_obj_set_style_pad_all(offPanel, 16, 0);
  lv_obj_set_style_pad_row(offPanel, 16, 0);
  lv_obj_set_flex_flow(offPanel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(offPanel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_scrollable(offPanel, false);
  lv_obj_set_clickable(offPanel, true);  // takes the touches meanwhile
  lv_obj_set_hidden(offPanel, true);

  offTitle = lv_label_create(offPanel);
  lv_obj_set_style_text_font(offTitle, &lv_font_montserrat_28, 0);

  offText = lv_label_create(offPanel);
  lv_obj_set_width(offText, lv_pct(100));
  lv_label_set_long_mode(offText, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_font(offText, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(offText, kTileNameText, 0);
  lv_obj_set_style_text_align(offText, LV_TEXT_ALIGN_CENTER, 0);

  offButtons = uiContainer(offPanel);
  lv_obj_set_size(offButtons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(offButtons, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(offButtons, 16, 0);
  makeOffButton(offButtons, "Cancel", kTileBg, [](lv_event_t*) { closeOffPanel(); }, &offNoText);
  offYes = makeOffButton(offButtons, "Turn off", kBadFill, onOffYes, nullptr);
}

// The dashboard's top bar: a tap opens details (or Wi-Fi setup, as the
// title says); held, it says "Hold to turn off" after kOffHintMs and asks
// to turn off at kOffHoldMs. A hold let go before that does nothing.
void onHeaderEvent(lv_event_t* e) {
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
      holdStart = lv_tick_get();
      holding = heldLong = false;
      break;
    case LV_EVENT_PRESSING: {
      const uint32_t held = lv_tick_elaps(holdStart);
      if (!holding && held >= kOffHintMs) {
        holding = heldLong = true;
        updateTitle();
      }
      if (held >= kOffHoldMs) {
        if (lv_indev_t* indev = lv_indev_active()) lv_indev_wait_release(indev);
        holding = false;
        updateTitle();
        openOffPanel();
      }
      break;
    }
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
      if (holding) {
        holding = false;
        updateTitle();
      }
      break;
    case LV_EVENT_CLICKED:
      if (!heldLong) onTitleTap(e);
      break;
    default:
      break;
  }
}

// Every uiUpdate(): "Turning off" when asked from the web page too, and the
// question goes away unanswered or when an update starts.
void updateOffPanel(const OtaStatus& o) {
#ifdef OFF_PANEL_AT_BOOT  // here, not in uiBegin(): it asks otaStatus(), set up after the UI
  static bool opened = false;
  if (!opened) {
    opened = true;
    openOffPanel();
  }
#endif
  if (powerOffRequested()) {
    showTurningOff();
  } else if (offPanelShown() &&
             (millis() - offShownAt >= kOffConfirmMs || updateInstalling(o))) {
    closeOffPanel();
  }
}

void updateUpdatePanel() {
  const OtaStatus o = otaStatus();
  const bool show = updateInstalling(o);
  lv_obj_set_hidden(updatePanel, !show);
  if (!show) return;
  char text[64];
  if (o.phase == OtaPhase::Downloading) {
    snprintf(text, sizeof text, "Updating to\n%s\n%u%%", o.target, o.progress);
  } else {
    snprintf(text, sizeof text, "Restarting into\n%s", o.target);
  }
  if (strcmp(text, lv_label_get_text(updateLabel)) != 0) lv_label_set_text(updateLabel, text);
}

void drawWifiIcon(lv_event_t* e) {
  struct Piece {
    uint16_t radius;  // outer
    int32_t width;    // as thick as its radius: a wedge
  };
  static constexpr Piece kPieces[kWifiBars] = {{6, 6}, {12, 4}, {18, 4}};
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_current_target_obj(e), &area);
  lv_draw_arc_dsc_t arc;
  lv_draw_arc_dsc_init(&arc);
  arc.center.x = area.x1 + kWifiIconW / 2;
  arc.center.y = area.y1 + kWifiIconH - 1;
  arc.start_angle = 225;  // a quarter circle, straight up
  arc.end_angle = 315;
  for (int i = 0; i < kWifiBars; i++) {
    arc.radius = kPieces[i].radius;
    arc.width = kPieces[i].width;
    arc.color = i < wifiBarsLit ? wifiLitColor : kWifiBarOff;
    lv_draw_arc(lv_event_get_layer(e), &arc);
  }
}

void setWifiIcon(int bars, lv_color_t color) {
  if (bars == wifiBarsLit && lv_color_eq(color, wifiLitColor)) return;
  wifiBarsLit = bars;
  wifiLitColor = color;
  lv_obj_invalidate(wifiIcon);
}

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

  // The whole bar takes touches (its parts are not clickable, so they fall
  // through to it): a tap is the title's, a 2 s hold turns the monitor off.
  lv_obj_set_clickable(header, true);
  lv_obj_add_event_cb(header, onHeaderEvent, LV_EVENT_ALL, nullptr);

  titleLabel = lv_label_create(header);
  lv_label_set_text(titleLabel, "Air Quality");
  lv_obj_set_style_text_font(titleLabel, &lv_font_montserrat_20, 0);
  lv_obj_set_flex_grow(titleLabel, 1);
  lv_label_set_long_mode(titleLabel, LV_LABEL_LONG_DOT);  // never a 2nd line

  wifiIcon = uiContainer(header);
  lv_obj_set_size(wifiIcon, kWifiIconW, kWifiIconH);
  lv_obj_add_event_cb(wifiIcon, drawWifiIcon, LV_EVENT_DRAW_MAIN, nullptr);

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

// Puts each tile where its position says: in the tileOrder setting, or in
// Large that order with the problem readings first. Full: row by row in
// 3x3. Large: position 0 is the big tile across the top, 1-3 the row under
// it (58 px, about a 3x3 row), the rest hidden (a hidden child takes no
// grid cell).
void placeTiles() {
  // LVGL keeps pointers to these, hence static.
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                 LV_GRID_TEMPLATE_LAST};
  static const int32_t fullRows[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                     LV_GRID_TEMPLATE_LAST};
  static const int32_t largeRows[] = {LV_GRID_FR(1), 58, LV_GRID_TEMPLATE_LAST};
  const Settings& s = settings();
  const bool large = s.screenLayout == ScreenLayout::Large;
  lv_obj_set_grid_dsc_array(tileGrid, cols, large ? largeRows : fullRows);
  if (large) {
    largeAlertsOrder(s.tileOrder, shownOrder);
  } else {
    memcpy(shownOrder, s.tileOrder, sizeof shownOrder);
  }
  for (size_t pos = 0; pos < kMetricCount; pos++) {
    const Metric metric = static_cast<Metric>(shownOrder[pos]);
    Tile& t = tiles[shownOrder[pos]];
    const bool shown = !large || pos < kLargeLayoutTiles;
    lv_obj_set_hidden(t.box, !shown);
    styleTile(t, metric, large && pos == 0);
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

// Saves a layout or order change made on the screen and shows it at once,
// not at the next uiUpdate().
void saveFromScreen(const Settings& next) {
  char error[64];
  if (settingsUpdate(next, error, sizeof error)) {
    placeTiles();
  } else {
    Serial.printf("[ui] layout not saved: %s\n", error);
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
  saveFromScreen(next);
}

// --- Chooser: where a reading held in Full goes in Large -----------------
//
// Its own screen: "Show CO2 in:" over a map of the Large layout (big
// spot on top, three under it), each spot naming the reading there now.
// Tapping a spot swaps the held reading with that one (so nothing else in
// the order moves) and shows Large. Cancel, or a tap on empty space, goes
// back unchanged.

lv_obj_t* chooser;
lv_obj_t* chooserTitle;
lv_obj_t* spots[kLargeLayoutTiles];
lv_obj_t* spotNames[kLargeLayoutTiles];
uint8_t chooserMetric;
const lv_color_t kChooserAccent = lv_color_hex(0x58A6FF);

void onChooserBack(lv_event_t*) { lv_screen_load(dashboard); }

void onSpotTap(lv_event_t* e) {
  const size_t target = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  Settings next = settings();
  uint8_t* order = next.tileOrder;
  size_t held = 0;
  while (held < kMetricCount && order[held] != chooserMetric) held++;
  if (held < kMetricCount) std::swap(order[target], order[held]);
  next.screenLayout = ScreenLayout::Large;
  largeAlertsDismiss();  // show what was just chosen
  lv_screen_load(dashboard);
  saveFromScreen(next);
}

void buildChooser() {
  chooser = uiScreen();
  lv_obj_set_scrollable(chooser, false);
  lv_obj_add_event_cb(chooser, onChooserBack, LV_EVENT_CLICKED, nullptr);
  lv_obj_set_flex_flow(chooser, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(chooser, 6, 0);

  lv_obj_t* header = uiContainer(chooser);
  lv_obj_set_size(header, lv_pct(100), 30);
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(header, 6, 0);
  chooserTitle = lv_label_create(header);
  lv_obj_set_style_text_font(chooserTitle, &lv_font_montserrat_20, 0);
  lv_obj_set_flex_grow(chooserTitle, 1);
  lv_obj_set_height(chooserTitle, 24);  // fixed, so LONG_DOT cuts instead of wrapping
  lv_label_set_long_mode(chooserTitle, LV_LABEL_LONG_DOT);

  // A real button: its click does not bubble to the screen's "cancel".
  lv_obj_t* cancel = lv_button_create(header);
  lv_obj_set_style_bg_color(cancel, kTileBg, 0);
  lv_obj_set_style_border_color(cancel, kMutedText, 0);
  lv_obj_set_style_border_width(cancel, 1, 0);
  lv_obj_set_style_shadow_width(cancel, 0, 0);
  lv_obj_set_style_pad_hor(cancel, 12, 0);
  lv_obj_set_style_pad_ver(cancel, 6, 0);
  lv_obj_add_event_cb(cancel, onChooserBack, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* cancelText = lv_label_create(cancel);
  lv_label_set_text(cancelText, "Cancel");
  lv_obj_set_style_text_font(cancelText, &lv_font_montserrat_14, 0);

  // The same shape as the Large dashboard, a little squashed.
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                 LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {LV_GRID_FR(3), LV_GRID_FR(2), LV_GRID_TEMPLATE_LAST};
  lv_obj_t* map = uiContainer(chooser);
  lv_obj_set_width(map, lv_pct(100));
  lv_obj_set_flex_grow(map, 1);
  lv_obj_set_grid_dsc_array(map, cols, rows);
  lv_obj_set_style_pad_column(map, 6, 0);
  lv_obj_set_style_pad_row(map, 6, 0);
  for (size_t p = 0; p < kLargeLayoutTiles; p++) {
    lv_obj_t* spot = lv_obj_create(map);
    lv_obj_set_scrollable(spot, false);
    lv_obj_set_style_bg_color(spot, kTileBg, 0);
    lv_obj_set_style_text_color(spot, lv_color_white(), 0);
    lv_obj_set_style_border_width(spot, 2, 0);
    lv_obj_set_style_border_color(spot, kGridLine, 0);
    lv_obj_set_style_border_color(spot, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_radius(spot, 8, 0);
    lv_obj_set_style_pad_all(spot, 4, 0);
    lv_obj_add_event_cb(spot, onSpotTap, LV_EVENT_CLICKED, reinterpret_cast<void*>(p));
    if (p == 0) {
      lv_obj_set_grid_cell(spot, LV_GRID_ALIGN_STRETCH, 0, kGridColumns, LV_GRID_ALIGN_STRETCH, 0, 1);
    } else {
      lv_obj_set_grid_cell(spot, LV_GRID_ALIGN_STRETCH, p - 1, 1, LV_GRID_ALIGN_STRETCH, 1, 1);
    }
    lv_obj_t* name = lv_label_create(spot);
    lv_obj_set_width(name, lv_pct(100));
    lv_label_set_long_mode(name, LV_LABEL_LONG_WRAP);  // "VOC index" takes 2 lines
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(name, p == 0 ? &lv_font_montserrat_28 : &lv_font_montserrat_20, 0);
    lv_obj_center(name);
    spots[p] = spot;
    spotNames[p] = name;
  }
}

void openChooser(uint8_t metric) {
  chooserMetric = metric;
  lv_label_set_text_fmt(chooserTitle, "Show %s in:", kBigNames[metric]);
  const uint8_t* order = settings().tileOrder;
  for (size_t p = 0; p < kLargeLayoutTiles; p++) {
    lv_label_set_text(spotNames[p], kBigNames[order[p]]);
    // The spot it already has, if any, is outlined.
    const bool here = order[p] == metric;
    lv_obj_set_style_border_color(spots[p], here ? kChooserAccent : kGridLine, 0);
    lv_obj_set_style_text_color(spotNames[p], here ? kChooserAccent : lv_color_white(), 0);
  }
  lv_screen_load(chooser);
}

size_t positionOf(const uint8_t* order, uint8_t metric) {
  size_t pos = 0;
  while (pos < kMetricCount && order[pos] != metric) pos++;
  return pos;
}

// Press and hold (LVGL's long press, 400 ms):
// - Full: opens the chooser for that reading. Every reading can be put in
//   any of Large's four spots this way.
// - Large, a small tile: it swaps places with the big one.
// - Large, the big tile: steps to the next reading not on the screen
//   (positions 0 and 4..8 rotate, so six holds come back round). While
//   problem readings have changed what is shown, it instead brings the
//   saved layout back.
// Either hold in Large dismisses the problem readings showing now
// (large_alerts.h), or they would cover up the choice. Like a swipe, the rest of the touch is dropped so the release does not
// also open the trend chart (or, for the chooser, tap the spot that
// appears under the finger: LVGL ignores a press it is waiting out).
void onTileHold(lv_event_t* e) {
  const auto metric = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
  Settings next = settings();
  uint8_t* order = next.tileOrder;
  const bool large = next.screenLayout == ScreenLayout::Large;
  const size_t shownAt = positionOf(shownOrder, metric);
  if (shownAt >= (large ? kLargeLayoutTiles : kMetricCount)) return;  // hidden
  if (lv_indev_t* indev = lv_indev_active()) lv_indev_wait_release(indev);
  if (!large) {
    openChooser(metric);
    return;
  }
  const bool overridden = memcmp(shownOrder, order, sizeof shownOrder) != 0;
  largeAlertsDismiss();
  if (shownAt == 0 && overridden) {
    placeTiles();
    return;
  }
  if (shownAt == 0) {
    const uint8_t big = order[0];
    order[0] = order[kLargeLayoutTiles];
    for (size_t i = kLargeLayoutTiles; i + 1 < kMetricCount; i++) order[i] = order[i + 1];
    order[kMetricCount - 1] = big;
  } else {
    std::swap(order[0], order[positionOf(order, metric)]);
  }
  saveFromScreen(next);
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
                    "On battery\nFirmware");
  lv_obj_set_style_text_color(names, kMutedText, 0);
  lv_obj_set_style_text_font(names, &lv_font_montserrat_12, 0);
  lv_obj_align(names, LV_ALIGN_TOP_LEFT, 0, 22);

  detailValues = lv_label_create(details);
  lv_label_set_text(detailValues, "");
  lv_obj_set_style_text_font(detailValues, &lv_font_montserrat_12, 0);
  lv_obj_align(detailValues, LV_ALIGN_TOP_LEFT, 96, 22);
}

// Things that only change with settings: layout, tile order, the
// temperature unit (placeTiles() sets every name and unit).
void applySettings() { placeTiles(); }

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
  // An install someone started (Install now, a push) shows at the day level
  // even at night; the 3-5 AM automatic one stays dim.
  const OtaStatus o = otaStatus();
  if (updateInstalling(o) && o.byHand && level < s.backlight) level = s.backlight;
  static int lastLevel = -1;
  if (level != lastLevel) {
    lastLevel = level;
    displaySetBrightness(level);
  }
}

// The header shows the time once SNTP has set the clock, and how to reach
// the setup page while the setup hotspot is up.
void updateTitle() {
  if (holding) {
    lv_label_set_text(titleLabel, "Hold to turn off");
  } else if (setupPending()) {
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
// A drop shorter than this keeps the icon's bars instead of flashing grey.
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

// Header Wi-Fi icon: 3 white bars with a good signal, 2 fair, 1 weak; all grey
// while disconnected or reconnecting, all blue while the setup hotspot is up,
// hidden when no network is saved and no hotspot is up.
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

  if (setupPending()) {
    setWifiIcon(kWifiBars, lv_color_hex(0x58A6FF));  // blue: setup hotspot is up
  } else if (joined && !isnan(avgDbm)) {
    setWifiIcon(signal == Signal::Good ? 3 : signal == Signal::Fair ? 2 : 1,
                lv_color_white());
  } else {
    setWifiIcon(0, lv_color_white());
  }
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

  const OtaStatus ota = otaStatus();
  char firmware[64];
  snprintf(firmware, sizeof firmware, "%s%s%s%s", ota.version,
           ota.available ? "  (" : "", ota.available ? ota.latest : "",
           ota.available ? " available)" : "");

  lv_label_set_text_fmt(
      detailValues,
      "%s ug/m3\n%s ug/m3\n%s ug/m3\n%s ug/m3\n%s ppm\n%s\n%s\n"
      "%s \xC2\xB0""C / %s \xC2\xB0""F\n%s %%\n%s\n%s\n%lu  (%lu errors)\n"
      "%s\n%luh %02lum %02lus\n%s\n%s\n%s\n%s\n%s\n%s\n%s\n%s",
      pm1, pm25, pm4, pm10, co2, voc, nox, tc, tf, rh,
      sensorStateLabel(snap.state), snap.serial[0] ? snap.serial : "--",
      static_cast<unsigned long>(snap.samples),
      static_cast<unsigned long>(snap.errors), lastError,
      static_cast<unsigned long>(up / 3600),
      static_cast<unsigned long>(up / 60 % 60),
      static_cast<unsigned long>(up % 60), history, clock, wifi, ip, power, battery,
      onBattery, firmware);
}

}  // namespace

void uiBegin() {
  buildDashboard();
  buildDetails();
  buildChooser();
  trendBuild(dashboard);
  calibrateBuild(details);
  wifiSetupBuild(dashboard);
  buildUpdatePanel();
  buildOffPanel();
  applySettings();
  lv_screen_load(dashboard);
#ifdef WIFI_SETUP_AT_BOOT  // -D build flag: layout checks via /api/screen.bmp
  wifiSetupOpen();
#endif
#ifdef LAYOUT_CHOOSER_AT_BOOT  // same, for the chooser (as if the 2nd tile were held)
  openChooser(settings().tileOrder[1]);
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
    setTile(tiles[m], v, kTileDecimals[m], bandFor(v, s.limits[m]));
  }

  // Comfort is judged in degC / %RH; only the shown number follows the unit.
  const size_t temp = static_cast<size_t>(Metric::Temp);
  const size_t rh = static_cast<size_t>(Metric::Rh);
  const float shownTemp =
      s.useFahrenheit && !isnan(r.tempC) ? toF(r.tempC) : r.tempC;
  setTile(tiles[temp], shownTemp, kTileDecimals[temp],
          comfortBand(comfortFor(r.tempC, s.tempComfortC)));
  setTile(tiles[rh], r.rh, kTileDecimals[rh], comfortBand(comfortFor(r.rh, s.humidityComfort)));

  if (snap.state == SensorState::Running) {
    Band bands[kMetricCount];
    for (size_t m = 0; m < kMetricCount; m++) bands[m] = tiles[m].band;
    largeAlertsUpdate(bands, millis());
    if (s.screenLayout == ScreenLayout::Large) {
      uint8_t order[kMetricCount];
      largeAlertsOrder(s.tileOrder, order);
      if (memcmp(order, shownOrder, sizeof order) != 0) placeTiles();
    }
  }

  updateBacklight();
  updateTitle();
  updateWifi();
  updateBattery();
  updateStatus(snap);
  updateDetails(snap);
  updateUpdatePanel();
  updateOffPanel(otaStatus());
  trendRefresh();
  calibrateRefresh(snap);
  wifiSetupRefresh();
}
