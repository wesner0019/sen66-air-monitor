#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_rtc_time.h>
#include <esp_sleep.h>

#include "poweroff.h"

#include "board_pins.h"
#include "display.h"
#include "history.h"
#include "ina228.h"
#include "net_time.h"
#include "ota.h"
#include "power.h"
#include "sensor.h"

namespace {

// How often the sleeping board looks for USB: a plug-in is noticed within
// this. Each look is a boot of a few hundred ms at tens of mA.
constexpr uint32_t kCheckEveryS = 30;
// Cell current below this = on USB (as power.cpp's kOnUsbBelowMa). Awake on
// battery the board draws tens of mA from the cell.
constexpr float kUsbBelowMa = 5;
// From the confirm to turning off: time for the screen to say so (it is
// refreshed every 500 ms when asked from the web page).
constexpr uint32_t kRequestDelayMs = 700;
constexpr uint32_t kI2cHz = 400000;
constexpr uint32_t kAsleep = 0x5E660FF0;
constexpr const char* kNs = "off";
constexpr const char* kAtKey = "at";  // clock when it went to sleep, 0 = unknown

// Kept through deep sleep, reset by RST or a power cut. Times are the RTC
// clock (esp_rtc_get_time_us()), which runs through deep sleep.
RTC_DATA_ATTR uint32_t asleep;       // kAsleep while asleep and looking for USB
RTC_DATA_ATTR uint32_t checks;       // looks that found it still on battery
RTC_DATA_ATTR uint64_t sleptAtUs;    // when the latest sleep began
// The INA228's count at the last look that found it on battery, and when.
// Reported instead of the count at the USB wake-up: between the plug-in and
// the next look (up to kCheckEveryS) USB charges the cells, and the count
// nets that charge off what the off used.
RTC_DATA_ATTR double lastCheckC;
RTC_DATA_ATTR uint64_t lastCheckUs;
// The last look: how long the board was awake before powerOffEarly() ran,
// and the current then (the latest 34 ms result: all awake time once the
// boot takes longer than ~70 ms).
RTC_DATA_ATTR uint32_t checkMs;
RTC_DATA_ATTR float checkMa;

enum class Stage : uint8_t {
  On,
  Requested,  // turns off at requestedAt + kRequestDelayMs
  OffOnUsb,   // dark, waiting to be unplugged before it sleeps
};
Stage stage = Stage::On;
uint32_t requestedAt = 0;
bool wokeByUsb = false;
uint32_t wokeAfterChecks = 0;
uint32_t sinceCheckMs = 0;  // USB wake-up: time since the last look on battery
OffReport last;

void sleepUntilNextCheck() {
  sleptAtUs = esp_rtc_get_time_us();
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(kCheckEveryS) * 1000000);
  esp_deep_sleep_start();
}

// Never returns. With a battery monitor it wakes every kCheckEveryS to look
// for USB (powerOffEarly()); without one only RST wakes it.
void sleepFromNowOn() {
  const bool monitor = batteryStatus().monitor;
  powerPrepareSleep();  // the INA228 counts what the sleep uses
  displayPrepareDeepSleep();
  Preferences prefs;
  if (prefs.begin(kNs, false)) {
    prefs.putUInt(kAtKey, clockValid() ? static_cast<uint32_t>(clockNow()) : 0);
    prefs.end();
  }
  checks = 0;
  lastCheckC = 0;  // powerPrepareSleep() restarted the count
  lastCheckUs = esp_rtc_get_time_us();
  checkMs = 0;
  checkMa = NAN;
  asleep = monitor ? kAsleep : 0;
  if (monitor) {
    Serial.printf("[off] asleep, looking for USB every %lu s\n",
                  static_cast<unsigned long>(kCheckEveryS));
  } else {
    Serial.println("[off] asleep; no battery monitor to see USB, so only RST turns it on");
  }
  Serial.flush();
  delay(20);
  if (monitor) sleepUntilNextCheck();
  esp_deep_sleep_start();
}

void turnOff() {
  Serial.println("[off] turning off");
  sensorSaveVocState(1500);  // only used if it is back on within 10 minutes
  if (!sensorStopForOff(4000)) Serial.println("[off] the sensor did not confirm it stopped");
  historySave(millis(), clockNow());
  displaySetBrightness(0);
  displaySetSleep(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  if (!batteryStatus().monitor || powerSource() == PowerSource::Battery) sleepFromNowOn();
  stage = Stage::OffOnUsb;
  Serial.println("[off] off; on USB, so it sleeps once unplugged (RST turns it on)");
}

bool usbNow() {
  float amps;
  return ina228ReadCurrent(amps) && amps * 1000 < kUsbBelowMa;
}

}  // namespace

void powerOffEarly() {
  if (asleep != kAsleep || esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) {
    asleep = 0;
    return;
  }
  const uint64_t now = esp_rtc_get_time_us();
  Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, kI2cHz);
  // The latest result may partly cover the sleep before this wake-up (a
  // few mA, under the line); one 40 ms later covers only the awake board.
  float amps = NAN;
  bool usb = ina228ReadCurrent(amps) && amps * 1000 < kUsbBelowMa;
  if (usb) {
    delay(40);
    usb = usbNow();
  }
  if (!usb) {
    checks++;
    const uint64_t due = sleptAtUs + static_cast<uint64_t>(kCheckEveryS) * 1000000;
    checkMs = now > due ? static_cast<uint32_t>((now - due) / 1000) : 0;
    checkMa = amps * 1000;
    double c;
    if (ina228ReadCharge(c)) {
      lastCheckC = c;
      lastCheckUs = now;
    }
    sleepUntilNextCheck();
  }
  Wire.end();
  sinceCheckMs = now > lastCheckUs ? static_cast<uint32_t>((now - lastCheckUs) / 1000) : 0;
  asleep = 0;
  wokeByUsb = true;
  wokeAfterChecks = checks;
}

void powerOffBegin() {
  Preferences prefs;
  if (!prefs.begin(kNs, false)) return;
  const bool wasOff = prefs.isKey(kAtKey);
  const uint32_t at = wasOff ? prefs.getUInt(kAtKey, 0) : 0;
  if (wasOff) prefs.remove(kAtKey);
  prefs.end();
  if (!wasOff) return;

  last.known = true;
  const time_t now = clockValid() ? clockNow() : 0;
  last.seconds = at != 0 && now > static_cast<time_t>(at) ? static_cast<uint32_t>(now - at) : 0;
  last.byUsb = wokeByUsb;
  if (wokeByUsb) {
    // Up to the last look on battery (see lastCheckC). The level in
    // power.cpp still takes the whole count: the charge went in.
    last.mAh = isnan(powerSleepMah()) ? NAN : static_cast<float>(lastCheckC / 3.6);
    const uint32_t since = (sinceCheckMs + 500) / 1000;
    last.batterySeconds = last.seconds > since ? last.seconds - since : 0;
    if (wokeAfterChecks) {
      last.checkMs = checkMs;
      last.checkMa = checkMa;
    }
  } else {
    last.mAh = powerSleepMah();
    last.batterySeconds = last.seconds;
  }

  char took[24] = "an unknown time";
  if (last.seconds) {
    snprintf(took, sizeof took, "%luh %02lum", static_cast<unsigned long>(last.seconds / 3600),
             static_cast<unsigned long>(last.seconds / 60 % 60));
  }
  char used[96] = "battery use not known";
  if (!isnan(last.mAh)) {
    const int n = snprintf(used, sizeof used, "%.1f mAh from the battery", last.mAh);
    if (last.batterySeconds >= 60 && n > 0) {
      snprintf(used + n, sizeof used - n, ", %.2f mA average over %lu min on battery",
               last.mAh * 3600 / last.batterySeconds,
               static_cast<unsigned long>(last.batterySeconds / 60));
    }
  }
  if (wokeByUsb) {
    Serial.printf("[off] on again: USB plugged in, after %s off (%lu checks); %s\n", took,
                  static_cast<unsigned long>(wokeAfterChecks), used);
    if (wokeAfterChecks) {
      Serial.printf("[off] each check: awake ~%lu ms before it looked, at %.0f mA\n",
                    static_cast<unsigned long>(last.checkMs), last.checkMa);
    }
  } else {
    Serial.printf("[off] on again: RST, or the battery ran out, after %s off; %s\n", took, used);
  }
}

const char* powerOffBlocked() {
  const OtaStatus o = otaStatus();
  if (o.phase == OtaPhase::Downloading || o.phase == OtaPhase::Restarting) {
    return "an update is installing";
  }
  // A restart before it confirms itself would send it back to the old one.
  if (o.verifying) return "the new version is still checking itself (up to 5 minutes)";
  return nullptr;
}

bool powerOffRequest() {
  if (stage != Stage::On || powerOffBlocked()) return false;
  stage = Stage::Requested;
  requestedAt = millis();
  return true;
}

bool powerOffRequested() { return stage == Stage::Requested; }

bool powerOffPoll() {
  switch (stage) {
    case Stage::On:
      return false;
    case Stage::Requested:
      if (millis() - requestedAt < kRequestDelayMs) return false;
      turnOff();
      return true;
    case Stage::OffOnUsb:
      powerPoll();
      if (powerSource() == PowerSource::Battery) {
        Serial.println("[off] unplugged");
        sleepFromNowOn();
      }
      delay(20);
      return true;
  }
  return false;
}

bool powerOffNeedsRst() { return !batteryStatus().monitor; }

OffReport powerOffLast() { return last; }
