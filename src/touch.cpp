#include <Arduino.h>
#include <Wire.h>

#include "touch.h"

#include "board_pins.h"

namespace {

// CST816 registers: 0x02 finger count, then X high/low, Y high/low (12-bit
// coordinates, the top bits of the high bytes carry event flags).
constexpr uint8_t kRegFingers = 0x02;
// Non-zero disables auto-sleep.
constexpr uint8_t kRegDisAutoSleep = 0xFE;
constexpr uint32_t kI2cHz = 400000;

bool readRegs(uint8_t reg, uint8_t* buf, size_t len) {
  Wire.beginTransmission(TOUCH_I2C_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint16_t>(TOUCH_I2C_ADDR), len) != len) {
    return false;
  }
  for (size_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

}  // namespace

bool touchBegin() {
  Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, kI2cHz);
  Wire.beginTransmission(TOUCH_I2C_ADDR);
  Wire.write(kRegDisAutoSleep);
  Wire.write(0x01);
  const bool ok = Wire.endTransmission() == 0;
  Serial.printf("[touch] CST816 %s\n", ok ? "found" : "not answering");
  return ok;
}

bool touchRead(uint16_t& x, uint16_t& y) {
  uint8_t d[5];
  if (!readRegs(kRegFingers, d, sizeof d) || (d[0] & 0x0F) == 0) return false;
  x = static_cast<uint16_t>(((d[1] & 0x0F) << 8) | d[2]);
  y = static_cast<uint16_t>(((d[3] & 0x0F) << 8) | d[4]);
  return true;
}
