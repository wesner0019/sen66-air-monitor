#pragma once

// -DPOWER_TEST build: after a 60 s settle, turns the power savings on one at
// a time, 40 s each, so a USB power meter shows what each is worth. The step
// shows on screen and in the log ("[power] step ..."). Each step adds to the
// ones before. At the end the board restarts and runs normally (the test
// does not repeat until the next power-on or flash).
//
//   1 baseline   2 camera off   3 CPU 80 MHz   4 Wi-Fi max power save
//   5 Wi-Fi off  6 SEN66 idle   7 backlight 10%   8 backlight off
//   9 panel asleep (the backlight blinks once as it starts)

#ifdef POWER_TEST
void powerTestBegin();    // after uiBegin() and sensorBegin()
void powerTestPoll();     // from loop()
bool powerTestWifiOff();  // loop() skips netPoll()/webPoll() while true
#endif
