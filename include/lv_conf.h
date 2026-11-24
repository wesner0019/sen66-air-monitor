// LVGL 9 configuration. Only settings that differ from LVGL's defaults
// (lv_conf_internal.h) are listed; everything else falls back to those.
// Found via -D LV_CONF_INCLUDE_SIMPLE in platformio.ini.

#ifndef LV_CONF_H
#define LV_CONF_H

// LVGL 9.6 replaced LV_COLOR_DEPTH with this.
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565

// Use the toolchain's malloc/string/printf instead of LVGL's built-in pool:
// heap is not capped at a fixed size, and printf handles %f.
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

// lv_timer_handler() is only ever called from loop().
#define LV_USE_OS LV_OS_NONE

#define LV_USE_LOG 0

// Fonts used by ui.cpp. Built-in Montserrat covers ASCII + degree sign.
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_40 1  // the Large layout's big tile name
#define LV_FONT_DEFAULT &lv_font_montserrat_14

// The Wi-Fi setup screen's "join SEN66-Setup" code.
#define LV_USE_QRCODE 1

// /api/screen.bmp renders the current screen for the web server.
#define LV_USE_SNAPSHOT 1

#endif  // LV_CONF_H
