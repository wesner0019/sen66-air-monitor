# Hardware reference

Collected 2026-10-07 from primary sources: Waveshare's schematic and
wiki, Sensirion's datasheet and driver source, Espressif docs. Facts marked
**unconfirmed** could not be checked against a primary source or need a
bench test.

## Sources

- Waveshare wiki: https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-2
- Waveshare schematic: https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-2/ESP32-S3-Touch-LCD-2-SchDoc.pdf
- Waveshare pinout image: https://www.waveshare.com/w/upload/5/5d/ESP32-S3-Touch-LCD-2-details-inter.png
- Waveshare product page (both SKUs): https://www.waveshare.com/esp32-s3-touch-lcd-2.htm?sku=29668
- SEN6x datasheet v1.0: https://sensirion.com/media/documents/FAFC548D/6AC50BC5/PS_DS_SEN6x.pdf
- SEN66 Arduino driver: https://github.com/Sensirion/arduino-i2c-sen66
- QMI8658A datasheet Rev A: https://files.waveshare.com/upload/5/5f/QMI8658A_Datasheet_Rev_A.pdf
- ESP32-S3 datasheet v2.2: https://documentation.espressif.com/esp32-s3_datasheet_en.pdf
- TMI3112H (3V3 buck) datasheet V1.1: https://atta.szlcsc.com/upload/public/pdf/source/20240902/EFB512F16215DB87183693D71CD6B202.pdf
- esp32-camera driver (PWDN handling): https://github.com/espressif/esp32-camera/blob/master/driver/esp_camera.c
- Espressif esp_lcd (the driver this firmware uses, as Waveshare's IDF demo does): https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/lcd/index.html
- DS3231 datasheet (Maxim, register map and status bits): https://www.analog.com/media/en/technical-documentation/data-sheets/DS3231.pdf
- ETA6098 datasheet V1.1 (ETA Solutions, www.etasolution.com; the operator's copy, 2026-11-10: no public link could be fetched)

## Waveshare ESP32-S3-Touch-LCD-2

- **SoC:** bare ESP32-S3R8 chip with 8 MB octal PSRAM in-package; GPIO33-37
  are taken by the PSRAM. Flash: W25Q128 16 MB, QIO.
- **USB:** native (GPIO19/20 straight to USB-C), no UART bridge.
- **`-C` SKU:** the same PCB bundled with an OV5640 camera. The 24-pin camera
  connector is on both.
- **3V3 rail:** 2 A buck converter; see [Power](#power).

| Function | GPIO | Notes |
|---|---|---|
| LCD SCLK / MOSI | 39 / 38 | SPI2, shared with SD card |
| LCD CS / DC | 45 / 42 | 45 is a strapping pin |
| LCD RST | none | shared net with touch reset, 10k pull-up; optional R16 link to GPIO0 (**unconfirmed** whether fitted) |
| Backlight | 1 | active high via SS8050, PWM |
| SD card CS / MISO | 41 / 40 | same SPI bus as the LCD |
| Onboard I2C SDA / SCL | 48 / 47 | 4.7k pull-ups; CST816D touch at 0x15, QMI8658 IMU at **0x6B**. Add-ons: INA228 0x40, DS3231 0x68 (+ module EEPROM 0x57) |
| Touch INT | 46 | strapping pin; Waveshare demos poll instead |
| IMU INT1 | 3 | strapping pin |
| Camera SCCB SDA / SCL | 21 / 16 | 4.7k pull-ups (R5/R4); **used for the SEN66** |
| Camera data/clock | 2, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 | on header |
| Camera PWDN | 17 | 10k pull-down |
| Battery sense | 5 | 200k/100k divider: volts = ADC volts x 3 |
| UART0 TX / RX | 43 / 44 | on header |
| Completely free | 18 | on header |

LCD: ST7789T3, 240x320 IPS, native portrait, RGB order, color inversion ON,
no offsets. Waveshare's IDF demo clocks SPI at 80 MHz; this project uses
40 MHz.

Panel behaviour learned on the bench (2026-10-12):

- **The panel is never reset by the ESP32.** Its RESET has no GPIO (shared
  pulled-up net with touch reset), so it keeps whatever state it was last
  given across ESP32 resets and reflashes; only a power cycle or a software
  reset (SWRESET, 0x01) clears it. Test display changes after an
  unplug/replug.
- **It can be read back** over its SDA line in 3-wire mode (there is no
  SDO): RDDID returns `85 85 ..`. On this board 8-bit status reads arrive
  shifted left by one bit. RDDPM (0x0A) = `0x1C` after the shift means
  sleep out, normal mode, display on.
- **Init that works from power-on:** esp_lcd's ST7789 defaults (SWRESET,
  wait >= 120 ms, SLPOUT, MADCTL, COLMOD), then INVON and DISPON, with RGB
  element order and the panel's factory register values. Verified after a
  cold power cycle and right after flashing, 2026-10-12.
- **Touch (CST816D, 0x15)** reports native portrait coordinates (x 0..239,
  y 0..319). In this firmware's landscape orientation: screen x = raw y,
  screen y = 239 - raw x (corner taps logged raw (194,15) top-left,
  (206,309) top-right, (2,311) bottom-right, (48,23) bottom-left). Register
  0xFE = 1 disables its auto-sleep so polling always gets an answer.

### Why the SEN66 is not on the onboard I2C bus

The QMI8658's SA0 pin is tied to GND in the schematic, which per the Rev A
datasheet (section 16.3.1) selects address **0x6B**. Waveshare's own demo code
uses 0x6B too. The SEN66's address is fixed at 0x6B. Two devices at the same
address on one bus cannot work. The older QMI8658C v0.6 datasheet states the
opposite mapping; the newer datasheet and working demo code agree on 0x6B.
To double-check on hardware, an I2C scan of 48/47 should find {0x15, 0x6B}.

GPIO21/16 is the camera's SCCB pair and already has pull-ups. The ESP32-S3
has only two I2C controllers: touch uses I2C0 and the SEN66 uses I2C1.
If the camera is ever used, it can share I2C1 with the SEN66: OV5640 is at
0x3C and OV2640 at 0x30. Start `Wire1` first, then call `esp_camera_init` with
`pin_sccb_sda = -1, sccb_i2c_port = 1` (**unconfirmed** in practice).

## Power

### The 3V3 header pin

The header's 3V3 pin is the board's main 3.3 V rail. It has no fuse or
current limit of its own. The rail comes from U7, a **TMI3112H 2 A
synchronous buck** (2.7–5.5 V in; R24 100k / R27 22k set ~3.33 V). The
2 A is shared by everything onboard: the ESP32-S3, flash, PSRAM, backlight,
and the camera's 2.8 V / 1.5 V LDOs (RT9166A). Whatever those leave over is
available on the pin.

The buck is fed from USB 5 V through an MBR230 Schottky diode, or from the
battery through an AO3401 P-FET (power path; see
[Battery backup](#battery-backup)).

### Power path (read from the schematic, 2026-10-20)

- **USB:** the 5V net -> D1 (MBR230 Schottky) -> VCC, the buck's input.
- **Battery:** VBAT -> Q1 (AO3401 P-FET) -> VCC. Q1's gate *is* the 5V net,
  with R25 (10k) to GND: with USB in, the gate is high and the battery is
  disconnected, so the board never runs from the cell while on USB; without
  USB, R25 pulls the gate low and the battery takes over.
- **Charger:** U6 ETA6098 (switching; the operator read the chip's marking,
  2026-11-10), VIN = 5V, output to VBAT. From its datasheet (V1.1):
  - Charges to **4.2 V** (4.16-4.24 V), preset in the chip. This board's
    measures 4.17 V.
  - **Fast charge 2 A**: ISET is R15 = 82k, the datasheet's own example for
    2 A (150k gives 1.2 A). Below 2.9 V on the cell it charges at 200 mA.
  - **Stops when the current falls under 130 mA** for 16 s. A fixed figure,
    not a fraction of the charge current.
  - **Starts again when the cell is 160 mV under its charge voltage**: about
    4.01 V here, 4.00-4.08 V over the datasheet's range.
  - No enable pin and no timer are described. ISET at 1 V is listed as "stop
    charging", and the datasheet shows the current being adjusted by a PWM
    voltage fed into ISET through a resistor; neither is wired on this board.
  - If the 5 V input sags to 4.4 V it lowers the charge current to hold it
    there, and it lowers it above 85 C on the chip.
  - Draws 1 uA from the cell when idle. Detects a missing battery.
  - BATS is its voltage sense pin, meant to run to the battery's + terminal
    by its own wire. Here it is on the VBAT node on the PCB, with nothing in
    series between that node and J4 or header P2 pin 14, so resistance in
    the battery leads is not compensated. STAT only drives LED1.
- **Measured charge** (one 18650 through the INA228 on add-on wiring,
  2026-10-26 10:52-16:33): the charger held constant voltage from start to
  finish. All 68 five-minute readings fit V = 4.172 V - 0.571 ohm x I
  within 12 mV, from 0.85 A at 3.69 V down to 0.12 A at 4.10 V. So the
  current was set by ~0.57 ohm of wiring between the board's VBAT and the
  module's VIN+ (where VBUS is read), not by ISET, and the ~0.7-0.8 A seen
  that morning was the wiring's figure too. The charger stopped at ~120 mA
  after 5.7 h (~2000 mAh in, counted and integrated alike). The cell then
  rested at 4.03 V, roughly 80% charged, and the firmware's count said 79%.
  A full charge needs low-resistance battery leads.

  The datasheet explains every part of it. The charger stops at 130 mA, and
  130 mA through 0.57 ohm is 0.074 V, so the cell is at 4.17 - 0.07 = 4.10 V
  when it stops: the 4.08-4.10 V the operator sees. At rest that settles to
  4.03 V, just above the 4.01 V at which the charger starts again, so it
  tops up now and then and never gets further. To finish within ~0.02 V of
  the charger's voltage the leads need to total under ~0.15 ohm.
- **With good leads the charge current will be 2 A**, not the ~0.8 A seen so
  far. That is 0.77C for one 2600 mAh cell, fast for a cell of unknown make,
  and 0.38C each for two in parallel. It needs a USB supply good for ~2.2 A
  (a weaker one just charges slower), and leads and holder contacts good for
  2 A. Changing R15 to 150k would set 1.2 A.
- **Battery sense:** BAT_ADC (GPIO5) is R19 200k / R20 100k from **VBAT**:
  it measures the cell, not the supply.
- **The 5V net reaches no GPIO.** Firmware alone cannot tell USB from
  battery; this project uses an INA228 in the battery lead (README
  "Battery"). 5V is on header P1 pin 14, VBAT on P2 pin 14, and the onboard
  I2C bus (GPIO48 SDA / GPIO47 SCL) on P2 pins 6 / 5.

### Budget

| Load (at 3.3 V) | Typical | Peak | Source |
|---|---|---|---|
| SEN66, measuring | 90 mA (110 mA max average) | 300–350 mA, 2 ms pulses | SEN6x datasheet, Table 12 |
| SEN66, idle | 3.3 mA (4.6 mA for the first 10 s) | — | SEN6x datasheet |
| ESP32-S3 CPU, Wi-Fi off, 160–240 MHz | ~28–108 mA depending on load | — | ESP32-S3 datasheet, Table 5-9 (excludes PSRAM) |
| ESP32-S3 Wi-Fi receiving | 88–91 mA | — | ESP32-S3 datasheet, Table 5-7 |
| ESP32-S3 Wi-Fi transmitting | — | 283–340 mA (340 at 802.11b, 21 dBm) | ESP32-S3 datasheet, Table 5-7 |
| Backlight | not documented; measure it | — | — |
| Camera, if plugged in (see below) | not measured | — | — |
| **Whole device, Wi-Fi connected, screen on** | **134 mA at 5 V = 0.68 W (measured)**, ~180 mA at 3.3 V | **~800 mA** if every peak coincides (estimate) | POWER-Z KM003C, 2026-10-20 |

Measured at the USB input (5.06 V) with a `-DPOWER_TEST` build, each step
added to the ones before: CPU 240 -> 80 MHz saves 12 mA, Wi-Fi max modem
sleep 7 mA, Wi-Fi off 8 mA more, SEN66 idle 51 mA, backlight 78% -> 10%
24 mA, backlight off 4 mA more, LCD panel asleep 4 mA; 27 mA is left with
all of that. Camera power-down changed nothing (none fitted). The SEN66's
pulsed draw is why a meter swings +-13 mA while it measures.

The regulator has plenty of headroom for this project. The limits that
bite first are on its input side:

- **USB supply.** Running the buck near its 2 A output would draw
  ~1.5 A from 5 V (estimate, ~90% efficiency), and battery charging
  draws from the same USB input. A laptop USB 2.0 port supplies 500 mA.
  This build is well under that, but use a real 5 V charger once a
  battery is charging.
- **Battery voltage.** On battery the buck needs some headroom. Below
  ~3.4–3.5 V on the cell, the rail can sag under the SEN66's 3.15 V
  minimum (inference from the topology, not measured). Treat ~3.5 V as
  empty. Battery voltage is on GPIO5; multiply the ADC reading by 3.
- **Charger IC.** ETA6098, as on the schematic (Waveshare's component image
  says ETA6096). Set for 2 A; see "Charger" above.

### Camera power-down (-C kit)

GPIO17 is the camera's PWDN line, and the board pulls it **low** through
10k. Espressif's camera driver treats PWDN as active-high: high = powered
down, low = running. So **a plugged-in camera is powered whenever the
board is on**, even though this firmware never uses it. The firmware
drives GPIO17 high at boot (since 2026-10-20), which is harmless with no
camera fitted. A camera's draw in either state has not been measured (this
unit has none).

### Battery backup

- **Connector:** MX1.25, single-cell 3.7 V LiPo.
- **Switchover:** with USB present the buck runs from 5 V; when USB is
  removed, the P-FET connects the battery. Verified 2026-10-26: no reset
  (uptime ran on), battery mode within ~2 s, back to USB within ~2 s of
  replugging. The operator saw the screen flicker around the unplug.
- **Measured on one 18650** (INA228, 2026-10-26, nearly empty cell):
  120-175 mA out of the cell at 3.39 V in battery mode, ~0.5 W, in line
  with the USB-side measurement below.
- **Runtime:** 0.68 W normally, 0.47 W in the firmware's battery mode
  (measured at USB): ~1.5 days on two 18650s in parallel (~18 Wh usable).
  The SEN66 is the largest load while it measures (~0.25 W). For longer
  runtime, stop it between samples (3.3 mA idle), at the cost of warm-up
  time on each restart.

## DS3231 clock module (optional)

The board has no battery-backed RTC (the ESP32's own RTC keeps time across a
reset only, on an RC oscillator). The add-on is a DS3231SN on an "HW-084"
board (ZS-042 layout), wired as in README "Clock module". From the datasheet
(Figure 1, status register 0Fh):

- I2C address 0x68, fixed. Time in BCD at 00h-06h; hours bit 6 = 12-hour
  mode (bit 5 then = PM), month bit 7 = century. The firmware writes UTC in
  24-hour mode.
- Writing the seconds register restarts the countdown chain; the other time
  registers must follow within 1 s (the firmware writes all seven at once).
- **OSF** (0Fh bit 7) is set whenever the oscillator stops, e.g. the first
  power-up or a power cut with no or a flat coin cell, and stays set until
  written 0. Set = the time is not to be trusted.
- **EN32kHz** (0Fh bit 3) is 1 at power-up: a 32.768 kHz square wave on the
  32K pin. The module pulls that pin up, so the firmware turns it off.
- The module's charge path (diode + ~200 ohm from VCC to the cell) is meant
  for an LIR2032 on 5 V. At 3.3 V it is mostly reverse-biased, but a CR2032
  must not be charged at all, so remove it; see README.

Verified on the operator's board 2026-10-26: the clock was set 0.55 s after
boot (before Wi-Fi), and after a 2.5-minute power cut on the coin cell
alone the RTC was 0 s off at the first SNTP sync.

## Sensirion SEN66

- **Supply:** 3.15-3.6 V (absolute max 3.6 V; older documents say 3.45 V).
  90 mA typical / 110 mA max while measuring; 300-350 mA peaks for 2 ms.
- **I2C:** address 0x6B, max 100 kHz, no clock stretching (it NACKs while
  busy). External pull-ups are required (the board's 4.7k on 21/16 serve).
  SDA/SCL tolerate 5 V, but pull up to 3.3 V.
- **Connector pinout:** 1 VDD, 2 GND, 3 SDA, 4 SCL, 5 GND (internally tied
  to 2), 6 VDD (internally tied to 1).
- **Timing:** first result ~1.1 s after start; new data every ~1 s (raw CO2
  every 5 s, interpolated). NOx reads "unknown" for up to 11 s and CO2 for
  up to 6 s. PM is stable after 30 s.
- **Gas index warm-up (measured 2026-10-12, sensor 6DD74FA9BBA09A53):** after
  a device reset, VOC and NOx index read **0**, outside their specified
  1–500 range, for ~48 s (VOC) and ~60 s (NOx). The firmware treats index
  values below 1 as "not available" (`gasIndex()` in `sensor.cpp`). VOC then
  ramps 1 -> ~57 within 25 s on its way toward its 100 baseline.
- **Unknown values:** the raw value is 0xFFFF (unsigned fields) or 0x7FFF
  (signed). The driver's float `readMeasuredValues()` does not check for
  these and turns them into 6553.5 ug/m3, 3276.7, etc. This firmware uses
  `readMeasuredValuesAsIntegers()` and maps them to NAN. Driver 1.3.0 had the
  wrong command ID for that call; require 1.3.1+.
- **CO2 calibration** (driver docs): forced recalibration
  (`performForcedCo2Recalibration`) needs idle mode, >= 600 ms after
  stopping; it returns `correction + 0x8000` or `0xFFFF` on failure, and is
  persistent across resets/power cycles. ASC is on by default. Sensor
  altitude (pressure compensation) is set with `setSensorAltitude` in idle
  mode; this firmware sets it after every reset. First fresh-air check of
  sensor 6DD74FA9BBA09A53 read 400 ppm, about 30 ppm low.
- **Device Reset** works only in idle mode, so `startSensor()` calls
  `stopMeasurement()` first. After an ESP32-only reboot the sensor is still
  measuring.
- **Blocking calls:** the driver waits inside the call: reset 1.2 s, stop
  1.4 s, start 50 ms, reads 20 ms. That is why the sensor has its own task.
