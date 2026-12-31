// LCD via Espressif's esp_lcd (ST7789T3 over SPI2, DMA), touch via the
// CST816 reader in touch.cpp, and the LVGL display/input glue on top.
//
// Why esp_lcd and not LovyanGFX (until 2026-10-12): on Arduino core 3.3.12
// LovyanGFX's own register-level SPI code failed three ways on this board
// (GDMA writes never reached the panel; init commands followed by a delay
// were dropped, leaving the panel asleep; and a black screen right after
// flashing with the panel reporting itself awake). esp_lcd ships with the
// core and is what Waveshare's own ESP-IDF demo uses on this panel.

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_io_spi.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_st7789.h>
#include <lvgl.h>

#include "display.h"

#include "board_pins.h"
#include "config.h"
#include "settings.h"
#include "touch.h"

namespace {

// Driven in landscape: 320x240. Swap X/Y plus mirror X is the orientation
// used so far (MADCTL MV|MX), dashboard right way up.
constexpr int kWidth = 320;
constexpr int kHeight = 240;
constexpr int kNativeWidth = 240;  // portrait panel: 240 across
constexpr uint32_t kSpiHz = 40 * 1000 * 1000;
constexpr uint32_t kBacklightPwmHz = 5000;
constexpr uint8_t kBacklightBits = 8;

// Two partial buffers of 1/10 screen each, DMA-capable internal RAM.
constexpr int kBufLines = 24;
constexpr size_t kBufBytes = kWidth * kBufLines * 2;
uint8_t* buf1;
uint8_t* buf2;

esp_lcd_panel_handle_t panel;
lv_display_t* display;
volatile bool transferDone = true;  // for the self-test, before LVGL runs

// Runs in the SPI ISR when a draw_bitmap transfer has gone out: the buffer
// is free again.
bool onTransferDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*,
                    void*) {
  transferDone = true;
  if (display) lv_display_flush_ready(display);
  return false;
}

// LVGL renders RGB565 byte-swapped (big-endian, as the panel expects on the
// wire), so the buffer goes out as is; flush_ready comes from the DMA ISR.
void flush(lv_display_t*, const lv_area_t* area, uint8_t* px) {
  esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1,
                            area->y2 + 1, px);
}

// The CST816 reports the panel's native portrait frame (x 0..239 across,
// y 0..319 along). Maps a touch onto LVGL's landscape coordinates.
void mapTouch(uint16_t rx, uint16_t ry, int32_t& x, int32_t& y) {
  x = ry;
  y = (kNativeWidth - 1) - rx;
  x = x < 0 ? 0 : (x >= kWidth ? kWidth - 1 : x);
  y = y < 0 ? 0 : (y >= kHeight ? kHeight - 1 : y);
}

void readTouch(lv_indev_t*, lv_indev_data_t* data) {
  uint16_t rx = 0, ry = 0;
  const bool pressed = touchRead(rx, ry);
  int32_t x = 0, y = 0;
  if (pressed) {
    mapTouch(rx, ry, x, y);
    data->point.x = x;
    data->point.y = y;
  }
  data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
#ifdef TOUCH_DEBUG
  static bool wasPressed = false;
  if (pressed && !wasPressed) {
    Serial.printf("[touch] raw x=%u y=%u -> screen x=%ld y=%ld\n", rx, ry,
                  static_cast<long>(x), static_cast<long>(y));
  }
  wasPressed = pressed;
#endif
}

void initPanel() {
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_LCD_MOSI;
  bus.miso_io_num = -1;  // write-only; GPIO40 belongs to the SD card
  bus.sclk_io_num = PIN_LCD_SCLK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = kBufBytes;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

  esp_lcd_panel_io_spi_config_t ioCfg = {};
  ioCfg.cs_gpio_num = PIN_LCD_CS;
  ioCfg.dc_gpio_num = PIN_LCD_DC;
  ioCfg.spi_mode = 0;
  ioCfg.pclk_hz = kSpiHz;
  ioCfg.trans_queue_depth = 10;
  ioCfg.on_color_trans_done = onTransferDone;
  ioCfg.lcd_cmd_bits = 8;
  ioCfg.lcd_param_bits = 8;
  esp_lcd_panel_io_handle_t io;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
      static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &ioCfg, &io));

  esp_lcd_panel_dev_config_t panelCfg = {};
  panelCfg.reset_gpio_num = PIN_LCD_RST;  // -1: no GPIO, so reset = SWRESET
  panelCfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  panelCfg.bits_per_pixel = 16;
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panelCfg, &panel));

  // The panel's RESET has no GPIO, so this is a software reset. ST7789:
  // wait >= 120 ms after SWRESET before SLPOUT (sent by panel_init).
  ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
  delay(150);
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));  // IPS panel
  ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, true));
  ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, false));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
}

void initBacklight() {
  // Held low through deep sleep (displayPrepareDeepSleep()) until now.
  gpio_hold_dis(static_cast<gpio_num_t>(PIN_LCD_BL));
  ledcAttach(PIN_LCD_BL, kBacklightPwmHz, kBacklightBits);
  ledcWrite(PIN_LCD_BL, settings().backlight);
}

// Fills the whole screen with one RGB565 color, blocking. Used before LVGL
// runs (screen clear, self-test).
void fillScreen(uint16_t rgb565) {
  const uint16_t wire = static_cast<uint16_t>((rgb565 << 8) | (rgb565 >> 8));
  uint16_t* px = reinterpret_cast<uint16_t*>(buf1);
  for (size_t i = 0; i < kBufBytes / 2; i++) px[i] = wire;
  for (int y = 0; y < kHeight; y += kBufLines) {
    while (!transferDone) {
    }
    transferDone = false;
    esp_lcd_panel_draw_bitmap(panel, 0, y, kWidth, y + kBufLines, buf1);
  }
  while (!transferDone) {
  }
}

#ifdef DISPLAY_SELFTEST
// Bring-up aid (build with -DDISPLAY_SELFTEST): red, green, blue for 1 s
// each before LVGL starts. Wrong colors = panel color order/inversion;
// nothing = panel or backlight.
void selftest() {
  delay(3000);  // let the USB serial port reconnect so the log is seen
  Serial.println("[display] selftest: red, green, blue");
  for (uint16_t color : {0xF800, 0x07E0, 0x001F}) {
    fillScreen(color);
    delay(1000);
  }
}
#endif

#ifdef TOUCH_DEBUG
// Touch mapping check (build with -DTOUCH_DEBUG): numbered crosshairs in the
// corners on the top layer, which also swallows taps so screens don't
// change. Tap 1-4 in order; each press logs raw and mapped coordinates.
void showTouchTargets() {
  lv_obj_t* layer = lv_layer_top();
  lv_obj_t* shield = lv_obj_create(layer);
  lv_obj_remove_style_all(shield);
  lv_obj_set_size(shield, kWidth, kHeight);
  lv_obj_set_clickable(shield, true);

  struct Target { lv_align_t align; int dx, dy; const char* text; };
  const Target targets[] = {
      {LV_ALIGN_TOP_LEFT, 4, 4, "+1"},
      {LV_ALIGN_TOP_RIGHT, -4, 4, "2+"},
      {LV_ALIGN_BOTTOM_RIGHT, -4, -4, "3+"},
      {LV_ALIGN_BOTTOM_LEFT, 4, -4, "+4"},
  };
  for (const Target& t : targets) {
    lv_obj_t* label = lv_label_create(shield);
    lv_label_set_text(label, t.text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFF4040), 0);
    lv_obj_align(label, t.align, t.dx, t.dy);
  }
  lv_obj_t* prompt = lv_label_create(shield);
  lv_label_set_text(prompt, "Touch test: tap the + of 1, 2, 3, 4");
  lv_obj_set_style_text_color(prompt, lv_color_hex(0xFF4040), 0);
  lv_obj_set_style_bg_color(prompt, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(prompt, LV_OPA_COVER, 0);
  lv_obj_center(prompt);
}
#endif

}  // namespace

void displayBegin() {
  buf1 = static_cast<uint8_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_DMA));
  buf2 = static_cast<uint8_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_DMA));

  initPanel();
  fillScreen(0x0000);  // clear the panel's power-on noise before lighting it
  initBacklight();
  touchBegin();
  Serial.println("[display] esp_lcd ST7789 up, 320x240");
#ifdef DISPLAY_SELFTEST
  selftest();
#endif

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });

  display = lv_display_create(kWidth, kHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565_SWAPPED);
  lv_display_set_flush_cb(display, flush);
  lv_display_set_buffers(display, buf1, buf2, kBufBytes,
                         LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_indev_t* touch = lv_indev_create();
  lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touch, readTouch);

#ifdef TOUCH_DEBUG
  showTouchTargets();
#endif
}

void displaySetBrightness(uint8_t level) { ledcWrite(PIN_LCD_BL, level); }

void displaySetSleep(bool sleep) {
  const esp_err_t err = esp_lcd_panel_disp_sleep(panel, sleep);
  if (err != ESP_OK) Serial.printf("[display] sleep(%d): %s\n", sleep, esp_err_to_name(err));
  // ST7789: no commands for 120 ms after SLPOUT (LVGL may flush next).
  if (!sleep) delay(120);
}

void displayPrepareDeepSleep() {
  ledcDetach(PIN_LCD_BL);
  pinMode(PIN_LCD_BL, OUTPUT);
  digitalWrite(PIN_LCD_BL, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(PIN_LCD_BL));
}
