#pragma once

#include <stdint.h>

// CST816D capacitive touch controller on the onboard I2C bus (Wire, I2C0,
// GPIO48/47), polled; INT (GPIO46) is unused, as in Waveshare's demos.

// Starts Wire on the touch pins and keeps the controller from auto-sleeping
// (asleep, it ignores I2C until touched). Returns false if it did not answer.
bool touchBegin();

// Raw coordinates in the panel's native portrait frame: x 0..239 across the
// short side, y 0..319 along the long side. False when not touched.
bool touchRead(uint16_t& x, uint16_t& y);
