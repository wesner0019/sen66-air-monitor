#pragma once

// Brings up the LCD (LovyanGFX), backlight, touch, and the LVGL display and
// input drivers on top of them. Call once from setup(), before uiBegin().
void displayBegin();

// Reads the panel's power state back ~5 s after boot and then every minute;
// logs it, and re-initializes the panel if it is not awake. Call from loop().
void displayCheck();
