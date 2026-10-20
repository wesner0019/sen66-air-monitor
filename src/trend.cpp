// Full-screen trend chart for one metric:
//
//   < CO2 ppm                [trash] [ 1 h ]   <- pill toggles 1 h / 24 h
//   now 512   min 480   max 640
//   650 |          ____/\__
//   550 |  ___/\__/
//   450 |_/
//       -1 h      -30 min      now
//
// The trash button clears all trend history after a confirmation.
// Tap anywhere except the buttons to go back. The line takes the color of the
// latest value's air-quality band (or comfort level, for temperature and
// humidity). The y axis auto-scales to the data, with
// a minimum span so sensor noise does not fill the whole chart.

#include <Arduino.h>
#include <lvgl.h>
#include <math.h>

#include "trend.h"

#include "aq_bands.h"
#include "longlog.h"
#include "net_time.h"
#include "settings.h"
#include "ui_theme.h"

namespace {

struct MetricInfo {
  const char* title;
  int decimals;      // now/min/max line
  float chartScale;  // lv_chart stores int32: keeps the PMs' 0.1 resolution
  float step;        // y-axis bounds are rounded to this
  float minSpan;     // smallest y range shown; a multiple of step
};

const MetricInfo kInfo[] = {
    {"CO2 ppm", 0, 1.0f, 50.0f, 200.0f},
    {"PM1.0 ug/m3", 1, 10.0f, 1.0f, 5.0f},
    {"PM2.5 ug/m3", 1, 10.0f, 1.0f, 5.0f},
    {"PM4.0 ug/m3", 1, 10.0f, 1.0f, 5.0f},
    {"PM10 ug/m3", 1, 10.0f, 1.0f, 5.0f},
    {"VOC index", 0, 1.0f, 10.0f, 50.0f},
    {"NOx index", 0, 1.0f, 5.0f, 10.0f},
    {"Temp", 1, 10.0f, 1.0f, 4.0f},  // title gets the unit at draw time
    {"Humidity %", 0, 1.0f, 5.0f, 20.0f},
};
static_assert(sizeof kInfo / sizeof *kInfo == kMetricCount, "one entry per Metric");

constexpr int32_t kAxisWidth = 36;
constexpr int32_t kAxisGap = 4;

lv_obj_t* screen;
lv_obj_t* backTo;
lv_obj_t* title;
lv_obj_t* rangeLabel;
lv_obj_t* stats;
lv_obj_t* chart;
lv_chart_series_t* series;
lv_obj_t* yLabels[3];  // top, middle, bottom
lv_obj_t* xLeft;
lv_obj_t* xMid;
lv_obj_t* emptyNote;

Metric shown = Metric::Co2;
// 1 h and 24 h come from the history rings; 7 d from the long-term log.
enum class View : uint8_t { Hour, Day, Week };
View view = View::Hour;

// 7 days in kTrendPoints buckets of 42 min, computed from the 5-minute log
// only when it gains a record (reading ~44 KB of flash is not free).
constexpr uint32_t kWeekBucketS = 7 * 86400 / kTrendPoints;
float weekCache[kLogFields * kTrendPoints];
uint32_t weekCacheVersion = UINT32_MAX;
time_t weekCacheFrom = 0;

// Metric order -> long-term log field.
const LogField kLogFieldOf[] = {LogField::Co2,  LogField::Pm1, LogField::Pm25,
                                LogField::Pm4,  LogField::Pm10, LogField::Voc,
                                LogField::Nox,  LogField::TempC, LogField::Rh};
static_assert(sizeof kLogFieldOf / sizeof *kLogFieldOf == kMetricCount,
              "one entry per Metric");

void loadWeek(time_t now) {
  const time_t from = now - now % kWeekBucketS -
                      static_cast<time_t>(kTrendPoints - 1) * kWeekBucketS;
  if (from == weekCacheFrom && weekCacheVersion == longLogVersion()) return;
  longLogSeries(from, kWeekBucketS, kTrendPoints, weekCache);
  weekCacheFrom = from;
  weekCacheVersion = longLogVersion();
}
bool dirty = true;
uint32_t drawnVersion = 0;

void formatValue(char* out, size_t size, float value, int decimals) {
  if (isnan(value)) {
    strlcpy(out, "--", size);
  } else {
    snprintf(out, size, "%.*f", decimals, value);
  }
}

// Whole numbers without a decimal point; halves (e.g. a PM2.5 midpoint) keep it.
void formatAxis(char* out, size_t size, float value) {
  const bool whole = fabsf(value - roundf(value)) < 0.05f;
  snprintf(out, size, whole ? "%.0f" : "%.1f", value);
}

void onBack(lv_event_t*) { lv_screen_load(backTo); }

void onRange(lv_event_t*) {
  view = view == View::Hour  ? View::Day
         : view == View::Day ? View::Week
                             : View::Hour;
  dirty = true;
  trendRefresh();
}

// The message box's buttons delete their own box, hence close_async.
void onClearCancel(lv_event_t* e) {
  lv_msgbox_close_async(static_cast<lv_obj_t*>(lv_event_get_user_data(e)));
}

void onClearConfirm(lv_event_t* e) {
  historyClear(millis());
  lv_msgbox_close_async(static_cast<lv_obj_t*>(lv_event_get_user_data(e)));
  dirty = true;
  trendRefresh();
}

lv_obj_t* addDialogButton(lv_obj_t* box, const char* text, lv_color_t color,
                          lv_event_cb_t cb) {
  lv_obj_t* button = lv_msgbox_add_footer_button(box, text);
  lv_obj_set_style_bg_color(button, color, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, box);
  return button;
}

// Clearing is irreversible (it also deletes the saved copy), so it asks
// first. A null parent makes the box modal: taps outside it are swallowed
// instead of reaching the screen's "back".
void onClearAsk(lv_event_t*) {
  lv_obj_t* box = lv_msgbox_create(nullptr);
  lv_obj_set_width(box, 280);
  lv_obj_set_style_bg_color(box, kTileBg, 0);
  lv_obj_set_style_border_color(box, kMutedText, 0);
  lv_obj_set_style_border_width(box, 1, 0);
  lv_obj_set_style_text_color(box, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(lv_msgbox_get_header(box), LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(lv_msgbox_get_footer(box), LV_OPA_TRANSP, 0);
  lv_msgbox_add_title(box, "Clear trend history?");
  lv_msgbox_add_text(box,
                     "Deletes the 1 h and 24 h history for all readings, "
                     "including the saved copy. The long-term log (7 d and "
                     "older) is kept. Can't be undone.");
  addDialogButton(box, "Cancel", kGridLine, onClearCancel);
  addDialogButton(box, "Clear", bandColor(Band::Bad), onClearConfirm);
}

// Header buttons are real buttons: clicks on them do not bubble up to the
// screen's "back".
lv_obj_t* addHeaderButton(lv_obj_t* header, lv_event_cb_t cb) {
  lv_obj_t* button = lv_button_create(header);
  lv_obj_set_style_bg_color(button, kTileBg, 0);
  lv_obj_set_style_border_color(button, kMutedText, 0);
  lv_obj_set_style_border_width(button, 1, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(button, 14, 0);
  lv_obj_set_style_pad_ver(button, 4, 0);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, nullptr);
  return button;
}

void buildHeader() {
  lv_obj_t* header = uiContainer(screen);
  lv_obj_set_size(header, lv_pct(100), 28);
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(header, 8, 0);

  title = lv_label_create(header);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
  lv_obj_set_flex_grow(title, 1);

  lv_obj_t* trash = lv_label_create(addHeaderButton(header, onClearAsk));
  lv_label_set_text(trash, LV_SYMBOL_TRASH);
  lv_obj_set_style_text_font(trash, &lv_font_montserrat_14, 0);

  rangeLabel = lv_label_create(addHeaderButton(header, onRange));
  lv_obj_set_style_text_font(rangeLabel, &lv_font_montserrat_14, 0);
}

void buildChart() {
  lv_obj_t* row = uiContainer(screen);
  lv_obj_set_width(row, lv_pct(100));
  lv_obj_set_flex_grow(row, 1);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, kAxisGap, 0);

  lv_obj_t* axis = uiContainer(row);
  lv_obj_set_size(axis, kAxisWidth, lv_pct(100));
  const lv_align_t aligns[3] = {LV_ALIGN_TOP_RIGHT, LV_ALIGN_RIGHT_MID,
                                LV_ALIGN_BOTTOM_RIGHT};
  for (int i = 0; i < 3; i++) {
    yLabels[i] = lv_label_create(axis);
    lv_obj_set_style_text_font(yLabels[i], &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(yLabels[i], kMutedText, 0);
    lv_obj_align(yLabels[i], aligns[i], 0, 0);
  }

  chart = lv_chart_create(row);
  lv_obj_set_height(chart, lv_pct(100));
  lv_obj_set_flex_grow(chart, 1);
  lv_obj_set_clickable(chart, false);  // taps fall through to "back"
  lv_obj_set_scrollable(chart, false);
  lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(chart, kTrendPoints);
  lv_chart_set_div_line_count(chart, 3, 0);  // top / middle / bottom
  lv_obj_set_style_bg_color(chart, kTileBg, 0);
  lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(chart, 0, 0);
  lv_obj_set_style_radius(chart, 0, 0);
  lv_obj_set_style_pad_hor(chart, 2, 0);
  lv_obj_set_style_pad_ver(chart, 3, 0);
  lv_obj_set_style_line_color(chart, kGridLine, LV_PART_MAIN);
  lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
  // No dot per point: 240 of them would just blur the line.
  lv_obj_set_style_width(chart, 0, LV_PART_INDICATOR);
  lv_obj_set_style_height(chart, 0, LV_PART_INDICATOR);
  series = lv_chart_add_series(chart, bandColor(Band::Unknown),
                               LV_CHART_AXIS_PRIMARY_Y);

  emptyNote = lv_label_create(chart);
  lv_label_set_text(emptyNote, "Collecting data...");
  lv_obj_set_style_text_color(emptyNote, kMutedText, 0);
  lv_obj_center(emptyNote);
}

void buildTimeAxis() {
  lv_obj_t* row = uiContainer(screen);
  lv_obj_set_size(row, lv_pct(100), 14);

  xLeft = lv_label_create(row);
  xMid = lv_label_create(row);
  lv_obj_t* xRight = lv_label_create(row);
  lv_label_set_text(xRight, "now");
  for (lv_obj_t* label : {xLeft, xMid, xRight}) {
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(label, kMutedText, 0);
  }
  lv_obj_align(xLeft, LV_ALIGN_LEFT_MID, kAxisWidth + kAxisGap, 0);
  // Centered under the plot, not under the whole row.
  lv_obj_align(xMid, LV_ALIGN_CENTER, (kAxisWidth + kAxisGap) / 2, 0);
  lv_obj_align(xRight, LV_ALIGN_RIGHT_MID, 0, 0);
}

}  // namespace

void trendBuild(lv_obj_t* backScreen) {
  backTo = backScreen;
  screen = uiScreen();
  lv_obj_set_scrollable(screen, false);
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(screen, 4, 0);
  lv_obj_add_event_cb(screen, onBack, LV_EVENT_CLICKED, nullptr);

  buildHeader();

  stats = lv_label_create(screen);
  lv_obj_set_style_text_font(stats, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(stats, kMutedText, 0);

  buildChart();
  buildTimeAxis();
}

void trendOpen(Metric metric) {
  shown = metric;
  dirty = true;
  lv_screen_load(screen);
  trendRefresh();
}

void trendRefresh() {
  if (lv_screen_active() != screen) return;
  // Settings change colors (limits) and axis labels (12/24 h clock).
  static uint32_t drawnSettings = 0;
  static uint32_t drawnLog = 0;
  if (!dirty && historyVersion() == drawnVersion &&
      settingsVersion() == drawnSettings && longLogVersion() == drawnLog) {
    return;
  }
  drawnSettings = settingsVersion();
  drawnLog = longLogVersion();
  dirty = false;
  drawnVersion = historyVersion();

  const MetricInfo& info = kInfo[static_cast<size_t>(shown)];
  const Settings& s = settings();
  const bool isTemp = shown == Metric::Temp;
  const bool fahrenheit = isTemp && s.useFahrenheit;
  if (isTemp) {
    lv_label_set_text(title, fahrenheit ? LV_SYMBOL_LEFT " Temp \xC2\xB0""F"
                                        : LV_SYMBOL_LEFT " Temp \xC2\xB0""C");
  } else {
    lv_label_set_text_fmt(title, LV_SYMBOL_LEFT " %s", info.title);
  }
  const bool week = view == View::Week;
  lv_label_set_text(rangeLabel, view == View::Hour  ? "1 h"
                                : view == View::Day ? "24 h"
                                                    : "7 d");
  const time_t now = clockNow();
  if (now != 0) {
    // Wall-clock times (dates for the week) at the left edge and middle.
    const time_t span = view == View::Hour  ? 3600
                        : view == View::Day ? 86400
                                            : 7 * 86400;
    char left[12], mid[12];
    if (week) {
      formatDate(left, sizeof left, now - span);
      formatDate(mid, sizeof mid, now - span / 2);
    } else {
      formatClock(left, sizeof left, now - span);
      formatClock(mid, sizeof mid, now - span / 2);
    }
    lv_label_set_text(xLeft, left);
    lv_label_set_text(xMid, mid);
  } else {
    lv_label_set_text(xLeft, view == View::Hour  ? "-1 h"
                             : view == View::Day ? "-24 h"
                                                 : "-7 d");
    lv_label_set_text(xMid, view == View::Hour  ? "-30 min"
                            : view == View::Day ? "-12 h"
                                                : "-3.5 d");
  }

  float values[kTrendPoints];
  if (week) {
    // The long-term log needs the clock; without it the week is empty.
    if (now != 0) {
      loadWeek(now);
      const float* row = weekCache +
          static_cast<size_t>(kLogFieldOf[static_cast<size_t>(shown)]) * kTrendPoints;
      for (size_t i = 0; i < kTrendPoints; i++) values[i] = row[i];
    } else {
      for (float& v : values) v = NAN;
    }
  } else {
    historyCopy(shown, view == View::Hour ? TrendRange::Hour : TrendRange::Day,
                values);
  }
  // Comfort is judged on the stored degC value; the chart shows the unit.
  float latestStored = NAN;
  for (float& v : values) {
    if (isnan(v)) continue;
    latestStored = v;
    if (fahrenheit) v = v * 9.0f / 5.0f + 32.0f;
  }
  float lo = INFINITY;
  float hi = -INFINITY;
  float latest = NAN;
  size_t valid = 0;
  for (float v : values) {
    if (isnan(v)) continue;
    lo = fminf(lo, v);
    hi = fmaxf(hi, v);
    latest = v;
    valid++;
  }
  const bool empty = valid == 0;

  // Y range: data plus 10% headroom, rounded out to `step`, never below 0,
  // and at least `minSpan` tall (centered on the data).
  float axisLo = 0.0f;
  float axisHi = info.minSpan;
  if (!empty) {
    const float pad = (hi - lo) * 0.1f;
    // Only temperature can go below zero.
    const float floorAt = isTemp ? -INFINITY : 0.0f;
    axisLo = fmaxf(floorAt, floorf((lo - pad) / info.step) * info.step);
    axisHi = ceilf((hi + pad) / info.step) * info.step;
    if (axisHi - axisLo < info.minSpan) {
      const float mid = (lo + hi) / 2.0f;
      axisLo = fmaxf(floorAt, floorf((mid - info.minSpan / 2.0f) / info.step) *
                                  info.step);
      axisHi = axisLo + info.minSpan;
    }
  }
  lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y,
                          lroundf(axisLo * info.chartScale),
                          lroundf(axisHi * info.chartScale));

  int32_t points[kTrendPoints];
  for (size_t i = 0; i < kTrendPoints; i++) {
    points[i] = isnan(values[i]) ? LV_CHART_POINT_NONE
                                 : lroundf(values[i] * info.chartScale);
  }
  lv_chart_set_series_values(chart, series, points, kTrendPoints);
  Band band;
  if (isTemp) {
    band = comfortBand(comfortFor(latestStored, s.tempComfortC));
  } else if (shown == Metric::Rh) {
    band = comfortBand(comfortFor(latestStored, s.humidityComfort));
  } else {
    band = bandFor(latest, s.limits[static_cast<size_t>(shown)]);
  }
  lv_chart_set_series_color(chart, series, bandColor(band));
  lv_chart_refresh(chart);

  const float axisValues[3] = {axisHi, (axisLo + axisHi) / 2.0f, axisLo};
  for (int i = 0; i < 3; i++) {
    char text[12];
    formatAxis(text, sizeof text, axisValues[i]);
    lv_label_set_text(yLabels[i], text);
  }

  if (empty) {
    lv_label_set_text(stats, "");
  } else {
    char now[12], min[12], max[12];
    formatValue(now, sizeof now, latest, info.decimals);
    formatValue(min, sizeof min, lo, info.decimals);
    formatValue(max, sizeof max, hi, info.decimals);
    lv_label_set_text_fmt(stats, "now %s     min %s     max %s", now, min, max);
  }
  // A line needs two points: the first bucket of each range (15 s / 6 min)
  // would otherwise be a blank chart.
  lv_obj_set_hidden(emptyNote, valid >= 2);
}
