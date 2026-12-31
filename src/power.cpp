#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <math.h>

#include "power.h"

#include "board_pins.h"
#include "ina228.h"
#include "settings.h"

namespace {

constexpr uint32_t kReadMs = 1000;
// The monitor is looked for again this often, so one plugged in later is
// picked up without a restart.
constexpr uint32_t kProbeMs = 30000;
// Source detection from the battery current. With USB in, the board runs from
// USB and the cell only charges or rests (~0 mA); on battery it carries the
// whole load, ~60 mA even with everything dimmed. Three readings in a row
// must agree before switching.
constexpr float kOnBatteryAboveMa = 20;
constexpr float kOnUsbBelowMa = 5;
constexpr int kConfirmReads = 3;
// On USB, charging while more than this flows into the cell; stops below
// kChargedMa (the charger cuts off at a fraction of its ~0.7 A, then ~0).
constexpr float kChargingMa = 20;
constexpr float kChargedMa = 10;
// Below this the INA228's VBUS terminal is not joined to the battery: use the
// board's own divider on GPIO5 instead (200k/100k on VBAT).
constexpr float kMinBusVolts = 2.5f;
constexpr uint32_t kLogEveryMs = 5 * 60 * 1000;

// Charge counting (see power.h). "Full" is where this charger stops, not
// 4.2 V: on USB with no cell current (|I| < kChargedMa; charging is more, and
// unplugging makes it +100 mA or more) for kFullRestMs, the cell resting at
// >= kFullVolts. The level then follows the resting voltage, and that level
// (fullLevel) is what 100% means. The first version wanted a charge that
// ended at >= 4.15 V. On the operator's board it ends at 4.08-4.10 V and
// rests at 4.03 V (the charger holds ~4.17 V behind ~0.57 ohm of battery
// wiring and stops at ~120 mA), so the level sat at 86% with the charger
// finished (2026-11-10). kFullVolts is the lowest voltage at which the
// charger starts again (160 mV under its 4.16-4.24 V): a cell resting below
// it on USB is not one the charger has finished with.
constexpr float kFullVolts = 4.00f;
constexpr float kFullHoldV = 0.02f;  // once full, stays full down to kFullVolts less this
constexpr uint32_t kFullRestMs = 3 * 60 * 1000;
// A voltage that rises as the charge current stops: the cell came off (a
// cell's own voltage drops when charging stops). The charger's open output
// reads ~4.18 V at 0 mA, which would pass for a full cell (2026-10-26: 3.80 V
// and 637 mA to 4.18 V and 0 mA in one second, at ~3% charge).
constexpr float kLostCellRiseV = 0.10f;
// The voltage average is trusted this long after it restarts (a source or
// charging change); it moves 1/30 of the way per 1 s read.
constexpr uint32_t kSettledMs = 60000;
// On battery, a count this far from the voltage is replaced by the voltage:
// a wrong capacity setting, or a different cell than the saved level.
// Generous because 3.75-3.86 V spans 30-60% on the table below.
constexpr float kSnapLevel = 0.20f;
// The percentage never says full while the charger is still charging.
constexpr float kMaxChargingPercent = 99;
// NVS: at most this often (and on anchors and source switches), and only
// for a change of at least 1 point.
constexpr uint32_t kSaveEveryMs = 10 * 60 * 1000;
constexpr const char* kLevelNs = "battery";
constexpr const char* kLevelKey = "level";
constexpr const char* kFullKey = "full";
// Set while the board is off with the INA228 counting (powerPrepareSleep()).
constexpr const char* kSleptKey = "slept";

// Li-ion cell voltage at a light load vs charge left. 3.50 V is "empty":
// below ~3.4 V the 3.3 V regulator drops out and the SEN66 needs >= 3.15 V.
struct SocPoint {
  float volts;
  float percent;
};
constexpr SocPoint kSoc[] = {{4.20f, 100}, {4.10f, 90}, {4.00f, 80}, {3.92f, 70},
                             {3.86f, 60},  {3.82f, 50}, {3.79f, 40}, {3.75f, 30},
                             {3.70f, 20},  {3.62f, 10}, {3.50f, 0}};

bool monitor = false;
uint32_t lastRead = 0;
uint32_t lastProbe = 0;
uint32_t lastLog = 0;
PowerSource source = PowerSource::Unknown;
int disagreeing = 0;  // consecutive readings that point at the other source
BatteryStatus status;
double chargeAtSwitch = 0;
uint32_t switchedAt = 0;
float avgVolts = NAN;  // ~30 s average, so the percentage does not jitter
uint32_t avgSince = 0;  // when avgVolts last restarted
float avgDrainMa = NAN;  // ~5 min average while on battery
float level = NAN;       // counted charge, 0..1 of the capacity setting; NAN = unknown
double countedC = NAN;   // INA228 CHARGE at the last read; NAN after (re)finding it
// The level the charger stops at, 0..1 of the capacity setting. The shown
// percentage is the level relative to this; 1 until a charge has finished.
float fullLevel = 1;
float chargeVolts = NAN;  // the last charging read
bool cellLost = false;    // the voltage rose as charging stopped
bool resting = false;     // on USB with no cell current
uint32_t restSince = 0;
bool full = false;        // resting long enough at >= kFullVolts
float savedLevel = NAN;
float savedFull = NAN;
uint32_t lastSave = 0;
float sleepMah = NAN;  // used while the board was last off; NAN = not known

float percentFor(float volts) {
  if (isnan(volts)) return NAN;
  if (volts >= kSoc[0].volts) return 100;
  for (size_t i = 1; i < sizeof kSoc / sizeof *kSoc; i++) {
    if (volts >= kSoc[i].volts) {
      const SocPoint& hi = kSoc[i - 1];
      const SocPoint& lo = kSoc[i];
      return lo.percent + (volts - lo.volts) / (hi.volts - lo.volts) * (hi.percent - lo.percent);
    }
  }
  return 0;
}

// Periodic saves need a change of a point; `now` saves any change at once.
void saveLevel(bool now) {
  if (isnan(level) || (level == savedLevel && fullLevel == savedFull)) return;
  if (!now && (millis() - lastSave < kSaveEveryMs || fabsf(level - savedLevel) < 0.01f)) return;
  Preferences prefs;
  if (prefs.begin(kLevelNs, false)) {
    prefs.putFloat(kLevelKey, level);
    prefs.putFloat(kFullKey, fullLevel);
    prefs.end();
  }
  savedLevel = level;
  savedFull = fullLevel;
  lastSave = millis();
}

// The percentage shown for a level: relative to where the charger stops.
float shownPercent(float absolute, bool charging) {
  return fminf(absolute / fullLevel * 100, charging ? kMaxChargingPercent : 100.0f);
}

void setLevel(float next, const char* why) {
  Serial.printf("[power] charge level %s: %.0f%%", why, shownPercent(next, false));
  if (!isnan(level)) Serial.printf(" (counted %.0f%%)", shownPercent(level, false));
  Serial.printf(", %.2f V\n", avgVolts);
  level = next;
  saveLevel(true);
}

// Forgets the counted level but not where the charger stops.
void dropLevel() {
  level = savedLevel = NAN;
  Preferences prefs;
  if (prefs.begin(kLevelNs, false)) {
    prefs.remove(kLevelKey);
    prefs.end();
  }
}

// Counts the charge since the last read, then re-anchors when the cell can
// say better.
void updateLevel(const Ina228Reading& r, float ma, float volts, bool charging) {
  if (!isnan(level) && !isnan(countedC)) {
    const double capacityC = settings().batteryMah * 3.6;  // 1 mAh = 3.6 C
    level -= static_cast<float>((r.chargeC - countedC) / capacityC);
    level = constrain(level, 0.0f, 1.0f);
  }
  countedC = r.chargeC;

  if (charging) {
    chargeVolts = volts;
    cellLost = false;
  } else if (status.charging && volts - chargeVolts > kLostCellRiseV) {  // just stopped
    Serial.printf("[power] charging stopped and the voltage rose (%.2f -> %.2f V): "
                  "battery disconnected?\n", chargeVolts, volts);
    cellLost = true;
  } else if (cellLost && volts - chargeVolts < kLostCellRiseV / 2) {
    cellLost = false;  // back in: a cell rests below its charging voltage
  }

  const bool settled = millis() - avgSince >= kSettledMs;
  const float fromVolts = percentFor(avgVolts) / 100;

  // Full: the charger has stopped and the cell rests. A resting cell's
  // voltage is the best reading of its charge there is, so the level follows
  // it for as long as that lasts, and 100% is that level.
  const bool atRest = source == PowerSource::Usb && !charging && fabsf(ma) < kChargedMa && !cellLost;
  if (!atRest) {
    resting = false;
  } else if (!resting) {
    resting = true;
    restSince = millis();
  }
  const bool wasFull = full;
  full = resting && millis() - restSince >= kFullRestMs &&
         avgVolts >= (full ? kFullVolts - kFullHoldV : kFullVolts);
  if (full) {
    if (!wasFull) {
      Serial.printf("[power] full (charger finished): 100%% is the cell resting at %.2f V, "
                    "%.0f%% of the capacity setting", avgVolts, fromVolts * 100);
      if (!isnan(level)) Serial.printf(" (counted %.0f%%)", level * 100);
      Serial.println();
    }
    level = fullLevel = fromVolts;
    if (!wasFull) saveLevel(true);
  }

  if (isnan(level)) {
    if (!charging && settled && !isnan(fromVolts)) setLevel(fromVolts, "from the voltage");
  } else if (source == PowerSource::Battery && settled && fabsf(level - fromVolts) > kSnapLevel) {
    setLevel(fromVolts, "corrected to the voltage");
  } else if (charging && settled && level - fromVolts > kSnapLevel) {
    // Charging lifts the voltage above the cell's own, so the cell holds no
    // more than the voltage says: this count belongs to another cell, or to
    // the charger's open output read while the cell was out.
    Serial.printf("[power] charging at %.2f V with %.0f%% counted: not this cell's level, "
                  "dropped\n", avgVolts, level * 100);
    dropLevel();
  }
  saveLevel(false);
}

void applySaving(bool on) {
  setCpuFrequencyMhz(on ? 80 : 240);
  WiFi.setSleep(on ? WIFI_PS_MAX_MODEM : WIFI_PS_MIN_MODEM);
  Serial.println(on ? "[power] battery: saving power (80 MHz, Wi-Fi power save, dim after 30 s)"
                    : "[power] USB: full power");
}

void switchTo(PowerSource next, double chargeC) {
  const bool wasSaving = source == PowerSource::Battery;
  source = next;
  disagreeing = 0;
  avgVolts = NAN;  // charging lifts the voltage; start the average over
  if (next == PowerSource::Battery) {
    chargeAtSwitch = chargeC;
    switchedAt = millis();
    avgDrainMa = NAN;
    cellLost = false;  // a cell is running the board
  }
  if ((next == PowerSource::Battery) != wasSaving) applySaving(next == PowerSource::Battery);
  saveLevel(true);
}

void update(const Ina228Reading& r) {
  const float ma = r.currentA * 1000.0f;

  // Source, with a few readings of agreement before switching.
  const bool looksBattery = ma > kOnBatteryAboveMa;
  const bool looksUsb = ma < kOnUsbBelowMa;
  if (source == PowerSource::Unknown) {
    switchTo(looksBattery ? PowerSource::Battery : PowerSource::Usb, r.chargeC);
  } else if ((source == PowerSource::Usb && looksBattery) ||
             (source == PowerSource::Battery && looksUsb)) {
    if (++disagreeing >= kConfirmReads) {
      switchTo(source == PowerSource::Usb ? PowerSource::Battery : PowerSource::Usb, r.chargeC);
    }
  } else {
    disagreeing = 0;
  }

  const bool charging = source == PowerSource::Usb &&
                        (status.charging ? -ma > kChargedMa : -ma > kChargingMa);
  if (charging != status.charging) avgVolts = NAN;  // the voltage steps either way

  // After the source decision: a switch restarts the average, and this
  // reading must start the new one.
  float volts = r.busV;
  if (volts < kMinBusVolts) volts = analogReadMilliVolts(PIN_BATTERY_ADC) * 3 / 1000.0f;
  if (isnan(avgVolts)) {
    avgVolts = volts;
    avgSince = millis();
  } else {
    avgVolts += (volts - avgVolts) / 30;
  }

  updateLevel(r, ma, volts, charging);

  status.monitor = true;
  status.charging = charging;
  status.volts = avgVolts;
  // The charge held, 0..1 of the capacity setting: what the time left comes
  // from. The percentage is relative to where the charger stops.
  float absolute = level;
  status.percentFrom = LevelFrom::Count;
  if (isnan(absolute)) {
    absolute = charging ? NAN : percentFor(avgVolts) / 100;
    status.percentFrom = isnan(absolute) ? LevelFrom::None : LevelFrom::Voltage;
  }
  status.percent = isnan(absolute) ? NAN : shownPercent(absolute, charging);
  status.fullOfRated = fullLevel * 100;
  status.currentMa = ma;
  if (source == PowerSource::Battery) {
    avgDrainMa = isnan(avgDrainMa) ? ma : avgDrainMa + (ma - avgDrainMa) / 300;
    status.mAhUsed = static_cast<float>((r.chargeC - chargeAtSwitch) / 3.6);
    status.onBatteryS = (millis() - switchedAt) / 1000;
    status.hoursLeft = avgDrainMa > 1 ? absolute * settings().batteryMah / avgDrainMa : NAN;
  } else {
    status.mAhUsed = 0;
    status.onBatteryS = 0;
    status.hoursLeft = NAN;
  }

  if ((source == PowerSource::Battery || charging) && millis() - lastLog >= kLogEveryMs) {
    lastLog = millis();
    if (charging) {
      Serial.printf("[power] charging %.2f V %.0f%%, %.0f mA\n", status.volts, status.percent, -ma);
    } else {
      Serial.printf("[power] battery %.2f V %.0f%%, %.0f mA, %.0f mAh used, ~%.1f h left\n",
                    status.volts, status.percent, ma, status.mAhUsed, status.hoursLeft);
    }
  }
}

// After the board was off: what the INA228 counted meanwhile (the sleep
// itself and its wake-up checks) comes off the saved level. Read before
// probe(), which restarts the chip's count.
void takeSleepCharge() {
  Preferences prefs;
  if (!prefs.begin(kLevelNs, false)) return;
  const bool slept = prefs.isKey(kSleptKey);
  if (slept) prefs.remove(kSleptKey);
  prefs.end();
  if (!slept) return;
  Ina228Reading r;
  if (!ina228KeptSleepSetup() || !ina228Read(r)) {
    Serial.println("[power] what the battery gave while off is not known: the INA228 lost "
                   "power or does not answer");
    return;
  }
  sleepMah = static_cast<float>(r.chargeC / 3.6);
  Serial.printf("[power] %.1f mAh from the battery while off\n", sleepMah);
  if (!isnan(level)) {
    level -= static_cast<float>(r.chargeC / (settings().batteryMah * 3.6));
    level = constrain(level, 0.0f, 1.0f);
    saveLevel(true);
  }
}

void probe() {
  lastProbe = millis();
  monitor = ina228Begin();
  if (!monitor) return;
  Ina228Reading r;
  delay(300);  // first averaged result
  if (ina228Read(r)) {
    Serial.printf("[power] INA228 found: bus %.3f V, %+.1f mA\n", r.busV, r.currentA * 1000);
  }
}

}  // namespace

void powerBegin() {
  status.volts = status.percent = status.hoursLeft = NAN;
  // Read-write: a read-only open of a namespace never written logs an error.
  Preferences prefs;
  if (prefs.begin(kLevelNs, false)) {
    const float saved = prefs.isKey(kLevelKey) ? prefs.getFloat(kLevelKey, NAN) : NAN;
    const float savedTop = prefs.isKey(kFullKey) ? prefs.getFloat(kFullKey, NAN) : NAN;
    prefs.end();
    if (savedTop >= 0.5f && savedTop <= 1) fullLevel = savedFull = savedTop;
    if (saved >= 0 && saved <= 1) {
      level = savedLevel = saved;
      Serial.printf("[power] charge level restored: %.0f%% (100%% is %.0f%% of the capacity "
                    "setting)\n", shownPercent(saved, false), fullLevel * 100);
    }
  }
#ifdef POWER_FORCE_BATTERY
  source = PowerSource::Battery;
  applySaving(true);
  Serial.println("[power] POWER_FORCE_BATTERY build: battery mode without a monitor");
  return;
#endif
  takeSleepCharge();
  probe();
  if (!monitor) {
    Serial.printf("[power] no INA228 battery monitor (%s): assuming USB, no power saving\n",
                  ina228Failure());
  }
}

void powerPoll() {
#ifdef POWER_FORCE_BATTERY
  return;
#endif
  const uint32_t now = millis();
  if (!monitor) {
    if (now - lastProbe >= kProbeMs) probe();
    return;
  }
  if (now - lastRead < kReadMs) return;
  lastRead = now;
  Ina228Reading r;
  if (ina228Read(r)) {
    update(r);
    return;
  }
  // Gone (unplugged, or the bus glitched): back to "unknown", full power.
  Serial.println("[power] INA228 stopped answering; assuming USB");
  monitor = false;
  countedC = NAN;  // its CHARGE register restarts when it is found again
  resting = full = false;
  status = BatteryStatus();
  status.volts = status.percent = status.hoursLeft = NAN;
  if (source == PowerSource::Battery) applySaving(false);
  source = PowerSource::Unknown;
}

void powerForgetLevel() {
  dropLevel();
  fullLevel = 1;
  savedFull = NAN;
  resting = full = false;  // a resting cell is found full again after kFullRestMs
  Preferences prefs;
  if (prefs.begin(kLevelNs, false)) {
    prefs.remove(kFullKey);
    prefs.end();
  }
  Serial.println("[power] charge level forgotten: starting again from the voltage");
}

void powerPrepareSleep() {
  if (!monitor) return;
  saveLevel(true);
  if (!ina228SleepSetup()) {
    Serial.println("[power] INA228 sleep setup failed: what the battery gives while off "
                   "will not be known");
    return;
  }
  Preferences prefs;
  if (prefs.begin(kLevelNs, false)) {
    prefs.putBool(kSleptKey, true);
    prefs.end();
  }
}

float powerSleepMah() { return sleepMah; }

PowerSource powerSource() { return source; }

bool powerSaving() { return source == PowerSource::Battery; }

BatteryStatus batteryStatus() { return status; }
