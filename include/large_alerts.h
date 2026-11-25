#pragma once

// The Large layout shows problem readings ahead of the operator's own
// layout: every reading that is yellow, orange or red, worst color first
// and, within a color, by health effect (kHealthRank). The saved tileOrder
// is never touched, so it is back on the screen once the readings are good.
//
// A reading has to keep a worse color for 10 s to count and a better one
// for 60 s to stop counting: one sitting on a limit would otherwise swap
// the big tile every second (humidity crossed its limit 18 times and VOC 15
// times in a week of 20-minute averages, 2026-11-25).
//
// loop() task only, like the UI it serves.

#include <stdint.h>

#include "aq_bands.h"
#include "history.h"

// Call with every reading's band while the sensor is running (not while it
// warms up: the first minute's numbers are not settled).
void largeAlertsUpdate(const Band (&bands)[kMetricCount], uint32_t nowMs);

// `saved` with the problem readings moved to the front, ranked. The same
// as `saved` when there are none.
void largeAlertsOrder(const uint8_t (&saved)[kMetricCount], uint8_t (&out)[kMetricCount]);

// The operator chose what to look at: the current problem readings step
// aside. Each counts again once it gets worse, or was good in between.
void largeAlertsDismiss();
