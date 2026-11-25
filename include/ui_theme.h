#pragma once

// Colors and small LVGL helpers shared by the dashboard, details and trend
// screens.

#include <lvgl.h>

#include "aq_bands.h"

const lv_color_t kScreenBg = lv_color_hex(0x0E1116);
const lv_color_t kTileBg = lv_color_hex(0x1C2128);
const lv_color_t kGridLine = lv_color_hex(0x30363D);
const lv_color_t kMutedText = lv_color_hex(0x9AA4AF);
const lv_color_t kWifiBarOff = lv_color_hex(0x484F58);  // unlit piece of the Wi-Fi icon
// Dashboard tile names ("CO2 ppm"): kMutedText was hard to read from more
// than ~18 inches away (operator, 2026-11-23). Still a step below the
// white values.
const lv_color_t kTileNameText = lv_color_hex(0xDDE3E9);

inline lv_color_t bandColor(Band band) {
  switch (band) {
    case Band::Good: return lv_color_hex(0x2EA043);
    case Band::Moderate: return lv_color_hex(0xD4A72C);
    case Band::Poor: return lv_color_hex(0xE8710A);
    case Band::Bad: return lv_color_hex(0xDA3633);
    default: return lv_color_hex(0x484F58);
  }
}

// A Bad tile is filled with this rather than tinted like the other bands:
// at the tint's strength red came out a dark maroon that was easy to miss
// (operator, 2026-11-24). White on it is 4.9:1. The border is lighter, or
// it would vanish into the fill.
const lv_color_t kBadFill = lv_color_hex(0xDC1F1F);
const lv_color_t kBadBorder = lv_color_hex(0xFF8A80);

// A full screen with the app's background and white text.
inline lv_obj_t* uiScreen() {
  lv_obj_t* scr = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(scr, kScreenBg, 0);
  lv_obj_set_style_text_color(scr, lv_color_white(), 0);
  lv_obj_set_style_pad_all(scr, 6, 0);
  return scr;
}

// A plain layout container: no background, no scrolling, and not
// clickable, so a tap falls through to the screen.
inline lv_obj_t* uiContainer(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_clickable(obj, false);
  lv_obj_set_scrollable(obj, false);
  return obj;
}
