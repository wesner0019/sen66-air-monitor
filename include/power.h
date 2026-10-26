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

#include <stdint.h>

enum class PowerSource : uint8_t {
  Unknown,  // no battery monitor: treated as USB
  Usb,
  Battery,
};

struct BatteryStatus {
  bool monitor = false;      // INA228 found
  bool charging = false;     // on USB with charge current flowing into the cell
  float volts = 0;           // NAN when unknown
  // 0..100, from voltage; NAN when unknown, and while charging: the charger
  // has to hold the cell above its resting voltage (3.76 V charging vs 3.39 V
  // on battery, 2026-10-26), so the number would read high.
  float percent = 0;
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
