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

// Panel sleep (ST7789 SLPIN / SLPOUT): saves the panel's own few mA. Turn the
// backlight off first; the picture is kept and comes back on wake.
void displaySetSleep(bool sleep);

// Before deep sleep (poweroff.h): backlight off and its pin held low, which
// the chip keeps through the sleep and the wake-up checks (a pin that is not
// held floats). displayBegin() lets go of it again.
void displayPrepareDeepSleep();
