#pragma once

#include <lvgl.h>

#include "sensor.h"

// "Calibrate CO2" screen: pick the true CO2 level (fresh air ~430 ppm, or a
// trusted meter's reading) and run a forced recalibration. Cancel returns
// to `backScreen`.
void calibrateBuild(lv_obj_t* backScreen);
void calibrateOpen();

// Live CO2 reading and calibration status; cheap when not on screen.
void calibrateRefresh(const SensorSnapshot& snap);
