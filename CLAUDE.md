# sen66-air-monitor

ESP32-S3 firmware: Sensirion SEN66 air-quality sensor shown on the
Waveshare ESP32-S3-Touch-LCD-2's built-in touch LCD. PlatformIO + Arduino,
Espressif's esp_lcd for the panel, a small CST816 reader for touch, LVGL 9 for
the UI. README.md covers wiring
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
- **Touch is the CST816D on Wire (I2C0, 48/47, 400 kHz)**, read in
  `touch.cpp`. It reports native portrait coordinates; `mapTouch()` in
  `display.cpp` turns them into landscape (x = raw y, y = 239 - raw x),
  verified by tapping the four corners in a `-DTOUCH_DEBUG` build.
- **SEN66 is 3.3 V only** (abs max 3.6 V). Any wiring docs must say 3V3,
  never 5V.
- Read the SEN66 with `readMeasuredValuesAsIntegers()` and map
  0xFFFF/0x7FFF to NAN. The float read hides "not available yet" as real
  numbers.
- SEN66 driver calls block for up to 1.4 s, so they belong in the sensor
  task (core 0). LVGL is single-threaded: only `loop()` (core 1) touches
  LVGL objects; the UI reads sensor state through `sensorSnapshot()`.
- **The display is driven by esp_lcd** (SPI2 at 40 MHz with DMA, ST7789
  driver, RGB order, inversion on, swap X/Y + mirror X for landscape). LVGL
  renders `LV_COLOR_FORMAT_RGB565_SWAPPED` so buffers go out as-is; the
  DMA-done ISR calls `lv_display_flush_ready()`. **Do not go back to
  LovyanGFX**: on core 3.3.12 its own register-level SPI code failed three
  ways on this board (GDMA writes never reached the panel; init commands
  followed by a delay were dropped, leaving the panel asleep; a black screen
  right after flashing with the panel reporting itself awake). Found by
  reading the panel's registers back over SDA, 2026-10-12.
- **The panel's RESET has no GPIO**, so ESP32 resets and reflashes never
  reset it; esp_lcd's `panel_reset` sends SWRESET instead. Verify any
  display change **after an unplug/replug**, not just after a reflash: a
  stale panel state masked the LovyanGFX init bug for most of a day.
- The SD card shares SPI2 (CS 41, MISO 40); the LCD bus is set up
  write-only (no MISO), so adding the SD card means adding a device to the
  same bus, not re-initializing it.
- Bring-up flags via `PLATFORMIO_BUILD_FLAGS`: `-DDISPLAY_SELFTEST` (red,
  green, blue at boot: wrong order = color order/inversion, none = panel or
  backlight) and `-DTOUCH_DEBUG` (corner targets; logs raw and mapped touch
  coordinates). Ask the operator only for what serial cannot show.
- **See the screen yourself**: `GET /api/screen.bmp` is the active LVGL
  screen as a 24-bit BMP (`lv_snapshot_take`, RGB888 = BMP's byte order),
  ~1.5 s. Convert to PNG to look at it. `-DWIFI_SETUP_AT_BOOT` opens the
  Wi-Fi setup screen at boot so its layout can be checked without a tap;
  `-DLAYOUT_CHOOSER_AT_BOOT` does the same for the Large-layout chooser
  (normally a press and hold in Full), `-DOFF_PANEL_AT_BOOT` for the
  turn-off question (normally a 2 s hold on the top bar; it stays up in
  that build). Flash the normal build afterwards.
- **Problem readings in Large** (`large_alerts.cpp`, pure logic): yellow or
  worse goes ahead of `tileOrder`, which it never edits; `shownOrder` in
  `ui.cpp` is what is on the screen, and only equals the setting when nothing
  is wrong, so code that acts on a *shown* tile must look it up there. Any
  hold or chooser pick dismisses the current ones (the choice would otherwise
  be covered at once). The 10 s / 60 s delays and the ranking were checked on
  the board 2026-11-25 by forcing colors through `/api/settings` limits and
  firing holds with a temporary endpoint that called
  `lv_obj_send_event(box, LV_EVENT_LONG_PRESSED)`; that works without a
  finger and is the way to test touch code from the PC.
- Trend history (`history.cpp`) is saved to LittleFS on the `spiffs`
  partition as a header plus the raw ring structs. Changing `Ring`'s layout
  or bucket sizes changes the header, and old files are discarded, which is
  intended. Each save blocks `loop()` ~130-310 ms (measured), once a minute.
  Saves carry the SNTP time; at boot, restored history is held
  (`historyPending()`) until the clock is valid or 30 s pass, then the off
  time becomes an exact gap (or one bucket if the time is unknown).
- No battery-backed RTC on the board. The ESP32 keeps time of day across a
  reset but not a power cut; after power loss the clock waits for SNTP. The
  kept time runs off the RC oscillator and was ~53 s slow after ~11 h
  (2026-10-13), so code that needs an accurate time right after boot
  (history resume) waits for `clockSynced()`, not `clockValid()`. An
  optional DS3231 module (`ds3231.cpp`, 0x68 on Wire; the operator's
  AITRIP "HW-084" board) sets the clock at boot and then counts as synced
  (`clockSource()` "rtc"). It holds UTC, is rewritten in the first 50 ms of
  a second after every SNTP sync, and is ignored while its OSF bit says it
  lost the time. Verified on the operator's board 2026-10-26: clock set
  0.55 s after boot, 0 s off at SNTP after a 2.5 min power cut on the coin
  cell. Without a module: one log line at boot and a silent address-only
  probe every 30 s (verified). To see boot lines after a power cut, have
  `tools/serial_log.py` running before the replug (it reopens the port); a
  reset to capture them afterwards would hide a lost time, since SNTP has
  rewritten the RTC by then.
- The operator's `Home_IOT` network joins fine but its DNS (the router,
  192.168.50.1) fails every lookup (2026-10-12). Keep the NTP server given
  by IP (216.239.35.0, Google) in the list: it is what actually sets the
  clock there. `[net]` log lines diagnose this.
- **Settings and Wi-Fi credentials live in NVS** (`settings.cpp`,
  Preferences namespaces `aqm` and `wifi`), edited from the web page;
  `config.h`/`aq_bands.h` values are only defaults. The settings blob is the
  raw `Settings` struct. Changing the struct needs a conversion from the
  previous layout (`SettingsV1`..`V5` in settings.cpp; blobs are told apart
  by size, static_assert'd; V3, V4 and V5 are copied over the front of
  `Settings`, which appends `tileOrder`, then `batteryMah`, then
  `screenLayout`) or the
  operator's settings silently reset to defaults. **An appended field must
  change `sizeof(Settings)`**: a small one can land in the old tail padding
  (a uint16_t after `tileOrder[9]` would have), which is why `batteryMah` is
  a uint32_t; the size static_assert catches it. `tileOrder` (position -> Metric) goes over the API as metric
  keys, so it survives future Metric changes. Same for history
  (`OldRing<N>` + `kOldOrder`, formats 2 and 3 -> 4): `Metric` order is
  part of the saved format and also the dashboard grid order; banded
  metrics stay first (`kAirMetricCount`, indexes `Settings::limits`). The
  2026-10-20 move to 9 metrics reordered them and was verified on the
  operator's board: all six old 24 h series came through point for point.
  `include/secrets.h` (gitignored) only seeds Wi-Fi on a first boot with
  none saved; never read it back into a conversation or commit it.
- **Long-term log** (`longlog.cpp`): `/log/mYYYYMM.bin` (20-byte packed
  records: 5-min slot within the UTC month + 9 int16) and `/log/hYYYY.bin`
  (22-byte: epoch + 9 int16). These structs are the on-disk format: change
  them only with a conversion, like history and settings. Retention is by
  space (`monthlyBudget`, ~14 months) and by years for hourly files. Writes
  need a valid clock. Reads for charts go through `longLogSeries()`; the
  device's 7 d view caches it per `longLogVersion()` because a week is ~44 KB
  of flash reads. Copy packed members through aligned locals (no member
  pointers).
- **Web server** (`web.cpp`, Arduino `WebServer`) runs in `loop()`, the same
  task as UI/history/settings, so handlers need no locks; keep handlers
  short (Wi-Fi scan is async for that reason). No auth, by the operator's
  choice. Page is `web_page.h`, self-contained (no CDN) so it works on the
  setup hotspot. Test it in the in-app browser at the device IP.
- **Firmware updates** (`ota.cpp`, README "Updates"): the monitor installs
  GitHub releases of the public repo (`kUpdateRepo`), made by
  `.github/workflows/release.yml` when a `vX.Y.Z` tag is pushed. The flash
  already has two 6.25 MB app slots (`default_16MB.csv`), so updates never
  need a partition change. A USB upload rewrites `otadata`
  (`boot_app0.bin`), so it always boots app0 with what was flashed. Arduino's
  `verifyRollbackLater()` is overridden: a new version stays pending until
  `otaPoll()` sees Wi-Fi and a `Running` sensor (5 min), else it rolls back;
  the bootloader rolls back if it restarts first. `FW_VERSION` comes from
  `tools/fw_version.py` (`$FW_VERSION` or `git describe`); anything not
  `vX.Y.Z` is a development build that never auto-installs. The download runs
  in its own task on core 0; `restartIntoUpdate()` runs in `loop()`.
  **Pushed builds** (`pio run -t ota` = `tools/push_update.py dev`): TCP port
  8080, `POST /firmware` with `Expect: 100-continue`, signed HMAC-SHA256 with
  `OTA_PUSH_KEY` from `include/ota_push_key.h` (gitignored; never read it into
  the conversation or commit it). A build with the key stores it in NVS
  (`ota/pushkey`), so releases keep accepting pushes; `ota/pushT` blocks
  replays. Same `receiveImage()` path, panel and rollback as a release.
  `tools/push_update.py release` waits for the GitHub release, then calls
  `/api/update` install and follows it. Checked on the board 2026-12-04:
  push of a dev build (46 s, confirmed), wrong key / bad headers / skewed
  clock / garbage image / replay all refused.
  Test build: `PLATFORMIO_BUILD_FLAGS=-DOTA_TEST_HOOKS` adds
  `GET /api/test/ota?fail=verify|crash`, which installs a copy of the running
  firmware as an update (verify window 2 min). All three outcomes checked on
  the board 2026-12-04: confirmed, rolled back after the window, rolled back
  by the bootloader after a crash. Never ship that build.
- **VOC learning survives restarts** (`sensor.cpp`): the SEN66's VOC
  algorithm state is saved to NVS (`sen66/vocstate`, with the time) every 5
  min and on `sensorSaveVocState()` before a planned restart, and put back
  after the device reset if at most 10 min old (Sensirion: only after short
  interruptions). Needs the clock; `/api/state` `sensor.vocBaseline` says
  what happened.
- **Setup hotspot** `SEN66-Setup` (open) comes up when no network is saved or
  the station has been down 90 s, or from Details -> Wi-Fi setup (10 min,
  `netStartSetup`); captive-portal DNS + 302s (hotspot clients only) send
  phones to the page, which opens on Wi-Fi setup when its host is
  192.168.4.1. Station retries every 60 s while it is up. Verified end to
  end with the operator's phone 2026-10-20. Lessons from getting there:
  - **Never scan while a phone is on the hotspot.** A scan takes the radio
    off the hotspot channel for ~3.5 s, and the first phone test lost its
    link to the board for good right after the page started one (no further
    requests, no error shown). The hotspot scans as it opens (before anyone
    can join) and `/api/wifi/scan` serves that cached list; `?refresh=1`
    rescans, and the page retries missed replies.
  - The close-30-s-after-joined rule must wait for a pending save
    (`reconnectAt`): the station is still on the old network then, and the
    hotspot closed in the same second as the save.
  - Compare against `millis()`, not loop-start `now`, for stamps set inside
    the same pass (`lastStaAttempt`): the unsigned difference wraps and
    started a second join on top of the first.
  - Join results come from `STA_DISCONNECTED` reasons (wrong passwords mostly
    arrive as 4-way/handshake timeouts, not AUTH_FAIL) and `STA_GOT_IP`;
    `setupStatus()` feeds both the device's setup screen (`wifisetup.cpp`)
    and the page. The device returns to the dashboard 4 s after "Joined".
  - Hotspot requests are logged (`[web] hotspot: ...`, state polls every
    30 s), which is how a stalled phone shows up in the serial log.
- Keep large buffers off the loop task's 8 KB stack; history code runs from
  touch callbacks (Clear) too.
- **Power** (`power.cpp`, `ina228.cpp`): the board cannot sense USB (the
  schematic's 5V net reaches no GPIO; GPIO5 measures the cell), so battery
  mode is driven only by an INA228 in the battery lead: > 20 mA out of the
  cell for 3 s = on battery. No monitor = "unknown", treated as USB, no
  savings (the operator wants savings on battery only). Battery mode = 80 MHz
  + `WIFI_PS_MAX_MODEM` + dim to 10% after 30 s idle
  (`lv_display_get_inactive_time`, in `updateBacklight`). The INA228 shares
  Wire with touch: call it only from `loop()`. Its register driver is
  written from Adafruit's library (TI's PDF does not extract); verified on
  the operator's module 2026-10-26 (IDs, bus volts, charging shows as
  ~-0.7 A, source "usb") and on unplug (battery mode in ~2 s, no reset).
  With USB unplugged there is no serial log: watch `/api/state` over Wi-Fi.
  Capacity is a setting (`batteryMah`, default 3000 = one 18650). The level
  is coulomb-counted from the INA228's CHARGE register (`updateLevel()`),
  as a fraction of that setting: started from the voltage when unknown,
  snapped to the voltage on battery when > 20 points off, saved to NVS
  namespace `battery` (every 10 min / on anchors / source switches);
  `POST /api/battery/reset` (Settings -> "Start the level over") forgets it.
  **100% is where the charger stops, by the operator's request
  (2026-11-10)**, not 4.2 V: on USB with no cell current for 3 min and the
  cell resting at >= 4.00 V, the level follows the resting voltage and is
  remembered as `fullLevel` (NVS key `full`); the shown percentage is
  `level / fullLevel`, while time left and the 20-point check use the
  absolute level. Keep those two apart: pinning the count itself to 1.0
  would put it ~17 points above the voltage table and trip the snap on
  battery. Two guards against the charger's open output (~4.18 V / 0 mA with
  the cell out, which the first version took for full on 2026-10-26): a
  voltage that rises as charging stops blocks "full", and a count more than
  20 points above what the charging voltage allows is dropped.
  The operator's cell: one Suboos 18650, 2600 mAh (setting set). Its first
  full charge (2026-10-26, docs/HARDWARE.md "Measured charge") ended at
  4.10 V / ~120 mA and rested at 4.03 V (~83%). The whole charge fit
  4.172 V - 0.571 ohm x I, i.e. constant voltage behind add-on wiring
  resistance: that wiring limits both the current and how full the cell
  gets, so on this build "full" is ~83% of the rating until it is rewired.
  The charger is an ETA6098 (docs/HARDWARE.md "Charger" has its datasheet
  figures): 4.2 V nominal (4.17 V measured here), stops at a fixed 130 mA,
  starts again 160 mV lower (~4.01 V, which is why "full" has a 4.00 V
  floor), and is set for **2 A**, which the wiring has so far kept it from
  delivering. The
  voltage alone is useless while charging (the charger lifts it ~0.4 V), and
  the ETA6098 has no enable pin to pause it for a resting reading. Header
  while charging: bolt + percent, or the bolt alone while the level is
  unknown (the word "Charging" wrapped the 12-hour clock).
  Boot logs every address answering on
  Wire (`[i2c] onboard bus (48/47): ...`) and why the INA228 was not taken
  (`ina228Failure()`), so add-on wiring can be checked from the log alone.
  The operator's module is a GODIYMODULES
  INA228 (Amazon B0GX5HM4X3): 2 mOhm shunt (`kShuntOhm`), 0x40, VBUS a
  separate middle screw terminal that must be wired to VIN+ (or its "V+"
  pads bridged) for the battery voltage.
- **Off** (`poweroff.cpp`, README "Turning it off"): a 2 s hold on the
  dashboard's top bar + confirm, or `POST /api/power/off`. Saves VOC state,
  history and the level, `sensorStopForOff()` (waits for the SEN66 to
  stop: left measuring it would draw 90 mA by itself), panel asleep,
  Wi-Fi off. On battery: deep sleep with a 30 s timer; `powerOffEarly()`,
  the first line of `setup()`, reads the INA228 current and goes straight
  back to sleep unless it is under 5 mA (USB: the cell stops carrying the
  board). On USB it only goes dark (`OffOnUsb`, loop() does nothing but
  `powerPoll()`) until unplugged, so the next plug-in turns it on and the
  PC does not see the board come and go every 30 s. The INA228 stays in
  continuous mode at 16x averaging (`ina228SleepSetup()`, charge count
  reset), so `powerBegin()` takes what the sleep used off the level before
  `probe()` resets the chip (`ina228KeptSleepSetup()` spots a power cut).
  The backlight pin is held low through the sleep (`gpio_hold_en`;
  `initBacklight()` releases it). RTC_DATA_ATTR `asleep` marks a sleep
  that looks for USB; RST or a power cut clears it and is an ordinary
  start. Blocked while an update installs or verifies (a reset before the
  new image confirms rolls it back). No INA228: sleeps with no timer, RST
  only. NVS `off/at` + `battery/slept`. Each check that finds battery
  keeps the INA228 count and the RTC time (`esp_rtc_get_time_us()`) in RTC
  memory; a USB wake reports mAh up to that check, not the count at the
  wake (USB has been charging since the plug-in and the count nets it),
  with `batterySeconds` = clock span minus the time since that check. The
  level still takes the whole count. `checkMs`/`checkMa`: how long the last
  check was awake before `powerOffEarly()` and the current then. Measured
  December 2026: 129.1 mAh in 65279 s = 7.1 mA, ~4 weeks from full on
  5200 mAh (92% of rated). Each check: 89 ms at 65 mA, ~0.2 mA average, so
  a longer interval would gain nothing.
- **Measuring power yourself:** the operator's POWER-Z KM003C is on the PC
  (USB VID 5FC9 PID 0063). `tools/km003c.py` reads it over HID (Windows API
  via ctypes; separate read and write handles, or a pending read blocks
  every write). `-DPOWER_TEST` steps through the savings with
  `[power] step` log lines; `tools/power_report.py` lines the two logs up.
  `-DPOWER_FORCE_BATTERY` runs battery mode on USB. Any reset after a
  completed test runs it again (the done flag only survives one restart),
  so flash the normal build afterwards. Numbers are in README "Battery".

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
