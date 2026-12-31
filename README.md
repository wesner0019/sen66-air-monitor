# sen66-air-monitor

Desk air-quality monitor: a **Sensirion SEN66** (PM1/2.5/4/10, CO2, VOC
index, NOx index, temperature, humidity) read by a **Waveshare
ESP32-S3-Touch-LCD-2** and shown on its built-in 2" 240x320 IPS touch screen.

![The finished monitor: a stained, wood-look printed case, with the Large layout on its screen](docs/images/finished-monitor.jpg)

The case is in [docs/ENCLOSURE.md](docs/ENCLOSURE.md).

- **Dashboard**: all nine readings in a 3x3 grid (by default CO2, PM1.0,
  PM2.5 / PM4.0, PM10, VOC / NOx, temperature, humidity; rearrange them on
  the web page's Layout tab), each tile tinted green / yellow / orange / red
  by air-quality band, plus a sensor status pill (Starting, Warming up, OK,
  Stale, Sensor error). Or the **Large** layout: the first reading in the
  order across the screen (name and unit top left, big digits centered
  under them),
  the next three under it. Swipe left or right on the screen to switch, or
  pick it on the Layout tab. Press and hold any tile in Full to choose
  where it goes in Large: a map of the four spots, each naming the reading
  there now; tap one and the two swap. In Large, hold a small tile to make
  it the big one, or hold the big one to step through the readings that
  are not on the screen.
- **Problems first (Large)**: a reading that turns yellow, orange or red
  takes the big spot, and the rest of your layout moves along. With several,
  the worst color comes first; within a color they rank by health effect:
  PM2.5, PM1.0, PM10, PM4.0, NOx, VOC, CO2, temperature, humidity
  (`kHealthRank` in `src/large_alerts.cpp`; a judgment, not a standard). A
  reading has to keep the new color for 10 s first, and your saved layout,
  which never changes, is back 60 s after the readings are good again. Hold
  the big tile to get it back sooner; a problem dismissed that way returns
  if it gets worse, or comes back after being good. Not during the first
  minute after a start, while the sensor warms up.
- **Comfort colors** on the temperature and humidity tiles: green when
  comfortable, yellow when slightly off (Cool / Warm, Dry / Humid), orange
  when far off (Cold / Hot, Very dry / Very humid). Ranges are editable on
  the web page.
- **Long-term log**: 5-minute averages of all nine SEN66 readings kept for
  ~14 months, plus hourly averages for 3 years, in the board's flash (see
  below).
- **Trend charts** (tap any tile; the pill cycles 1 h / 24 h / 7 d): full-screen line
  chart of that reading over the last hour (15 s averages) or 24 hours
  (6 min averages); the pill top-right switches ranges. Shows now / min /
  max, auto-scales, and colors the line by the current band. The trash
  button clears all trend history (with a confirmation).
- **History survives reboots and firmware updates.** It is saved to flash
  every minute, so a power cut loses at most a minute. Saves are
  timestamped, so after a restart the time the board was off shows as a gap
  of the right length. Without Wi-Fi time (see below) the off time is
  unknown and shows as one small gap. The details screen's **History** row
  shows whether this boot restored it and when it last saved.
- **Clock** (needs Wi-Fi): the dashboard header shows the time, chart time
  axes show clock times, and details shows Wi-Fi, IP and date/time. Time
  comes from NTP (`pool.ntp.org`, `time.google.com`, and Google's NTP by IP
  address in case the network's DNS is broken). Time zone and 12/24 h are in
  `include/config.h`.
- **Details** (tap the header or the space between tiles): every SEN66
  output including PM1/PM4/PM10, °C and °F, sensor serial, sample and error
  counts, last I2C error, uptime, Wi-Fi and IP. Its buttons open **Wi-Fi
  setup** (below) and **Calibrate CO2** (forced recalibration to a value you
  set with +/-, default 430 ppm; see "Calibrating CO2").
- **Wi-Fi icon** in the dashboard header: white bars for the signal, lit from
  the bottom up with the rest grey: all 3 when good (about -70 dBm or better),
  2 below that, 1 below about -80. All grey while disconnected, all blue while
  the setup hotspot is up. It follows an average of the signal and needs to
  move 3 dB past a boundary before it changes, so a signal sitting on a
  boundary does not flicker; a drop of under 10 s keeps its bars.

Tap anywhere on a chart or the details screen to return to the dashboard.
The USB serial port logs every sample at 115200 baud.

## Web page

On the same network, open **http://sen66-air-monitor.local** (or the IP from
the device's Details screen). No login: anyone on the network can view and
change settings.

- **Now**: live readings, band-colored like the device, plus device status.
- **Trends**: all nine readings (CO2, PM1.0, PM2.5, PM4.0, PM10, VOC, NOx,
  temperature, humidity) over the last hour, 24 hours, 7 days, 30 days or
  year, with the band limits / comfort
  boundaries drawn as dashed lines. Below the charts: download any month of
  5-minute data as CSV (opens in Excel; local times, all nine readings).
- **Layout**: Full (3x3) or Large (one big reading, three under it) for
  the device's screen, and the dashboard with live values. Tap a tile, then
  another, to swap them; each change is saved to the monitor at once and
  also orders the Now tab and the charts. In Large, the readings that are
  not on the screen are shown dimmed below and can be swapped in. "Reset
  to default order" undoes the order.
- **Settings**, stored on the device and applied immediately:
  - **Wi-Fi**: scan, pick a network, enter the password, save. The monitor
    reconnects. Only 2.4 GHz networks work.
  - **Color limits** for each air reading, and **comfort ranges** for
    temperature (in your unit) and humidity (or restore the defaults).
  - **Units & clock**: °F/°C, 12/24 h, time zone.
  - **Screen**: brightness, optional night dimming (needs the clock).
  - **CO2**: altitude, and the same calibration as the device screen.

### How long data is kept

| Data | Resolution | Kept | Shown as |
|---|---|---|---|
| Trend rings | 15 s / 6 min | 1 h / 24 h | device + web "Last hour", "Last 24 h" |
| 5-minute log | 5 min, all 9 readings | ~14 months (oldest month deleted) | device "7 d", web "7 days", CSV |
| Hourly log | 1 h, all 9 readings | 3 years | web "30 days", "1 year" |

The logs need the clock (Wi-Fi time): nothing is logged before it is set.
They survive reboots and firmware updates; the device's "clear" button only
clears the 1 h / 24 h rings. A power cut loses at most the current 5
minutes. Files live in `/log` on the LittleFS partition, one per UTC month
(`m202610.bin`) or year (`h2026.bin`).

### Wi-Fi setup and recovery

The monitor is put on Wi-Fi from a phone, through its own open hotspot
**SEN66-Setup**:

1. On the device: **Details -> Wi-Fi setup**. The setup screen shows the
   steps, a QR code, and how long the hotspot stays up (10 minutes).
2. On the phone: join **SEN66-Setup** (no password), or point the camera at
   the QR code. The setup page pops up; if not, open http://192.168.4.1.
3. Tap your network in the list, type its password, tap **Save and
   reconnect**. The page and the device screen both show "Joining ..." and
   then "Connected to ..." (or "refused the password" / "not found"). The
   device returns to the dashboard a few seconds after it connects, and the
   hotspot closes 30 s later. Only 2.4 GHz networks work.

The hotspot also opens by itself when no network is saved (first boot; the
setup screen then comes up on its own), or when the saved network has been
unreachable for 90 seconds (the header then reads "Join SEN66-Setup" with a
blue Wi-Fi icon; tap it for the setup screen). It closes 30 s after the
monitor is back on Wi-Fi.

Optional for building: `include/secrets.h` (copy of `secrets.example.h`,
gitignored) seeds the Wi-Fi network on the first boot that has none saved.

## Battery

The board has a single-cell Li-ion charger and switches to the battery by
itself when USB is unplugged. It cannot tell the firmware which one it is
running on (its USB 5 V reaches no GPIO), so battery mode needs an **INA228
power monitor** in the battery's + lead: here a GODIYMODULES INA228 module
(Amazon B0GX5HM4X3, 2 mOhm "R002" shunt). Adafruit's #5832 works too with
`kShuntOhm = 0.015` in `src/ina228.cpp`. Without a monitor the board
assumes USB and never saves power.

**On battery** it runs the CPU at 80 MHz instead of 240, puts Wi-Fi in its
power-save mode (the web page answers a little slower), and dims the screen
to 10% after 30 s without a touch; a touch brings it back. Readings, logging
and the web page keep working. On USB nothing changes. The dashboard header
shows a battery symbol and percentage, and Details and the web page show
voltage, current, mAh used and time left.

**The charge level is counted**, not read off the voltage. The voltage is
useless while charging: a charger has to hold the cell above its resting
voltage to push current in (3.76 V while charging, 3.39 V seconds later on
battery: "27%" against a real 0%, one 18650, 2026-10-26), and the board's
charger has no enable pin to pause it for a resting reading. Instead the
INA228 adds up every bit of charge in and out of the cell in hardware, and
the firmware counts it against the capacity setting:

- **100% is where the charger stops**, which can be short of the cell's
  rated capacity. Once the charge current has been stopped for 3 minutes on
  USB with the cell resting at 4.00 V or more, the level is read from the
  resting voltage and remembered as "full", and the percentage is shown
  relative to it. On this build the charger stops with the cell resting at
  4.03 V, about 83% of its rating (battery wiring resistance; see
  docs/HARDWARE.md, "Measured charge"), so 83% of the rated charge shows as
  100%. The Now tab says what "full" currently is; time left is worked out
  from the charge really held. Better wiring raises the figure by itself at
  the next charge;
- a cell taken out mid-charge also stops the current, and the charger's
  empty output reads ~4.18 V. The voltage rising as the charge stops gives
  that away (`battery disconnected?` in the log), and a level that the
  voltage contradicts once charging resumes is dropped;
- **a starting point from the voltage** when it has none (first use, or a
  new cell): after a minute on battery, or resting on USB;
- **back to the voltage** on battery if the count is more than 20 points
  off (a wrong capacity setting, a swapped cell);
- **saved to flash** every 10 minutes and on every change of source, so a
  restart keeps it.

After changing or adding cells, set the capacity and press **Start the level
over** (Settings -> Battery).

Until it has a starting point the header shows just a lightning bolt while
charging, and Details and the web page say "charging". After that it shows
the bolt with the counted percentage, e.g. "⚡ 34%". The web page marks a
level still taken from the voltage "(from voltage)".

Measured at the USB input with a POWER-Z KM003C (5.06 V), 2026-10-20:

| | Current | Power |
|---|---|---|
| Normal | 134 mA | 0.68 W |
| Battery mode, screen dimmed | 94 mA | 0.47 W |

What each part costs (a `-DPOWER_TEST` run; each step adds to the ones
before):

| Change | Saves |
|---|---|
| CPU 240 -> 80 MHz | 12 mA |
| Wi-Fi max power save | 7 mA |
| Wi-Fi off | 8 mA |
| SEN66 idle (not measuring) | 51 mA |
| Backlight 78% -> 10% | 24 mA |
| Backlight 10% -> off | 4 mA |
| LCD panel asleep | 4 mA |
| Left with all of the above | 27 mA |

On two 18650 cells (~6000 mAh, ~18 Wh usable) battery mode lasts about 1.5
days, against about 1 day before; on one, about 18 hours. Set the capacity,
which the charge count and "time left" both use, on the web page (Settings
-> Battery; 3000 mAh, one cell, until changed). The SEN66 is the largest load; measuring 1
minute in 5 would roughly double that again, at the cost of VOC/NOx quality
(not implemented).

### Turning it off

For travel or a few weeks in a drawer:

- **Off:** on the dashboard, hold the top bar (the clock) for 2 s. It says
  "Hold to turn off" after half a second, then asks; tap **Turn off**. Or
  Settings -> Battery -> **Turn off** on the web page. It saves the chart
  history and the battery level, stops the sensor (the fan goes quiet), and
  turns off the screen and Wi-Fi. Not while an update installs or a new
  version is still checking itself.
- **On:** plug in USB (it starts within 30 s), or press RST. Turned off
  while plugged in, it goes dark and waits to be unplugged, so it is the
  next plug-in that turns it on. Without an INA228 only RST turns it on.
- **How:** the ESP32 sleeps and wakes every 30 s for a fraction of a second
  to look for USB. The board cannot sense USB, but the INA228 can: on USB
  the cells stop carrying the board.
- **While off** it still draws about 7 mA from the cells (measured: 129 mAh
  in 18 hours), so 2 x 2600 mAh lasts about 4 weeks from full. Almost half
  of it is the SEN66, which has no off, only idle (3.3 mA); the wake-up
  checks are only ~0.2 mA, and the INA228, the clock module and the rest of
  the board take what is left. The INA228 counts it, so the battery level
  stays right, and the Now tab's "Last off" says how long it was off and
  what it used. For longer than about 3 weeks, take the cells out;
  protected cells cut out when they run flat, and USB still starts it
  after that.
- The VOC index's learning is only kept across an off of up to 10 minutes
  (Sensirion's rule; see "Reading the numbers"), so after a
  trip it relearns, as after any power cut.

### Wiring the battery and the monitor

- Two 18650 cells **in parallel, never in series**: the board takes one cell
  (3.0-4.2 V), and its regulator and charger are single-cell. Use protected
  cells or a 1S protection board, and bring both cells to the same voltage
  before connecting them.
- INA228 module, in the battery's + lead. Its screw terminal reads VIN+,
  VBUS, VIN- (VBUS in the middle); its pin header GND, ALE, SCL, SDA, VCC:

| From | To |
|---|---|
| Pack + | module VIN+ terminal |
| Module VBUS terminal | module VIN+ terminal (a short wire, as in the seller's diagram) |
| Module VIN- terminal | board VBAT (header P2 pin 14, or the battery connector's +) |
| Pack - | board GND (the module needs no battery - connection) |
| Module SDA / SCL | P2 pin 6 (GPIO48) / P2 pin 5 (GPIO47): the board's own I2C bus, shared with touch |
| Module VCC / GND | P2 pin 1 (3V3) / P2 pin 2 (GND) |
| Module ALE | not connected |

- The VBUS wire lets it measure the battery voltage (bridging the module's
  "V+" solder pads does the same); without it the firmware falls back to the
  board's GPIO5 divider.
- Leave the address pads as shipped (A1 and A0 to G = address 0x40).
- Wired the other way round, the current comes out negative and battery mode
  never starts; Details then shows "mA in" while running on the battery.
- Keep the battery leads short, heavy and firmly connected (soldered, or
  tight screw terminals). The charge current goes through them. On the
  first build (2026-10-26), ~0.57 ohm of wiring between the board's
  VBAT and the module limited the charger. It stopped with the cell only
  ~80% full after 5.7 hours, and on battery the same wiring costs ~0.1 V.
  The signs: the charge current falls steadily from the very start instead
  of holding level first, and the level stops near 80% without ever
  reaching 100%.
- The monitor is found at boot, or within 30 s of being connected
  (`[power] INA228 found` in the serial log). If not, the boot log says why
  (`[power] no INA228 battery monitor (nothing answers at 0x40)`) and lists
  everything that answers on the bus: `[i2c] onboard bus (48/47): 15 40 57
  68 6B` with the INA228 and the clock module fitted. No 4x address at all
  means no power or no SDA/SCL at the module, not a wrong address.

### Measuring power

A POWER-Z KM003C between the supply and the board can be read from the PC
with `tools/km003c.py` (Windows; Python standard library only). A
`-DPOWER_TEST` build steps through the savings above, 40 s each, with the
step on screen, and restarts into normal operation at the end. Start both
logs right after the board resets (two terminals), then make the table:

```bash
python tools/serial_log.py COM8 480 > board.log
```

```bash
python tools/km003c.py log meter.csv 470 0.2
```

```bash
python tools/power_report.py board.log meter.csv
```

A `-DPOWER_FORCE_BATTERY` build runs battery mode on USB without a monitor,
for checking the savings.

## Hardware

| Part | Notes |
|---|---|
| Waveshare ESP32-S3-Touch-LCD-2 | Same PCB as the `-C` SKU, which just adds an OV5640 camera. ESP32-S3R8, 16 MB flash, 8 MB octal PSRAM, native USB-C |
| Sensirion SEN66 | **3.3 V only** (3.15–3.6 V). I2C at 0x6B, max 100 kHz |
| SEN66 cable | 6-pin 1.25 mm, JST GHR-06V-S compatible, e.g. Sensirion's "SEN5x jumper wire" kit. Keep it short |
| DS3231 clock module (optional) | Keeps the time through a power cut; see [Clock module](#clock-module-optional) |

### Wiring

The SEN66 goes on the **GPIO21 / GPIO16** header pins, **not** the board's
own I2C pins (48/47). The onboard QMI8658 IMU sits at 0x6B on that bus,
which is the SEN66's fixed address. The board already has 4.7k pull-ups to
3.3 V on 21/16, which the SEN66 needs. Header labels:
[Waveshare pinout image](https://www.waveshare.com/w/upload/5/5d/ESP32-S3-Touch-LCD-2-details-inter.png).

| SEN66 pin | Signal | Cable color (Sensirion) | Board header |
|---|---|---|---|
| 1 | VDD | red | **3V3** |
| 2 | GND | black | GND |
| 3 | SDA | green | **21** |
| 4 | SCL | yellow | **16** |
| 5 | GND (tied to 2) | - | leave unconnected |
| 6 | VDD (tied to 1) | - | leave unconnected |

> **Never connect SEN66 VDD to the 5V header pin.** Its absolute maximum is
> 3.6 V. The board's 3V3 rail is a 2 A buck converter, comfortably above the
> SEN66's 90 mA typical / 350 mA peak.

More detail and sources: [docs/HARDWARE.md](docs/HARDWARE.md).

### Clock module (optional)

The board has no battery-backed clock, so after a power cut it shows no time,
and history and the long-term log wait, until Wi-Fi and SNTP answer. A DS3231
module fixes that: at boot the firmware sets the clock from it, and after
every SNTP sync (about hourly) it writes the time back. Without one, nothing
changes.

The module used here is the common DS3231 board labelled "HW-084" (the ZS-042
layout; AITRIP 3-pack, Amazon B09KPC8JZQ). Before fitting it:

- **Remove the charging circuit.** These boards feed the coin cell from VCC
  through a small diode and a ~200 ohm resistor, meant for a rechargeable
  LIR2032. At 3.3 V that cannot charge an LIR2032 properly, and a regular
  CR2032 must not be charged at all. Desolder the small glass diode beside
  the DS3231 chip (or the resistor in series with it). Check: powered at
  3.3 V with no cell in, the holder's + contact should read ~0 V to GND;
  with the circuit still in place it reads about 2.7-3 V.
- **Fit a CR2032** (not included). It runs the clock only while the board is
  unpowered, so it lasts years.
- For battery use, optionally remove the POWER LED (a milliamp or two). The
  firmware turns off the module's 32 kHz output itself.

| Module pin | Board |
|---|---|
| VCC | P2 pin 1 (3V3). **Never 5V:** the module's pull-ups would put 5 V on the touch controller's bus |
| GND | P2 pin 2 (GND) |
| SDA | P2 pin 6 (GPIO48) |
| SCL | P2 pin 5 (GPIO47) |
| 32K, SQW | not connected |

These are the same four connections as the INA228, so the two can share
them: the module's 4-pin header at the far end passes SCL, SDA, VCC and GND
straight through. Addresses don't clash: DS3231 0x68 (its unused EEPROM
0x57), INA228 0x40, touch 0x15, IMU 0x6B.

At boot the serial log shows `[rtc] DS3231 found; clock set to ... UTC`. At
the first SNTP sync it shows `[rtc] set from SNTP; it was +N s off`, how far
it drifted since it was last set. If it says it lost the time, the coin cell
is missing or flat. The web API's `/api/state` reports `clock.source`
(`rtc` until SNTP answers, then `sntp`) and `clock.rtc`.

## Build and flash

Uses [PlatformIO](https://platformio.org/): either the VS Code extension
(recommended in `.vscode/extensions.json`) or the CLI.

```bash
pio run -t upload
```

```bash
pio device monitor
```

The board has native USB (no serial chip). If the upload can't find the
port, hold **BOOT**, tap **RST**, release BOOT, and upload again.

Libraries are pinned in `platformio.ini`: Sensirion I2C SEN66 1.3.1+,
LVGL 9.6.x (display via Espressif's built-in esp_lcd driver) on Arduino-ESP32 core 3.3.12 / ESP-IDF 5.5 (the
[pioarduino](https://github.com/pioarduino/platform-espressif32) platform,
release 55.03.312-1).

> **Windows:** pioarduino's package has paths longer than 260 characters and
> fails to unpack unless Windows long-path support is enabled. Once, as
> admin: `HKLM\SYSTEM\CurrentControlSet\Control\FileSystem\LongPathsEnabled
> = 1` (or Group Policy "Enable Win32 long paths").

## Updates

The monitor installs new versions from this repository's
[GitHub releases](https://github.com/wesner0019/sen66-air-monitor/releases)
by itself (`src/ota.cpp`).

- **Making a release:** push a version tag, for example
  `git tag v1.2.0` then `git push origin v1.2.0`. The workflow
  `.github/workflows/release.yml` builds the firmware on GitHub and publishes
  a release carrying `sen66-air-monitor-v1.2.0.bin` and `manifest.json`
  (version, size, SHA-256). That build has no `include/secrets.h`, so no Wi-Fi
  password ever ends up in a release.
- **On the monitor:** it checks 2 minutes after starting and then every 6
  hours; **Check now** under Settings > Updates on the web page checks at
  once. A newer release installs by itself between 3 and 5 AM while on USB
  power (the "Install new versions automatically" setting, on by default), or
  straight away with **Install now**. The screen shows "Updating to vX" with
  the progress, then the board restarts, which takes about a minute. An
  install started by hand (Install now, or a push from the PC below) lights
  that screen at the day brightness even during night dimming; the 3-5 AM one
  stays dim.
- **Right away, from the PC:** `python tools/push_update.py release` waits
  until GitHub has published the newest tag (about 4 minutes after it is
  pushed), tells the monitor to install it, and follows it until the new
  version has confirmed itself. No waiting for 3 AM or the 6-hour check.
- **Development builds over Wi-Fi:** `pio run -t ota` builds and sends the
  build straight to the monitor over the home network (about 45 s), then
  follows it the same way, with no USB cable. It is
  `python tools/push_update.py dev` on the build. The monitor is found as
  `sen66-air-monitor.local`; set `SEN66_HOST` to its address if that does not
  resolve. Setup, once per PC: `python tools/push_update.py --make-key`
  writes a random key to `include/ota_push_key.h` (gitignored, like
  `secrets.h`), then flash one build over USB. The monitor keeps that key
  (also after it installs a release, which has no key of its own) and only
  takes a push signed with it, with the PC's clock within 5 minutes of its
  own, and never the same request twice. A monitor that never had a key does
  not listen for pushes at all. A pushed build goes through the same spare
  half of the flash, checksum and 5-minute check below, and counts as a
  development build afterwards.
- **If something goes wrong:** the download comes over HTTPS with GitHub's
  certificate checked, goes into the spare half of the flash while the old
  version keeps running, and is used only once its size and SHA-256 match the
  manifest. The new version has to get Wi-Fi and a sensor reading within 5
  minutes, or the old one comes back by itself. The same happens if it
  crashes, or hangs and the power is cycled. A version that came back is not
  installed automatically again (Install now still works). The only
  firmware the network can push to it is a build signed with your push key
  (above).
- **Kept across an update:** settings, Wi-Fi, trend history, the long-term
  log, and the VOC index's learning (saved just before the restart; see
  "Reading the numbers").
- **Builds from your own PC** are versioned by `git describe`, for example
  `v1.2.0-3-gabc1234-dirty`, unless they are a clean checkout of a tag. The
  monitor calls those development builds: it checks, but never installs by
  itself (Install now still installs the latest release). Flashing over USB
  always works, and always boots what was flashed.
- Not covered: HTTPS proves the download came from GitHub, but releases are
  not signed, so someone who took over the GitHub account could publish one.

### Restore Waveshare's factory demo

A dump of the factory firmware was taken from this board on 2026-10-12
before the first flash. It is in `backup/` (gitignored: local only, not on
GitHub). Everything past 0x310000 was blank, so the dump covers 0x0-0x310000
(SHA-256 `2B62ED80...35EE6E3F`). To put it back, use PlatformIO's esptool
(v5: hyphenated commands; it warns that `esptool.py` is deprecated, which is
harmless):

```bash
python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port COM8 erase-flash
```

```bash
python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port COM8 write-flash 0x0 backup/waveshare-factory-0x0-0x310000.bin
```

Reading flash over this board's native USB needs `--no-stub` (`read-flash`).
With the default stub loader, every 4 KB block arrives short ("Corrupt
data"); that was on esptool 4.11, not retested on v5. Writing is
unaffected.

## First power-up checklist

Display, touch and the SEN66 were all confirmed working on the board on
2026-10-12. If something looks off on a different unit, check these:

1. **Screen shows the dashboard in landscape.** Wrong colors? Change
   `rgb_ele_order` or the `invert_color` call in `initPanel()` in
   `src/display.cpp`. A build with `PLATFORMIO_BUILD_FLAGS=-DDISPLAY_SELFTEST`
   shows red, green, blue at boot. Always re-check display changes after
   unplugging the board, not just after a reflash: the panel is never reset
   by the ESP32.
2. **Tap switches screens.** If taps land in the wrong place, a build with
   `-DTOUCH_DEBUG` shows numbered corner targets and logs raw and mapped
   coordinates; fix `mapTouch()` in `src/display.cpp`.
   To see what the screen shows without looking at it, open
   http://sen66-air-monitor.local/api/screen.bmp: the current screen as an
   image, drawn again by LVGL (not read back from the panel, so it cannot
   show panel faults). A `-DWIFI_SETUP_AT_BOOT` build opens the Wi-Fi setup
   screen (and its hotspot) at boot, for checking that layout.
3. **Status pill goes Starting -> Warming up -> OK** within about a minute.
   `Sensor error` with an `I2C ... NACK` last error (details screen, or the
   serial log) means wiring: check 21/16 are not swapped and VDD is on 3V3.
4. Values appear in stages (measured on this board): CO2, PM, temperature
   and humidity within ~5 s; VOC index after ~50 s; NOx index after ~60 s.
   Until then the tiles show `--`. The VOC index then climbs toward ~100
   (its baseline) over the next few minutes, and NOx sits near 1.

## Reading the numbers

Bands are display heuristics, tunable in `include/aq_bands.h`.

| Reading | Good up to | Moderate up to | Poor up to | Basis |
|---|---|---|---|---|
| PM2.5 (ug/m3) | 9.0 | 35.4 | 55.4 | US EPA AQI breakpoints (2024), meant for 24 h averages |
| PM10 (ug/m3) | 54 | 154 | 254 | US EPA AQI breakpoints, meant for 24 h averages |
| PM1.0, PM4.0 (ug/m3) | 9.0 | 35.4 | 55.4 | No official scale; PM2.5's limits as a starting point (PM1 <= PM2.5 <= PM4 <= PM10) |
| CO2 (ppm) | 800 | 1000 | 1500 | Indoor ventilation rule of thumb (outdoor air is ~420) |
| VOC index | 150 | 250 | 400 | Sensirion index; 100 = this room's own 24 h average |
| NOx index | 20 | 150 | 300 | Sensirion index; 1 = baseline |

Comfort (two-sided; edit under Settings > Comfort ranges):

| Reading | Far low | Comfortable | Far high |
|---|---|---|---|
| Temperature | Cold < 63 °F | 68-75 °F | Hot > 80 °F |
| Humidity | Very dry < 20 % | 30-60 % | Very humid > 70 % |

Between the far and comfortable values it is Cool/Warm or Dry/Humid. The
temperature defaults are roughly ASHRAE 55 across seasons; the SEN66 sits
near the board's electronics, so check its temperature against a
thermometer before tuning these.

Caveats from Sensirion's datasheet:

- **VOC/NOx index** are relative to the sensor's own history. They need about
  1 h (VOC) and about 6 h (NOx) after power-up to meet spec. The firmware
  saves what the VOC index has learned every 5 minutes and just before an
  update, and puts it back after a restart of up to 10 minutes, so updates
  and quick restarts do not start VOC over (the web page's Device list says
  whether it was kept). NOx has no such backup and starts over.
- **CO2** accuracy depends on calibration: periodic fresh-air exposure for
  automatic self-calibration (on by default), or a forced recalibration
  (below). Altitude compensation uses `kAltitudeMeters` in `config.h`.

## Calibrating CO2

Out of the box this unit read ~30 ppm low in fresh air (400 vs. ~430
expected, 2026-10-12), and an Aranet4 beside it disagreed by 77-144 ppm, so
calibrate against fresh air, not against another meter, unless that meter
is known-good.

1. Put the monitor outside or at a wide-open window, away from people and
   exhaust, on a power bank or long cable, for **10+ minutes**.
2. Details -> **Calibrate CO2**, set the true level (430 ppm is a good
   outdoor default; use +/-, hold to repeat), press **Calibrate**.
3. The status line shows `Done: +N ppm, set to 430` (the correction applied)
   or why it failed. The correction is stored in the sensor and survives
   power cycles. VOC/NOx restart their ~1 min warm-up.

Automatic self-calibration stays on: it expects the sensor to see fresh air
about once a week. In a room that never gets fresh air it can drag readings
low over time; then recalibrate by hand now and then.
- **Temperature** will read high if the SEN66 sits near the ESP32 or the
  backlight. The sensor supports a temperature offset; not configured yet.

## Layout

```
platformio.ini        board + library pins
include/board_pins.h  every GPIO, with why
include/config.h      °F/°C, backlight, logging, stale timeout
include/aq_bands.h    color band thresholds
include/lv_conf.h     LVGL settings
src/main.cpp          setup/loop: display, UI, sensor task
src/sensor.cpp        SEN66 FreeRTOS task (core 0), retry/reset logic
src/display.cpp       esp_lcd panel (SPI DMA) + LVGL display/touch glue
src/touch.cpp         CST816 touch controller reader
src/calibrate.cpp     Calibrate CO2 screen
src/power.cpp         battery / USB detection, battery mode
src/poweroff.cpp      turning off (deep sleep) and back on by USB or RST
src/ina228.cpp        INA228 power monitor driver
src/power_test.cpp    -DPOWER_TEST measurement sequence
tools/                POWER-Z meter logger, serial logger, power report,
                      make_big_font.py (makes src/font_reading_88.c),
                      fw_version.py (stamps the version into the build),
                      push_update.py + ota_target.py (install now / push a
                      build over Wi-Fi: `pio run -t ota`)
src/ota.cpp           firmware updates: GitHub releases and pushed builds
.github/workflows/release.yml  builds and publishes a release for a vX.Y.Z tag
src/font_reading_88.c the Large layout's 88 px digits (generated)
src/wifisetup.cpp     Wi-Fi setup screen (steps, QR code, live status)
src/settings.cpp      settings + Wi-Fi credentials in NVS
src/web.cpp           web server + JSON API
include/web_page.h    the web page (HTML/CSS/JS, self-contained)
src/net_time.cpp      Wi-Fi, setup hotspot, mDNS, SNTP clock
src/ui.cpp            dashboard + details screens
src/large_alerts.cpp  which problem readings go first in Large
src/trend.cpp         trend chart screen
src/history.cpp       1 h / 24 h rolling averages, saved to LittleFS
src/longlog.cpp       5-minute / hourly long-term log on LittleFS
include/ui_theme.h    shared colors and LVGL helpers
docs/HARDWARE.md      board/sensor facts with sources
```

## Possible next steps

- Temperature offset for self-heating
- MQTT / Home Assistant
- Longer battery life: SEN66 duty cycling, ESP32 sleep between samples
- SD card logging (shares the LCD's SPI bus)
