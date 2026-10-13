#pragma once

#include <stdint.h>

// Brings up the LCD (esp_lcd, ST7789T3), backlight, touch (CST816), and the
// LVGL display and input drivers on top of them. Call once from setup(),
// before uiBegin().
//
// Build flags for bring-up: -DDISPLAY_SELFTEST (red/green/blue at boot),
// -DTOUCH_DEBUG (corner targets, logs raw and mapped touch coordinates).
void displayBegin();

// Backlight PWM level, 0..255.
void displaySetBrightness(uint8_t level);
