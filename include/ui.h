#pragma once

#include "sensor.h"

// Builds the dashboard and details screens. Call after displayBegin().
void uiBegin();

// Refreshes every label from a snapshot. Cheap; call a few times a second.
void uiUpdate(const SensorSnapshot& snap);
