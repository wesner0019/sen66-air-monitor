#include <Arduino.h>
#include <ArduinoJson.h>
#include <WebServer.h>
#include <WiFi.h>
#include <lvgl.h>
#include <math.h>

#include <utility>

#include "web.h"

#include "config.h"
#include "ds3231.h"
#include "history.h"
#include "longlog.h"
#include "net_time.h"
#include "ota.h"
#include "power.h"
#include "poweroff.h"
#include "sensor.h"
#include "settings.h"
#include "web_page.h"

namespace {

WebServer server(80);

// JSON keys and history decimals, in Metric order.
const char* const kMetricKeys[] = {"co2", "pm1", "pm25", "pm4", "pm10",
                                   "voc", "nox", "temp", "rh"};
const int kMetricDecimals[] = {0, 1, 1, 1, 1, 0, 0, 1, 0};
static_assert(sizeof kMetricKeys / sizeof *kMetricKeys == kMetricCount, "one key per Metric");
static_assert(sizeof kMetricDecimals / sizeof *kMetricDecimals == kMetricCount, "one entry per Metric");

float rounded(float value, int decimals) {
  const float scale = powf(10.0f, decimals);
  return roundf(value * scale) / scale;
}

// NAN -> null; otherwise rounded to `decimals`. Takes the member proxy
// (doc["key"]) by value: assigning through it is what creates the key.
template <typename Slot>
void putNumber(Slot slot, float value, int decimals) {
  if (isnan(value)) {
    slot = nullptr;
  } else {
    slot = rounded(value, decimals);
  }
}

void addNumber(JsonArray array, float value, int decimals) {
  if (isnan(value)) {
    array.add(nullptr);
  } else {
    array.add(rounded(value, decimals));
  }
}

void sendJson(int code, const JsonDocument& doc) {
  String body;
  serializeJson(doc, body);
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", body);
}

void sendError(int code, const char* message) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = message;
  sendJson(code, doc);
}

bool readBody(JsonDocument& doc) {
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok) {
    sendError(400, "Body must be JSON");
    return false;
  }
  return true;
}

void formatMinutes(char* out, size_t size, uint16_t minutes) {
  snprintf(out, size, "%02u:%02u", minutes / 60, minutes % 60);
}

// "HH:MM" -> minutes after midnight; false if malformed.
bool parseMinutes(const char* text, uint16_t& minutes) {
  unsigned h = 0, m = 0;
  if (!text || sscanf(text, "%u:%u", &h, &m) != 2 || h > 23 || m > 59) {
    return false;
  }
  minutes = static_cast<uint16_t>(h * 60 + m);
  return true;
}

void settingsToJson(JsonObject doc) {
  const Settings& s = settings();
  JsonObject limits = doc["limits"].to<JsonObject>();
  for (size_t m = 0; m < kAirMetricCount; m++) {
    JsonArray l = limits[kMetricKeys[m]].to<JsonArray>();
    l.add(s.limits[m].good_max);
    l.add(s.limits[m].moderate_max);
    l.add(s.limits[m].poor_max);
  }
  doc["useFahrenheit"] = s.useFahrenheit;
  doc["use24HourClock"] = s.use24HourClock;
  doc["timeZone"] = s.timeZone;
  doc["backlight"] = s.backlight;
  doc["nightDim"] = s.nightDim;
  char start[6], end[6];
  formatMinutes(start, sizeof start, s.nightStartMin);
  formatMinutes(end, sizeof end, s.nightEndMin);
  doc["nightStart"] = start;
  doc["nightEnd"] = end;
  doc["nightBacklight"] = s.nightBacklight;
  doc["altitude"] = s.altitudeM;
  doc["batteryMah"] = s.batteryMah;
  JsonObject comfort = doc["comfort"].to<JsonObject>();  // degC and %RH
  for (const auto& [key, r] : {std::make_pair("temp", s.tempComfortC),
                               std::make_pair("rh", s.humidityComfort)}) {
    JsonArray a = comfort[key].to<JsonArray>();
    a.add(r.low_far);
    a.add(r.low_ok);
    a.add(r.high_ok);
    a.add(r.high_far);
  }
  JsonArray order = doc["tileOrder"].to<JsonArray>();  // metric keys
  for (uint8_t m : s.tileOrder) order.add(kMetricKeys[m]);
  doc["screenLayout"] = s.screenLayout == ScreenLayout::Large ? "large" : "full";
  char ssid[33], password[65];
  wifiCredentials(ssid, sizeof ssid, password, sizeof password);
  doc["wifiSsid"] = ssid;  // never the password
}

// True when the request came in over the setup hotspot (not the home LAN).
bool viaHotspot() {
  return wifiSetupActive() && server.client().localIP() == WiFi.softAPIP();
}

// Requests from a phone on the hotspot are logged (the 2 s state poll only
// every 30 s), so a setup that stalls shows how far the phone got.
void logHotspotRequest() {
  if (!viaHotspot()) return;
  if (server.uri() == "/api/state") {
    static uint32_t lastLogged = 0;
    if (lastLogged && millis() - lastLogged < 30000) return;
    lastLogged = millis();
  }
  Serial.printf("[web] hotspot: %s %s\n", server.method() == HTTP_POST ? "POST" : "GET",
                server.uri().c_str());
}

const char* setupStepKey(SetupStep step) {
  switch (step) {
    case SetupStep::Off: return "off";
    case SetupStep::WaitingForPhone: return "waiting";
    case SetupStep::PhoneJoined: return "phone";
    case SetupStep::Joining: return "joining";
    case SetupStep::Joined: return "joined";
    case SetupStep::WrongPassword: return "wrongPassword";
    case SetupStep::NotFound: return "notFound";
    case SetupStep::Failed: return "failed";
    case SetupStep::Done: return "done";
  }
  return "off";
}

// no-store: the page changes with firmware updates, and a cached old copy
// against a new API is confusing.
void handleRoot() {
  if (viaHotspot()) Serial.println("[web] setup page opened over the hotspot");
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", kIndexHtml);
}

void handleState() {
  logHotspotRequest();
  const SensorSnapshot snap = sensorSnapshot();
  const AirReading& r = snap.reading;
  JsonDocument doc;

  JsonObject readings = doc["readings"].to<JsonObject>();
  putNumber(readings["co2"], r.co2, 0);
  putNumber(readings["pm1"], r.pm1, 1);
  putNumber(readings["pm25"], r.pm25, 1);
  putNumber(readings["pm4"], r.pm4, 1);
  putNumber(readings["pm10"], r.pm10, 1);
  putNumber(readings["voc"], r.voc, 0);
  putNumber(readings["nox"], r.nox, 0);
  putNumber(readings["tempC"], r.tempC, 2);
  putNumber(readings["rh"], r.rh, 1);

  JsonObject sensor = doc["sensor"].to<JsonObject>();
  sensor["state"] = sensorStateLabel(snap.state);
  sensor["serial"] = snap.serial;
  sensor["samples"] = snap.samples;
  sensor["errors"] = snap.errors;
  sensor["lastError"] = snap.lastError;
  sensor["calibration"] = snap.co2Calibration;
  sensor["ageMs"] = snap.readingAtMs ? millis() - snap.readingAtMs : 0;
  sensor["vocBaseline"] = snap.vocBaseline;

  JsonObject wifi = doc["wifi"].to<JsonObject>();
  char status[40], ip[16];
  formatWifiStatus(status, sizeof status);
  formatIp(ip, sizeof ip);
  wifi["status"] = status;
  wifi["ip"] = ip;
  wifi["connected"] = wifiConnected();
  wifi["rssi"] = wifiRssi();
  wifi["setupHotspot"] = wifiSetupActive();
  const SetupStatus setup = setupStatus();
  JsonObject setupJson = wifi["setup"].to<JsonObject>();
  setupJson["step"] = setupStepKey(setup.step);
  setupJson["ssid"] = setup.ssid;
  setupJson["phones"] = setup.phones;
  setupJson["secondsLeft"] = setup.secondsLeft;

  // Battery numbers are null without a monitor. currentMa: + = discharging.
  JsonObject power = doc["power"].to<JsonObject>();
  const PowerSource source = powerSource();
  power["source"] = source == PowerSource::Battery ? "battery"
                    : source == PowerSource::Usb   ? "usb"
                                                   : "unknown";
  power["saving"] = powerSaving();
  const BatteryStatus battery = batteryStatus();
  power["monitor"] = battery.monitor;
  power["charging"] = battery.charging;
  putNumber(power["volts"], battery.monitor ? battery.volts : NAN, 2);
  putNumber(power["percent"], battery.monitor ? battery.percent : NAN, 0);
  power["percentFrom"] = !battery.monitor                            ? nullptr
                         : battery.percentFrom == LevelFrom::Count   ? "count"
                         : battery.percentFrom == LevelFrom::Voltage ? "voltage"
                                                                     : nullptr;
  putNumber(power["fullOfRated"], battery.monitor ? battery.fullOfRated : NAN, 0);
  putNumber(power["currentMa"], battery.monitor ? battery.currentMa : NAN, 1);
  putNumber(power["mAhUsed"], battery.monitor ? battery.mAhUsed : NAN, 0);
  power["onBatteryS"] = battery.onBatteryS;
  putNumber(power["hoursLeft"], battery.hoursLeft, 1);
  // The last time it was off, if it was before this start (poweroff.h):
  // seconds 0 = not known, mAh null = not known.
  const OffReport off = powerOffLast();
  if (off.known) {
    JsonObject lastOff = power["lastOff"].to<JsonObject>();
    lastOff["seconds"] = off.seconds;
    putNumber(lastOff["mAh"], off.mAh, 1);
    lastOff["batterySeconds"] = off.batterySeconds;
    lastOff["byUsb"] = off.byUsb;
    lastOff["checkMs"] = off.checkMs;
    putNumber(lastOff["checkMa"], off.checkMa, 0);
  } else {
    power["lastOff"] = nullptr;
  }
  power["offNeedsRst"] = powerOffNeedsRst();

  JsonObject clock = doc["clock"].to<JsonObject>();
  char text[28];
  formatDateTime(text, sizeof text);
  clock["valid"] = clockValid();
  clock["epoch"] = static_cast<uint32_t>(clockNow());
  clock["text"] = text;
  clock["source"] = clockSource();
  clock["rtc"] = ds3231Found();

  const OtaStatus ota = otaStatus();
  JsonObject fw = doc["update"].to<JsonObject>();
  fw["version"] = ota.version;
  fw["slot"] = ota.slot;
  fw["release"] = ota.release;
  fw["verifying"] = ota.verifying;
  fw["latest"] = ota.latest;
  fw["available"] = ota.available;
  fw["skipped"] = ota.skipped;
  fw["phase"] = ota.phase == OtaPhase::Checking      ? "checking"
                : ota.phase == OtaPhase::Downloading ? "downloading"
                : ota.phase == OtaPhase::Restarting  ? "restarting"
                                                     : "idle";
  fw["target"] = ota.target;
  fw["progress"] = ota.progress;
  fw["checkedAt"] = static_cast<uint32_t>(ota.checkedAt);
  fw["message"] = ota.message;
  fw["messageAt"] = static_cast<uint32_t>(ota.messageAt);
  fw["auto"] = ota.autoInstall;
  fw["repo"] = kUpdateRepo;
  fw["push"] = ota.pushReady;

  doc["uptimeS"] = millis() / 1000;
  doc["history"] = historyStatus();
  char longLog[48];
  longLogStatus(longLog, sizeof longLog);
  doc["longLog"] = longLog;
  sendJson(200, doc);
}

void handleHistory() {
  const bool day = server.arg("range") == "day";
  const TrendRange range = day ? TrendRange::Day : TrendRange::Hour;
  JsonDocument doc;
  doc["range"] = day ? "day" : "hour";
  doc["bucketSeconds"] = historyBucketSeconds(range);
  doc["now"] = static_cast<uint32_t>(clockNow());
  static float values[kTrendPoints];  // off the 8 KB loop stack
  for (size_t m = 0; m < kMetricCount; m++) {
    historyCopy(static_cast<Metric>(m), range, values);
    JsonArray series = doc[kMetricKeys[m]].to<JsonArray>();
    for (float v : values) addNumber(series, v, kMetricDecimals[m]);
  }
  sendJson(200, doc);
}

// 7 d (20-minute points from the 5-minute log), 30 d (hourly points) or 1 y
// (daily points from the hourly log). Same keys as /api/history.
void handleLongTerm() {
  const time_t now = clockNow();
  if (now == 0) return sendError(503, "Clock not set yet");
  const String range = server.arg("range");
  uint32_t bucket = 1200;
  size_t buckets = 504;  // 7 days
  if (range == "30d") {
    bucket = 3600;
    buckets = 720;
  } else if (range == "1y") {
    bucket = 86400;
    buckets = 365;
  }
  const time_t lastStart = now - now % bucket;
  const time_t from = lastStart - static_cast<time_t>(buckets - 1) * bucket;

  const size_t cells = kLogFields * buckets;
  float* series = static_cast<float*>(
      heap_caps_malloc(cells * sizeof(float), MALLOC_CAP_SPIRAM));
  if (!series) series = static_cast<float*>(malloc(cells * sizeof(float)));
  if (!series) return sendError(500, "Out of memory");
  longLogSeries(from, bucket, buckets, series);

  // Metric order -> log field.
  const LogField fields[kMetricCount] = {
      LogField::Co2, LogField::Pm1, LogField::Pm25, LogField::Pm4,  LogField::Pm10,
      LogField::Voc, LogField::Nox, LogField::TempC, LogField::Rh};
  JsonDocument doc;
  doc["range"] = range;
  doc["bucketSeconds"] = bucket;
  doc["now"] = static_cast<uint32_t>(lastStart);  // start of the last point
  for (size_t m = 0; m < kMetricCount; m++) {
    JsonArray a = doc[kMetricKeys[m]].to<JsonArray>();
    const float* row = series + static_cast<size_t>(fields[m]) * buckets;
    for (size_t b = 0; b < buckets; b++) addNumber(a, row[b], kMetricDecimals[m]);
  }
  free(series);
  sendJson(200, doc);
}

void handleLogMonths() {
  LogMonth months[48];
  const size_t n = longLogMonths(months, 48);
  JsonDocument doc;
  JsonArray list = doc["months"].to<JsonArray>();
  for (size_t i = 0; i < n; i++) {
    JsonObject o = list.add<JsonObject>();
    char id[8];
    snprintf(id, sizeof id, "%04u-%02u", months[i].year, months[i].month);
    o["month"] = id;
    o["records"] = months[i].records;
  }
  sendJson(200, doc);
}

// /api/log.csv?month=2026-10: streamed in chunks, never held in RAM whole.
void handleLogCsv() {
  unsigned year = 0, month = 0;
  if (sscanf(server.arg("month").c_str(), "%u-%u", &year, &month) != 2 ||
      month < 1 || month > 12) {
    return sendError(400, "month must be YYYY-MM");
  }
  LogMonth months[48];
  const size_t n = longLogMonths(months, 48);
  bool found = false;
  for (size_t i = 0; i < n; i++) {
    found = found || (months[i].year == year && months[i].month == month);
  }
  if (!found) return sendError(404, "No data for that month");
  char disposition[64];
  snprintf(disposition, sizeof disposition,
           "attachment; filename=\"air-monitor-%04u-%02u.csv\"", year, month);
  server.sendHeader("Content-Disposition", disposition);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv", "");
  longLogCsv(year, month,
             [](const char* text, size_t len, void*) { server.sendContent(text, len); },
             nullptr);
  server.sendContent("");  // ends the chunked response
}

void handleGetSettings() {
  logHotspotRequest();
  JsonDocument doc;
  settingsToJson(doc.to<JsonObject>());
  sendJson(200, doc);
}

// Any subset of the GET fields; missing ones keep their value.
void handlePostSettings() {
  JsonDocument in;
  if (!readBody(in)) return;
  Settings next = settings();

  JsonObject limits = in["limits"];
  for (size_t m = 0; m < kAirMetricCount; m++) {
    JsonArray l = limits[kMetricKeys[m]];
    if (l.isNull()) continue;
    if (l.size() != 3) return sendError(400, "Each limit needs 3 numbers");
    next.limits[m] = {l[0].as<float>(), l[1].as<float>(), l[2].as<float>()};
  }
  if (in["useFahrenheit"].is<bool>()) next.useFahrenheit = in["useFahrenheit"].as<bool>();
  if (in["use24HourClock"].is<bool>()) {
    next.use24HourClock = in["use24HourClock"].as<bool>();
  }
  if (in["timeZone"].is<const char*>()) {
    strlcpy(next.timeZone, in["timeZone"].as<const char*>(), sizeof next.timeZone);
  }
  if (in["backlight"].is<int>()) next.backlight = constrain(in["backlight"].as<int>(), 0, 255);
  if (in["nightDim"].is<bool>()) next.nightDim = in["nightDim"].as<bool>();
  if (in["nightBacklight"].is<int>()) {
    next.nightBacklight = constrain(in["nightBacklight"].as<int>(), 0, 255);
  }
  if (in["nightStart"].is<const char*>() &&
      !parseMinutes(in["nightStart"].as<const char*>(), next.nightStartMin)) {
    return sendError(400, "Night start must be HH:MM");
  }
  if (in["nightEnd"].is<const char*>() &&
      !parseMinutes(in["nightEnd"].as<const char*>(), next.nightEndMin)) {
    return sendError(400, "Night end must be HH:MM");
  }
  if (in["altitude"].is<int>()) next.altitudeM = constrain(in["altitude"].as<int>(), 0, 65535);
  // Range-checked by settingsUpdate(); clamped only so it fits.
  if (in["batteryMah"].is<int>()) next.batteryMah = constrain(in["batteryMah"].as<int>(), 0, 1000000);
  JsonObject comfort = in["comfort"];
  ComfortRange* ranges[] = {&next.tempComfortC, &next.humidityComfort};
  const char* const comfortKeys[] = {"temp", "rh"};
  for (size_t i = 0; i < 2; i++) {
    JsonArray c = comfort[comfortKeys[i]];
    if (c.isNull()) continue;
    if (c.size() != 4) return sendError(400, "Each comfort range needs 4 numbers");
    *ranges[i] = {c[0].as<float>(), c[1].as<float>(), c[2].as<float>(), c[3].as<float>()};
  }
  JsonArray order = in["tileOrder"];
  if (!order.isNull()) {
    if (order.size() != kMetricCount) return sendError(400, "Tile order must list every reading once");
    for (size_t pos = 0; pos < kMetricCount; pos++) {
      const char* key = order[pos] | "";
      size_t m = 0;
      while (m < kMetricCount && strcmp(kMetricKeys[m], key) != 0) m++;
      if (m == kMetricCount) return sendError(400, "Unknown reading in the tile order");
      next.tileOrder[pos] = static_cast<uint8_t>(m);
    }
  }
  if (in["screenLayout"].is<const char*>()) {
    const char* layout = in["screenLayout"].as<const char*>();
    if (strcmp(layout, "full") == 0) {
      next.screenLayout = ScreenLayout::Full;
    } else if (strcmp(layout, "large") == 0) {
      next.screenLayout = ScreenLayout::Large;
    } else {
      return sendError(400, "Screen layout must be \"full\" or \"large\"");
    }
  }

  const Settings before = settings();
  char error[80];
  if (!settingsUpdate(next, error, sizeof error)) return sendError(400, error);

  // Applied here; the UI picks up the rest via settingsVersion().
  if (strcmp(before.timeZone, next.timeZone) != 0) netApplyTimeZone();
  if (before.altitudeM != next.altitudeM) sensorRequestAltitude(next.altitudeM);

  JsonDocument doc;
  doc["ok"] = true;
  settingsToJson(doc["settings"].to<JsonObject>());
  sendJson(200, doc);
}

// The last scan's networks right away (the hotspot scans as it opens);
// ?refresh=1 starts a new scan, which the page polls for.
void handleWifiScan() {
  logHotspotRequest();
  if (server.hasArg("refresh")) netRescan();
  JsonDocument doc;
  doc["scanning"] = wifiScanning();
  const WifiNetwork* list;
  const size_t count = wifiNetworks(&list);
  JsonArray out = doc["networks"].to<JsonArray>();
  for (size_t i = 0; i < count; i++) {
    JsonObject n = out.add<JsonObject>();
    n["ssid"] = list[i].ssid;
    n["rssi"] = list[i].rssi;
    n["secure"] = list[i].secure;
  }
  sendJson(200, doc);
}

void handleWifi() {
  logHotspotRequest();
  JsonDocument in;
  if (!readBody(in)) return;
  const char* ssid = in["ssid"] | "";
  const char* password = in["password"] | "";
  if (strlen(ssid) == 0 || strlen(ssid) > 32) {
    return sendError(400, "Network name must be 1-32 characters");
  }
  if (strlen(password) > 64 || (strlen(password) > 0 && strlen(password) < 8)) {
    return sendError(400, "Password must be empty (open network) or 8-64 characters");
  }
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
  netSetWifi(ssid, password);  // rejoins after the reply has gone out
}

void handleCalibrate() {
  JsonDocument in;
  if (!readBody(in)) return;
  const int target = in["target"] | 0;
  if (target < 400 || target > 2000) {
    return sendError(400, "Target must be 400-2000 ppm");
  }
  sensorRequestCo2Calibration(static_cast<uint16_t>(target));
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
}

// {"action": "check" | "install"} and/or {"auto": bool}.
void handleUpdate() {
  JsonDocument in;
  if (!readBody(in)) return;
  if (in["auto"].is<bool>()) otaSetAuto(in["auto"].as<bool>());
  const char* action = in["action"] | "";
  char error[80];
  if (!strcmp(action, "check")) {
    if (!otaCheckNow(error, sizeof error)) return sendError(409, error);
  } else if (!strcmp(action, "install")) {
    if (!otaInstallNow(error, sizeof error)) return sendError(409, error);
  } else if (action[0]) {
    return sendError(400, "Unknown action");
  }
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
}

#ifdef OTA_TEST_HOOKS
// Test builds only: GET /api/test/ota?fail=verify|crash (ota.h).
void handleOtaTest() {
  char error[80];
  if (!otaTestSelfCopy(server.arg("fail").c_str(), error, sizeof error)) {
    return sendError(409, error);
  }
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
}
#endif

void handleBatteryReset() {
  powerForgetLevel();
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
}

// Turns the monitor off (poweroff.h), a moment after this reply.
void handlePowerOff() {
  JsonDocument doc;
  if (powerOffRequest()) {
    doc["ok"] = true;
    sendJson(200, doc);
    return;
  }
  const char* blocked = powerOffBlocked();
  doc["ok"] = false;
  doc["error"] = blocked ? blocked : "already turning off";
  sendJson(409, doc);
}

void put16(uint8_t* p, uint16_t v) {
  p[0] = v;
  p[1] = v >> 8;
}

void put32(uint8_t* p, uint32_t v) {
  put16(p, v);
  put16(p + 2, v >> 16);
}

// What the LCD shows, as a BMP: the active screen rendered again by LVGL
// (not read back from the panel), for checking layouts without a camera.
// Runs in loop() like all handlers, so LVGL is not being used elsewhere.
void handleScreen() {
  // The top layer instead while something covers the screen there (the
  // update panel).
  lv_obj_t* target = lv_screen_active();
  lv_obj_t* top = lv_layer_top();
  for (uint32_t i = 0; i < lv_obj_get_child_count(top); i++) {
    if (!lv_obj_has_flag(lv_obj_get_child(top, i), LV_OBJ_FLAG_HIDDEN)) target = top;
  }
  lv_draw_buf_t* shot = lv_snapshot_take(target, LV_COLOR_FORMAT_RGB888);
  if (!shot) return sendError(500, "Out of memory");
  // LVGL's RGB888 is B,G,R in memory, as BMP stores it.
  const uint32_t w = shot->header.w, h = shot->header.h, row = w * 3;
  const uint32_t padded = (row + 3) & ~3u;  // BMP rows are 4-byte aligned
  uint8_t header[54] = {'B', 'M'};
  put32(header + 2, sizeof header + padded * h);  // file size
  put32(header + 10, sizeof header);               // pixel data offset
  put32(header + 14, 40);                          // BITMAPINFOHEADER
  put32(header + 18, w);
  put32(header + 22, static_cast<uint32_t>(-static_cast<int32_t>(h)));  // top-down
  put16(header + 26, 1);                                                // planes
  put16(header + 28, 24);                                               // bits per pixel
  put32(header + 34, padded * h);
  server.setContentLength(sizeof header + padded * h);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "image/bmp", "");
  server.sendContent(reinterpret_cast<const char*>(header), sizeof header);
  static const char zeros[3] = {};
  for (uint32_t y = 0; y < h; y++) {
    server.sendContent(reinterpret_cast<const char*>(shot->data + y * shot->header.stride), row);
    if (padded > row) server.sendContent(zeros, padded - row);
  }
  lv_draw_buf_destroy(shot);
}

// On the setup hotspot every name resolves to us; send phones' captive-
// portal checks (and any other URL) to the page so it pops up.
void handleNotFound() {
  // Only clients on the hotspot: a button-started hotspot runs while the
  // board is also on the home LAN, where unknown URLs should stay 404s.
  if (viaHotspot()) {
    server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
    server.send(302, "text/plain", "");
    return;
  }
  server.send(404, "text/plain", "Not found");
}

}  // namespace

void webBegin() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/history", HTTP_GET, handleHistory);
  server.on("/api/longterm", HTTP_GET, handleLongTerm);
  server.on("/api/log/months", HTTP_GET, handleLogMonths);
  server.on("/api/log.csv", HTTP_GET, handleLogCsv);
  server.on("/api/settings", HTTP_GET, handleGetSettings);
  server.on("/api/settings", HTTP_POST, handlePostSettings);
  server.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  server.on("/api/wifi", HTTP_POST, handleWifi);
  server.on("/api/calibrate", HTTP_POST, handleCalibrate);
  server.on("/api/battery/reset", HTTP_POST, handleBatteryReset);
  server.on("/api/power/off", HTTP_POST, handlePowerOff);
  server.on("/api/update", HTTP_POST, handleUpdate);
#ifdef OTA_TEST_HOOKS
  server.on("/api/test/ota", HTTP_GET, handleOtaTest);
#endif
  server.on("/api/screen.bmp", HTTP_GET, handleScreen);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("[web] server on port 80");
}

void webPoll() { server.handleClient(); }
