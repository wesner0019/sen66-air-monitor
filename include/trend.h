#pragma once

#include <lvgl.h>

#include "history.h"

// Builds the trend screen. Tapping it returns to `backScreen`.
void trendBuild(lv_obj_t* backScreen);

// Shows the trend chart for one metric.
void trendOpen(Metric metric);

// Redraws the chart if it is on screen and history changed. Cheap otherwise.
void trendRefresh();
