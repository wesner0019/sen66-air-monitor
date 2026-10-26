#pragma once

// TI INA228 power monitor on the board's onboard I2C bus (Wire, GPIO48/47,
// shared with the touch controller). Set up for the operator's GODIYMODULES
// module (2 mOhm shunt; kShuntOhm in ina228.cpp). Call only from loop():
// Wire has no lock, and touch uses it from the same task.
//
// Register map from TI's datasheet as encoded in Adafruit's driver
// (Adafruit_INA228 / Adafruit_INA2xx): MSB first, 20-bit results in the top
// of 24-bit registers, 40-bit charge/energy accumulators.

#include <stdint.h>

struct Ina228Reading {
  float busV;      // VBUS terminal: the battery voltage once it is joined to
                   // VIN+; ~0 if it is left open
  float currentA;  // + = VIN+ -> VIN-, i.e. the battery discharging as wired
  float powerW;    // magnitude
  double chargeC;  // running total since ina228Begin(), + = discharged
  double energyJ;  // running total since ina228Begin(), either direction
};

// Finds and configures the chip at 0x40; false if nothing answers as an
// INA228 there.
bool ina228Begin();

// Why the last ina228Begin() failed ("nothing answers at 0x40", wrong IDs,
// ...), for the log; "" after a success.
const char* ina228Failure();

// Latest averaged results (a new set every ~270 ms); false on an I2C error.
bool ina228Read(Ina228Reading& out);
