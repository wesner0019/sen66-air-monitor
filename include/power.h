#pragma once

// Battery and power source, from an INA228 in the battery's + lead (README
// "Battery"). Without one the board cannot tell USB from battery (its USB
// 5 V reaches no GPIO; GPIO5 only measures the cell), so it assumes USB and
// never saves power.
//
// On battery: CPU 240 -> 80 MHz and Wi-Fi max modem sleep (here), and the
// backlight dims to 10% after 30 s without a touch (ui.cpp). Measured
// 2026-10-20 with a POWER-Z at 5 V: 134 mA -> 94 mA once dimmed. On USB
// everything runs as before.
//
// Build flag -DPOWER_FORCE_BATTERY: battery mode without a monitor, to
// measure the savings on USB.
//
// Charge level: counted (coulomb counting) from the INA228's CHARGE
// register, which integrates the current in hardware, against the capacity
// set on the web page. The count is started from the voltage when nothing
// else is known, and pulled back to the voltage on battery when the two
// disagree by > 20 points. It is saved to NVS, so a restart while charging
// (when the voltage says nothing) keeps it.
//
// 100% is where the charger stops, which is short of the cell's rated
// capacity (on the operator's board the cell rests at 4.03 V, ~83%). Once
// the charger has stopped and the cell rests on USB, the level is read from
// the resting voltage and remembered as "full"; the percentage shown is the
// level relative to that. Time left still comes from the charge really held.

#include <stdint.h>

enum class PowerSource : uint8_t {
  Unknown,  // no battery monitor: treated as USB
  Usb,
  Battery,
};

enum class LevelFrom : uint8_t {
  None,     // unknown
  Voltage,  // the cell voltage alone
  Count,    // counted since an anchor
};

struct BatteryStatus {
  bool monitor = false;      // INA228 found
  bool charging = false;     // on USB with charge current flowing into the cell
  float volts = 0;           // NAN when unknown
  // 0..100, where 100 is what the charger delivers: counted once anchored,
  // else from the voltage. NAN when unknown, e.g. charging with no count yet:
  // the charger has to hold the cell above its resting voltage (3.76 V
  // charging vs 3.39 V on battery, 2026-10-26), so the voltage alone would
  // read high.
  float percent = 0;
  LevelFrom percentFrom = LevelFrom::None;
  float fullOfRated = 100;   // what 100% is, as a percent of the capacity setting
  float currentMa = 0;       // + = discharging (running the board), - = charging
  float mAhUsed = 0;         // since the switch to battery
  uint32_t onBatteryS = 0;   // since the switch to battery
  float hoursLeft = 0;       // on battery, from the ~5 min average drain; NAN otherwise
};

void powerBegin();  // after displayBegin(), which starts Wire
void powerPoll();   // from loop(); reads the monitor once a second

PowerSource powerSource();
bool powerSaving();  // battery mode is on
BatteryStatus batteryStatus();

// Drops the counted level and where the charger stops (another cell, or a
// count gone wrong): it starts again from the voltage (after a minute on
// battery or resting on USB) and from the next time the charger finishes.
void powerForgetLevel();

// Turning off (poweroff.h): saves the level and leaves the INA228 counting
// from 0 while the board sleeps. powerBegin() then takes what it counted off
// the level; powerSleepMah() is that charge (NAN if not known: no monitor,
// or its count was lost to a power cut).
void powerPrepareSleep();
float powerSleepMah();
