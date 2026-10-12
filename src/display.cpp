#include <Arduino.h>
#include <lvgl.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "display.h"

#include "board_pins.h"
#include "config.h"

namespace {

// Landscape: 320x240. 0/2 = portrait, 1/3 = landscape.
constexpr uint8_t kRotation = 1;

// Panel init is done by panelInit() below, not by LovyanGFX's init lists.
//
// Why (all measured 2026-10-12 by reading the panel's registers back):
//  - LovyanGFX's list runner sends a command and then delay()s with the SPI
//    transaction still open. On Arduino core 3.3.12 every command followed
//    by such a delay was lost: SWRESET, SLPOUT and DISPON never took effect,
//    while commands without a delay (NORON, INVON, COLMOD, MADCTL) did. The
//    panel stayed asleep with the display off: lit backlight, no image.
//  - It only ever "worked" because Waveshare's factory firmware had woken
//    the panel, and the ST7789T3's RESET has no GPIO on this board (pulled
//    up, shared with touch), so that state survived every ESP32 reset and
//    reflash until the first power cycle.
// So the list is empty, and panelInit() sends each command in its own
// transaction, closed before any delay.
class PanelST7789T3 : public lgfx::Panel_ST7789 {
 protected:
  const uint8_t* getInitCommands(uint8_t) const override { return nullptr; }
};

class Lgfx : public lgfx::LGFX_Device {
  PanelST7789T3 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;
  lgfx::Touch_CST816S touch_;

 public:
  Lgfx() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      // Waveshare's IDF demo runs 80 MHz; 40 MHz is the conservative choice
      // on GPIO-matrix-routed pins and is still ~30 ms per full frame.
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      // Reads go over the panel's SDA line (it has no SDO), so the health check
      // in displayCheck() can see whether the panel is awake.
      cfg.spi_3wire = true;
      cfg.use_lock = true;
      // No DMA. On Arduino core 3.3.12 / ESP-IDF 5.5 with LovyanGFX 1.2.32,
      // bulk writes (>= 1 KB, i.e. every LVGL flush) go through LovyanGFX's
      // own GDMA register code and never show: with the panel awake, LVGL
      // flushed real frames ~28x/s onto a black screen while fills (register
      // path) drew fine, and re-enabling DMA reproduced it (2026-10-12).
      // Without DMA, pixels go through the SPI data registers like fills do.
      cfg.dma_channel = 0;
      cfg.pin_sclk = PIN_LCD_SCLK;
      cfg.pin_mosi = PIN_LCD_MOSI;
      cfg.pin_miso = PIN_LCD_MISO;
      cfg.pin_dc = PIN_LCD_DC;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = PIN_LCD_CS;
      cfg.pin_rst = PIN_LCD_RST;
      cfg.pin_busy = -1;
      cfg.panel_width = 240;
      cfg.panel_height = 320;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.readable = true;  // for displayCheck()
      cfg.invert = true;      // IPS panel: Waveshare sends INVON
      cfg.rgb_order = false;  // RGB
      cfg.dlen_16bit = false;
      cfg.bus_shared = true;  // SD card on the same SPI bus
      panel_.config(cfg);
    }
    {
      auto cfg = light_.config();
      cfg.pin_bl = PIN_LCD_BL;
      cfg.invert = false;
      cfg.freq = 5000;
      cfg.pwm_channel = 7;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
    {
      auto cfg = touch_.config();
      cfg.x_min = 0;
      cfg.x_max = 239;
      cfg.y_min = 0;
      cfg.y_max = 319;
      cfg.pin_int = PIN_TOUCH_INT;
      cfg.pin_rst = PIN_TOUCH_RST;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.i2c_port = 0;  // SEN66 has I2C1 (Wire1) to itself
      cfg.i2c_addr = TOUCH_I2C_ADDR;
      cfg.pin_sda = PIN_TOUCH_SDA;
      cfg.pin_scl = PIN_TOUCH_SCL;
      cfg.freq = 400000;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
    setPanel(&panel_);
  }
};

Lgfx tft;

// Two partial buffers of 1/10 screen each in internal RAM.
constexpr int kBufLines = 24;
constexpr size_t kBufPixels = 320 * kBufLines;
uint16_t buf1[kBufPixels];
uint16_t buf2[kBufPixels];

void flush(lv_display_t* disp, const lv_area_t* area, uint8_t* px) {
  const uint32_t w = lv_area_get_width(area);
  const uint32_t h = lv_area_get_height(area);
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  // LVGL renders native-endian RGB565; LovyanGFX byte-swaps for the panel.
  tft.writePixels(reinterpret_cast<lgfx::rgb565_t*>(px), w * h);
  tft.endWrite();
  lv_display_flush_ready(disp);
}

void readTouch(lv_indev_t*, lv_indev_data_t* data) {
  uint16_t x, y;
  if (tft.getTouch(&x, &y)) {
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

// Waveshare's factory init for this panel (Arduino_GFX 1.5.0's ST7789
// sequence, which their demos and the shipped firmware use), one command
// per transaction so no command is left in flight across a delay.
struct PanelCmd {
  uint8_t cmd;
  uint8_t len;
  uint8_t data[14];
  uint8_t delayMs;
};
constexpr PanelCmd kPanelInit[] = {
    {0x01, 0, {}, 150},                              // SWRESET; >= 120 ms before SLPOUT
    {0x11, 0, {}, 120},                              // SLPOUT
    {0x3A, 1, {0x55}, 0},                            // COLMOD: 16 bpp
    {0xB0, 2, {0x00, 0xF0}, 0},                      // RAMCTRL
    {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}, 0},    // PORCTRL
    {0xB7, 1, {0x35}, 0},                            // GCTRL
    {0xBB, 1, {0x19}, 0},                            // VCOMS
    {0xC0, 1, {0x2C}, 0},                            // LCMCTRL
    {0xC2, 1, {0x01}, 0},                            // VDVVRHEN
    {0xC3, 1, {0x12}, 0},                            // VRHS
    {0xC4, 1, {0x20}, 0},                            // VDVS
    {0xC6, 1, {0x0F}, 0},                            // FRCTRL2: 60 Hz
    {0xD0, 2, {0xA4, 0xA1}, 0},                      // PWCTRL1
    {0xE0, 14, {0xF0, 0x09, 0x13, 0x12, 0x12, 0x2B, 0x3C,
                0x44, 0x4B, 0x1B, 0x18, 0x17, 0x1D, 0x21}, 0},  // PVGAMCTRL
    {0xE1, 14, {0xF0, 0x09, 0x13, 0x0C, 0x0D, 0x27, 0x3B,
                0x44, 0x4D, 0x0B, 0x17, 0x17, 0x1D, 0x21}, 0},  // NVGAMCTRL
    {0x13, 0, {}, 10},                               // NORON
    {0x29, 0, {}, 20},                               // DISPON
};

void panelInit() {
  for (const PanelCmd& c : kPanelInit) {
    tft.startWrite();
    tft.writeCommand(c.cmd);
    for (uint8_t i = 0; i < c.len; i++) tft.writeData(c.data[i]);
    tft.endWrite();  // waits for the bus and raises CS before any delay
    if (c.delayMs) delay(c.delayMs);
  }
  // LovyanGFX's own settings: INVON (cfg.invert), then COLMOD + MADCTL.
  tft.invertDisplay(false);
  tft.setRotation(kRotation);
}

// Panel power mode (RDDPM) read back over SDA. On this board the 3-wire read
// arrives shifted left by one bit (the top bit is lost), so shift it back.
// Awake and showing: sleep out (0x10) | normal (0x08) | display on (0x04).
constexpr uint8_t kPanelAwake = 0x10 | 0x04;

uint8_t panelPowerMode() {
  return static_cast<uint8_t>(tft.getPanel()->readCommand(0x0A, 0, 1) >> 1);
}

#ifdef DISPLAY_SELFTEST
// Bring-up aid (build with -DDISPLAY_SELFTEST), shown before LVGL starts:
// red via the fill path for 1 s, then yellow/cyan stripes pushed with the
// same calls as flush() for 2 s. Red but no stripes = bulk pixel writes are
// broken; neither = panel asleep or backlight; both but no dashboard = LVGL.
void selftestPattern() {
  delay(3000);  // let the USB serial port reconnect so the log is seen
  Serial.println("[display] selftest: red, then stripes");
  tft.fillScreen(TFT_RED);
  delay(1000);
  const int w = tft.width();
  for (int y0 = 0; y0 < tft.height(); y0 += kBufLines) {
    for (int i = 0; i < w * kBufLines; i++) {
      buf1[i] = ((y0 + i / w) / 20) % 2 ? 0x07FF : 0xFFE0;  // cyan / yellow
    }
    tft.startWrite();
    tft.setAddrWindow(0, y0, w, kBufLines);
    tft.writePixels(reinterpret_cast<lgfx::rgb565_t*>(buf1), w * kBufLines);
    tft.endWrite();
  }
  delay(2000);
  tft.fillScreen(TFT_BLACK);
}
#endif

}  // namespace

void displayBegin() {
  const bool ok = tft.init();  // bus, backlight, touch; the panel list is empty
  panelInit();
  tft.setBrightness(kBacklightLevel);
  tft.fillScreen(TFT_BLACK);
  Serial.printf("[display] init %s, %dx%d\n", ok ? "ok" : "FAILED",
                static_cast<int>(tft.width()), static_cast<int>(tft.height()));
#ifdef DISPLAY_SELFTEST
  selftestPattern();
#endif

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });

  lv_display_t* disp = lv_display_create(tft.width(), tft.height());
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(disp, flush);
  lv_display_set_buffers(disp, buf1, buf2, sizeof buf1,
                         LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_indev_t* touch = lv_indev_create();
  lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touch, readTouch);
}

void displayCheck() {
  static uint32_t next = 5000;  // first check ~5 s after boot, then every minute
  if (static_cast<int32_t>(millis() - next) < 0) return;
  next = millis() + 60000;

  const uint8_t pm = panelPowerMode();
  const bool awake = (pm & kPanelAwake) == kPanelAwake;
  static bool firstLogged = false;
  if (!firstLogged || !awake) {
    firstLogged = true;
    Serial.printf("[display] panel pm=%02X (%s), backlight duty %lu\n", pm,
                  awake ? "awake" : "NOT awake",
                  static_cast<unsigned long>(ledcRead(PIN_LCD_BL)));
  }
  if (!awake) {
    // The panel lost its init (power glitch, or it never took): redo it and
    // redraw everything.
    panelInit();
    tft.setBrightness(kBacklightLevel);
    lv_obj_invalidate(lv_screen_active());
    Serial.printf("[display] panel re-initialized, pm now %02X\n", panelPowerMode());
  }
}