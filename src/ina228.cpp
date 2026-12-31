#include <Arduino.h>
#include <Wire.h>

#include "ina228.h"

namespace {

constexpr uint8_t kAddr = 0x40;  // A1 and A0 pads bridged to G, as shipped
// The operator's module (GODIYMODULES INA228, Amazon B0GX5HM4X3) has an
// R002 shunt. Adafruit's #5832 would be 0.015.
constexpr double kShuntOhm = 0.002;

constexpr uint8_t kRegConfig = 0x00;
constexpr uint8_t kRegAdcConfig = 0x01;
constexpr uint8_t kRegShuntCal = 0x02;
constexpr uint8_t kRegVbus = 0x05;
constexpr uint8_t kRegCurrent = 0x07;
constexpr uint8_t kRegPower = 0x08;
constexpr uint8_t kRegEnergy = 0x09;
constexpr uint8_t kRegCharge = 0x0A;
constexpr uint8_t kRegManufacturer = 0x3E;  // "TI" = 0x5449
constexpr uint8_t kRegDevice = 0x3F;        // bits 15..4 = 0x228

constexpr uint16_t kConfigReset = 1u << 15;
constexpr uint16_t kConfigResetAccumulators = 1u << 14;
// ADCRANGE = 1: +-40.96 mV full scale in 78 nV steps, i.e. +-20 A and 39 uA
// steps across 2 mOhm; the finer of the two ranges.
constexpr uint16_t kConfig = 1u << 4;
// Continuous shunt + bus (MODE 0xB), 1052 us conversions for both (code 5),
// averaged over 128 (code 4): a result every ~270 ms, smoothing out the
// SEN66's 2 ms current pulses.
constexpr uint16_t kAdcConfig = (0xB << 12) | (5 << 9) | (5 << 6) | 4;
// The same, averaged over 16 (code 2): a result every ~34 ms. Off, nothing
// pulses, and the wake-up check wants a reading from after it woke.
constexpr uint16_t kSleepAdcConfig = (0xB << 12) | (5 << 9) | (5 << 6) | 2;
// SHUNT_CAL = 13107.2e6 * R_shunt * CURRENT_LSB, x4 with ADCRANGE = 1.
// CURRENT_LSB ~10 uA: +-5.2 A in the 20-bit result, far above any charge
// current here. The exact LSB follows from the rounded register value.
constexpr double kTargetLsb = 10e-6;
constexpr uint16_t kShuntCal =
    static_cast<uint16_t>(13107.2e6 * kShuntOhm * kTargetLsb * 4 + 0.5);
constexpr double kCurrentLsb = kShuntCal / (13107.2e6 * kShuntOhm * 4);
static_assert(kShuntCal > 0 && kShuntCal < 0x8000, "SHUNT_CAL is a 15-bit register");

char failure[56] = "";  // why the last ina228Begin() failed

bool readReg(uint8_t reg, uint8_t* buf, size_t len) {
  Wire.beginTransmission(kAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint16_t>(kAddr), len) != len) return false;
  for (size_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

bool writeReg(uint8_t reg, uint16_t value) {
  Wire.beginTransmission(kAddr);
  Wire.write(reg);
  Wire.write(static_cast<uint8_t>(value >> 8));
  Wire.write(static_cast<uint8_t>(value));
  return Wire.endTransmission() == 0;
}

// Big-endian register bytes as an unsigned number.
uint64_t value(const uint8_t* buf, size_t len) {
  uint64_t v = 0;
  for (size_t i = 0; i < len; i++) v = (v << 8) | buf[i];
  return v;
}

int64_t signExtend(uint64_t v, int bits) {
  const uint64_t sign = 1ull << (bits - 1);
  return static_cast<int64_t>((v ^ sign) - sign);
}

}  // namespace

bool ina228Begin() {
  // Address-only probe first: a register read of an absent device makes the
  // core log an I2C error, and this runs every 30 s until one is fitted.
  Wire.beginTransmission(kAddr);
  if (Wire.endTransmission() != 0) {
    strlcpy(failure, "nothing answers at 0x40", sizeof failure);
    return false;
  }
  uint8_t maker[2], device[2];
  if (!readReg(kRegManufacturer, maker, 2) || !readReg(kRegDevice, device, 2)) {
    strlcpy(failure, "0x40 answers, but its ID registers do not read", sizeof failure);
    return false;
  }
  if (value(maker, 2) != 0x5449 || (value(device, 2) >> 4) != 0x228) {
    snprintf(failure, sizeof failure, "0x40 is not an INA228 (IDs %04X %04X)",
             static_cast<unsigned>(value(maker, 2)), static_cast<unsigned>(value(device, 2)));
    return false;
  }
  strlcpy(failure, "INA228 setup writes failed", sizeof failure);
  if (!writeReg(kRegConfig, kConfigReset)) return false;
  delay(2);
  if (!writeReg(kRegConfig, kConfig) || !writeReg(kRegAdcConfig, kAdcConfig) ||
      !writeReg(kRegShuntCal, kShuntCal) ||
      !writeReg(kRegConfig, kConfig | kConfigResetAccumulators)) {
    return false;
  }
  failure[0] = '\0';
  return true;
}

const char* ina228Failure() { return failure; }

bool ina228Read(Ina228Reading& out) {
  uint8_t b[5];
  // VBUS and CURRENT hold 20-bit results in bits 23..4; the low bits are 0.
  if (!readReg(kRegVbus, b, 3)) return false;
  out.busV = static_cast<float>((value(b, 3) >> 4) * 195.3125e-6);
  if (!readReg(kRegCurrent, b, 3)) return false;
  out.currentA = static_cast<float>(signExtend(value(b, 3), 24) / 16 * kCurrentLsb);
  if (!readReg(kRegPower, b, 3)) return false;
  out.powerW = static_cast<float>(value(b, 3) * 3.2 * kCurrentLsb);
  if (!readReg(kRegEnergy, b, 5)) return false;
  out.energyJ = value(b, 5) * 16 * 3.2 * kCurrentLsb;
  if (!readReg(kRegCharge, b, 5)) return false;
  out.chargeC = signExtend(value(b, 5), 40) * kCurrentLsb;
  return true;
}

bool ina228SleepSetup() {
  return writeReg(kRegAdcConfig, kSleepAdcConfig) &&
         writeReg(kRegConfig, kConfig | kConfigResetAccumulators);
}

bool ina228KeptSleepSetup() {
  uint8_t adc[2], cal[2];
  return readReg(kRegAdcConfig, adc, 2) && readReg(kRegShuntCal, cal, 2) &&
         value(adc, 2) == kSleepAdcConfig && value(cal, 2) == kShuntCal;
}

bool ina228ReadCurrent(float& amps) {
  uint8_t b[3];
  if (!readReg(kRegCurrent, b, 3)) return false;
  amps = static_cast<float>(signExtend(value(b, 3), 24) / 16 * kCurrentLsb);
  return true;
}

bool ina228ReadCharge(double& coulombs) {
  uint8_t b[5];
  if (!readReg(kRegCharge, b, 5)) return false;
  coulombs = signExtend(value(b, 5), 40) * kCurrentLsb;
  return true;
}
