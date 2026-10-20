#pragma once

// Waveshare ESP32-S3-Touch-LCD-2 (the "-C" SKU is the same PCB bundled with
// an OV5640 camera). All pins from Waveshare's schematic
// (ESP32-S3-Touch-LCD-2-SchDoc.pdf); see docs/HARDWARE.md for sources.

// --- SEN66 (own I2C controller, Wire1) --------------------------------------
// The onboard I2C bus (48/47) cannot be used: the QMI8658 IMU there has SA0
// tied to GND, which puts it at 0x6B, the SEN66's fixed address. GPIO21/16
// are the camera SCCB pair on the header; the board already has 4.7k
// pull-ups to 3V3 on them (R5/R4), which the SEN66 requires. Camera
// addresses (OV5640 0x3C, OV2640 0x30) do not collide if one is fitted.
#define PIN_SEN66_SDA 21
#define PIN_SEN66_SCL 16

// --- LCD: ST7789T3, 240x320 IPS, SPI2 (shared with the SD card) -------------
#define PIN_LCD_SCLK 39
#define PIN_LCD_MOSI 38
#define PIN_LCD_MISO 40  // SD card's line; the panel itself is write-only
#define PIN_LCD_DC 42
#define PIN_LCD_CS 45
#define PIN_LCD_RST -1   // shared with touch reset, pulled up, no GPIO
#define PIN_LCD_BL 1     // active high, via SS8050

// --- Touch: CST816D @ 0x15 on the onboard I2C bus ---------------------------
// Same bus as the QMI8658 (0x6B). Waveshare's demos poll and leave INT
// (GPIO46, a strapping pin) unused; so do we.
#define PIN_TOUCH_SDA 48
#define PIN_TOUCH_SCL 47
#define PIN_TOUCH_INT -1
#define PIN_TOUCH_RST -1
#define TOUCH_I2C_ADDR 0x15

// --- Camera (-C kit), unused -------------------------------------------------
// PWDN: the board pulls it low (camera powered); high powers it down.
// Harmless with no camera fitted.
#define PIN_CAM_PWDN 17

// --- Other onboard parts (unused so far) ------------------------------------
#define PIN_SD_CS 41
#define PIN_BATTERY_ADC 5  // 200k/100k divider: volts = reading * 3
