#pragma once

// Battery-backed DS3231 real-time clock on the board's onboard I2C bus (Wire,
// GPIO48/47, shared with touch and the INA228). Set up for the operator's
// module: AITRIP 3-pack, Amazon B09KPC8JZQ, an "HW-084" board (ZS-042
// layout) with a DS3231SN, a CR2032 holder and an AT24C32 EEPROM at 0x57
// that this firmware does not use. Call only from setup()/loop(): Wire has
// no lock, and touch uses it from the same task.
//
// The RTC holds UTC. At boot it sets the system clock, so the time is right
// after a power cut before (or without) Wi-Fi, and history and the long-term
// log carry on at once instead of waiting for SNTP. After every SNTP sync the
// RTC is rewritten from it. Without a module, or when it lost its time (no
// or a flat coin cell during a power cut), the clock waits for SNTP as
// before.

// Looks for the module and sets the clock from it. After displayBegin()
// (which starts the bus), before loop() resumes history.
void ds3231Begin();

// Writes the time after an SNTP sync; looks for a module fitted later every
// 30 s. Cheap; call every loop() pass.
void ds3231Poll();

bool ds3231Found();
