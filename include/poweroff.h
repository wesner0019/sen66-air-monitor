#pragma once

// Off, for travel or a few weeks in a drawer: the ESP32 in deep sleep, the
// SEN66 idle, screen and Wi-Fi off. Asked for by holding the dashboard's top
// bar for 2 s and confirming (ui.cpp), or POST /api/power/off.
//
// Back on: USB plugged in, or RST. The board cannot sense USB (its 5 V
// reaches no GPIO), so the sleeping board wakes every 30 s for a fraction
// of a second and reads the INA228: on USB the cell no longer carries the
// board (~0 mA, or charging), on battery it carries the awake board (tens
// of mA). Without an INA228 only RST turns it on. RST, or the battery
// running out and USB coming back, is an ordinary start.
//
// Turned off on USB it only goes dark (sensor idle, Wi-Fi off) and sleeps
// once unplugged, so the next plug-in is what turns it on. Sleeping on USB
// would also make the PC see the board come and go every 30 s.
//
// Still drawn while off: the SEN66 idle (3.3 mA, it has no off), the INA228
// (still counting), the DS3231 module and its LED if fitted, and the
// wake-up checks. What it really used is counted by the INA228 and
// reported at the next start (powerOffLast(), the log, the web page).

#include <math.h>
#include <stdint.h>

struct OffReport {
  bool known = false;    // it was off before this start
  uint32_t seconds = 0;  // for how long; 0 = not known (no clock)
  float mAh = NAN;       // from the battery meanwhile; NAN = not known
  // The part of `seconds` that mAh covers: woken by USB, up to the last
  // check that found it on battery (after the plug-in USB charges the cells).
  uint32_t batterySeconds = 0;
  bool byUsb = false;    // woken by USB, else RST or the battery ran out
  // A wake-up check (byUsb only, 0 / NAN if none ran): ms awake before it
  // looked, and the board's current then.
  uint32_t checkMs = 0;
  float checkMa = NAN;
};

// First thing in setup(): after a wake-up check that finds no USB, back to
// sleep (never returns).
void powerOffEarly();
// In setup(), after powerBegin() and ds3231Begin(): logs how long it was off
// and what it used.
void powerOffBegin();

// Why it cannot turn off now (an update installing or checking itself), or
// nullptr.
const char* powerOffBlocked();
// Turns off from the next loop() (after a moment, so the screen can say so).
// False when blocked.
bool powerOffRequest();
// Asked for and not done yet: the screen shows "Turning off".
bool powerOffRequested();
// First in loop(): true while off, when loop() must do nothing else.
bool powerOffPoll();
// Whether to turn it on again needs RST: no battery monitor to see USB.
bool powerOffNeedsRst();

OffReport powerOffLast();
