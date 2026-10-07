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
- A LovyanGFX config for this board (community, untested): https://github.com/mrRobot62/esp32-s3-touch-lcd-2

## Waveshare ESP32-S3-Touch-LCD-2

- **SoC:** bare ESP32-S3R8 chip with 8 MB octal PSRAM in-package; GPIO33-37
  are taken by the PSRAM. Flash: W25Q128 16 MB, QIO.
- **USB:** native (GPIO19/20 straight to USB-C), no UART bridge.
- **`-C` SKU:** the same PCB bundled with an OV5640 camera. The 24-pin camera
  connector is on both.
- **3V3 rail:** TMI3112H 2 A synchronous buck, fed from USB 5V through a
  Schottky diode or from the battery through a P-FET. On battery below
  ~3.4 V the rail can sag under the SEN66's 3.15 V minimum (inference).

| Function | GPIO | Notes |
|---|---|---|
| LCD SCLK / MOSI | 39 / 38 | SPI2, shared with SD card |
| LCD CS / DC | 45 / 42 | 45 is a strapping pin |
| LCD RST | none | shared net with touch reset, 10k pull-up; optional R16 link to GPIO0 (**unconfirmed** whether fitted) |
| Backlight | 1 | active high via SS8050, PWM |
| SD card CS / MISO | 41 / 40 | same SPI bus as the LCD |
| Onboard I2C SDA / SCL | 48 / 47 | 4.7k pull-ups; CST816D touch at 0x15, QMI8658 IMU at **0x6B** |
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
- **Unknown values:** the raw value is 0xFFFF (unsigned fields) or 0x7FFF
  (signed). The driver's float `readMeasuredValues()` does not check for
  these and turns them into 6553.5 ug/m3, 3276.7, etc. This firmware uses
  `readMeasuredValuesAsIntegers()` and maps them to NAN. Driver 1.3.0 had the
  wrong command ID for that call; require 1.3.1+.
- **Device Reset** works only in idle mode, so `startSensor()` calls
  `stopMeasurement()` first. After an ESP32-only reboot the sensor is still
  measuring.
- **Blocking calls:** the driver waits inside the call: reset 1.2 s, stop
  1.4 s, start 50 ms, reads 20 ms. That is why the sensor has its own task.
