# sen66-air-monitor

ESP32-S3 firmware: Sensirion SEN66 air-quality sensor shown on the
Waveshare ESP32-S3-Touch-LCD-2's built-in touch LCD. PlatformIO + Arduino,
LovyanGFX for the panel/touch, LVGL 9 for the UI. README.md covers wiring
and bring-up; docs/HARDWARE.md has every board/sensor fact with its source.

## Verify

```bash
pio run
```

There is no host compiler on the dev PC, so no native unit tests. A clean
`pio run` (no warnings from `src/`) is the bar for a change. Hardware
behavior (colors, touch mapping, sensor comms) can only be confirmed on the
device; say so rather than claiming it works.

## Flashing

The board enumerates as an Espressif USB-Serial/JTAG port (VID:PID
303A:1001), COM8 on the dev PC. The PC also has a CH340 and a Particle
device attached, so always pass `--upload-port` / `--port` explicitly; never
let PlatformIO pick. `esptool read-flash` needs `--no-stub` on this port
(the stub returns short blocks). `backup/` holds the factory dump; see the
README. To read the serial log without resetting the board, open the port
with DTR and RTS deasserted (pyserial: set `dtr`/`rts` False before
`open()`; `pio device monitor` does this via `monitor_dtr/rts = 0`). A
default open resets the chip and restarts the SEN66 warm-up.

## Hard constraints (from the hardware, not taste)

- **SEN66 stays on Wire1, GPIO21/16, 100 kHz.** The onboard I2C bus (48/47)
  has the QMI8658 IMU at 0x6B, the SEN66's fixed address. 100 kHz is the
  SEN66's maximum.
- **Touch uses I2C port 0 through LovyanGFX.** Do not `Wire.begin()` on
  48/47 without moving touch off LovyanGFX's own I2C driver.
- **SEN66 is 3.3 V only** (abs max 3.6 V). Any wiring docs must say 3V3,
  never 5V.
- Read the SEN66 with `readMeasuredValuesAsIntegers()` and map
  0xFFFF/0x7FFF to NAN. The float read hides "not available yet" as real
  numbers.
- SEN66 driver calls block for up to 1.4 s, so they belong in the sensor
  task (core 0). LVGL is single-threaded: only `loop()` (core 1) touches
  LVGL objects; the UI reads sensor state through `sensorSnapshot()`.
- The LCD shares SPI2 with the SD card (`bus_shared = true`).
- **Panel init is `panelInit()`, not LovyanGFX's init lists.** On core 3.x
  LovyanGFX's list runner loses every command followed by a delay (it
  delays with the transaction open), so SLPOUT/DISPON never took and the
  panel stayed asleep: lit backlight, no image. This was hidden for most of
  a day because the ST7789T3's RESET has no GPIO: the panel kept Waveshare's
  factory-firmware init across every ESP32 reset and reflash until the
  first power cycle. `panelInit()` replays Waveshare's factory sequence
  (Arduino_GFX's ST7789 list) with each command in its own transaction.
  Any display change must be verified **after an unplug/replug**, not just
  a reflash.
- **No SPI DMA** for the LCD (`dma_channel = 0`): LovyanGFX's GDMA path
  shows nothing on core 3.3.12 (reproduced twice). Bulk writes go through
  the SPI data registers.
- `displayCheck()` reads the panel's power mode back over SDA (3-wire; the
  read arrives shifted left one bit) ~5 s after boot and every minute, logs
  `[display] panel pm=1C (awake)`, and re-inits the panel if it is not
  awake. Use that log line instead of asking the operator to look.
  `-DDISPLAY_SELFTEST` (via `PLATFORMIO_BUILD_FLAGS`) shows red + stripes at
  boot to tell panel, pixel-path and LVGL problems apart.
- Trend history (`history.cpp`) is saved to LittleFS on the `spiffs`
  partition as a header plus the raw ring structs. Changing `Ring`'s layout
  or bucket sizes changes the header, and old files are discarded, which is
  intended. Each save blocks `loop()` ~130-310 ms (measured), once a minute.
  Saves carry the SNTP time; at boot, restored history is held
  (`historyPending()`) until the clock is valid or 30 s pass, then the off
  time becomes an exact gap (or one bucket if the time is unknown).
- No battery-backed RTC. The ESP32 keeps time of day across a reset but not a
  power cut; after power loss the clock waits for SNTP.
- The operator's `Home_IOT` network joins fine but its DNS (the router,
  192.168.50.1) fails every lookup (2026-10-12). Keep the NTP server given
  by IP (216.239.35.0, Google) in the list: it is what actually sets the
  clock there. `[net]` log lines diagnose this.
- Wi-Fi credentials live in gitignored `include/secrets.h`; never read it
  back into a conversation or commit it. `secrets.example.h` is the template.
- Keep large buffers off the loop task's 8 KB stack; history code runs from
  touch callbacks (Clear) too.

## Platform choice

pioarduino 55.03.312-1 (Arduino core 3.3.12, ESP-IDF 5.5) is pinned; moved
from the official `espressif32` (core 2.0.17) on 2026-10-12. History files
written under 2.0.17's LittleFS read fine under IDF 5.5 (verified).
pioarduino only installs on Windows with long paths enabled (the operator
enabled `LongPathsEnabled` on this PC); its libs archive exceeds MAX_PATH.
It also brings esptool v5: hyphenated commands (`read-flash`, `chip-id`).
LVGL 9.6 deprecates
`lv_obj_add/remove_flag` in favour of `lv_obj_set_<flag>()` setters, and
`LV_COLOR_DEPTH` in favour of `LV_COLOR_FORMAT_DEFAULT`.
