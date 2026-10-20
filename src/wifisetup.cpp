// Wi-Fi setup screen:
//
//   Wi-Fi setup                       closes in 9:41
//   [QR]  1  On your phone, join Wi-Fi
//            SEN66-Setup (no password), or
//            scan this code.
//         2  A setup page opens. If not,
//            browse to 192.168.4.1
//         3  Pick your network, type its
//            password and tap Save.
//   <status: waiting / phone joined / joining / connected / refused>
//   [ Back ]                           [ Stop setup ]
//
// No tap-anywhere-to-leave, as on the calibrate screen. While the hotspot is
// off only the status and the buttons show (Start setup reopens it). Once the
// saved network is joined it says so for a few seconds, then goes back to
// the dashboard.

#include <Arduino.h>
#include <lvgl.h>

#include "wifisetup.h"

#include "config.h"
#include "net_time.h"
#include "ui_theme.h"

namespace {

const lv_color_t kSetupBlue = lv_color_hex(0x58A6FF);
// How long "Connected to ..." shows before the dashboard returns. The
// hotspot itself stays up 30 s after joining, for the phone's page.
constexpr uint32_t kShowJoinedMs = 4000;

lv_obj_t* screen;
lv_obj_t* home;
lv_obj_t* backTo;
lv_obj_t* timeLabel;
lv_obj_t* body;  // QR code + steps
lv_obj_t* statusLabel;
lv_obj_t* toggleText;

void onBack(lv_event_t*) { lv_screen_load(backTo); }

void onToggle(lv_event_t*) {
  if (wifiSetupActive()) {
    netStopSetup();
  } else {
    netStartSetup();
  }
  wifiSetupRefresh();
}

lv_obj_t* makeButton(lv_obj_t* parent, lv_event_cb_t cb) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_set_style_bg_color(button, kTileBg, 0);
  lv_obj_set_style_border_color(button, kMutedText, 0);
  lv_obj_set_style_border_width(button, 1, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_set_style_radius(button, 8, 0);
  lv_obj_set_style_pad_hor(button, 16, 0);
  lv_obj_set_style_pad_ver(button, 7, 0);
  lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* label = lv_label_create(button);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
  lv_obj_center(label);
  return label;
}

lv_obj_t* makeRow(lv_obj_t* parent, lv_flex_align_t main, lv_flex_align_t cross) {
  lv_obj_t* row = uiContainer(parent);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, main, cross, cross);
  lv_obj_set_style_pad_column(row, 10, 0);
  return row;
}

void showTimeLeft(const SetupStatus& s) {
  if (!wifiSetupActive()) {
    lv_label_set_text(timeLabel, "");
  } else if (s.secondsLeft == 0) {
    lv_label_set_text(timeLabel, "on until Wi-Fi works");
  } else if (s.secondsLeft >= 60) {
    lv_label_set_text_fmt(timeLabel, "closes in %lu:%02lu",
                          static_cast<unsigned long>(s.secondsLeft / 60),
                          static_cast<unsigned long>(s.secondsLeft % 60));
  } else {
    lv_label_set_text_fmt(timeLabel, "closes in %lu s",
                          static_cast<unsigned long>(s.secondsLeft));
  }
}

void showStatus(const SetupStatus& s) {
  char ip[16];
  formatIp(ip, sizeof ip);
  lv_color_t color = kSetupBlue;
  switch (s.step) {
    case SetupStep::WaitingForPhone:
      lv_label_set_text(statusLabel, "Waiting for your phone to join...");
      break;
    case SetupStep::PhoneJoined:
      lv_label_set_text(statusLabel,
                        "Phone connected. Pick your network on the setup page.");
      break;
    case SetupStep::Joining:
      lv_label_set_text_fmt(statusLabel, "Joining %s...", s.ssid);
      color = bandColor(Band::Moderate);
      break;
    case SetupStep::Joined:
      lv_label_set_text_fmt(statusLabel,
                            "Connected to %s (%s). Switch your phone back to "
                            "your usual Wi-Fi.",
                            s.ssid, ip);
      color = bandColor(Band::Good);
      break;
    case SetupStep::WrongPassword:
      lv_label_set_text_fmt(statusLabel,
                            "%s refused the password. Try again on the phone.",
                            s.ssid);
      color = bandColor(Band::Bad);
      break;
    case SetupStep::NotFound:
      lv_label_set_text_fmt(statusLabel,
                            "%s not found (2.4 GHz only). Try again on the phone.",
                            s.ssid);
      color = bandColor(Band::Bad);
      break;
    case SetupStep::Failed:
      lv_label_set_text_fmt(statusLabel,
                            "Could not join %s. Try again on the phone.", s.ssid);
      color = bandColor(Band::Bad);
      break;
    case SetupStep::Done:
      lv_label_set_text_fmt(statusLabel,
                            "Done: connected to %s.\nhttp://%s.local or http://%s",
                            s.ssid, kHostname, ip);
      color = bandColor(Band::Good);
      break;
    case SetupStep::Off:
      if (wifiConnected()) {
        lv_label_set_text_fmt(statusLabel, "Setup hotspot off. On %s (%s).",
                              s.ssid, ip);
      } else {
        lv_label_set_text(statusLabel, "Setup hotspot off.");
      }
      color = kMutedText;
      break;
  }
  lv_obj_set_style_text_color(statusLabel, color, 0);
}

}  // namespace

void wifiSetupBuild(lv_obj_t* homeScreen) {
  home = homeScreen;
  screen = uiScreen();
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(screen, 6, 0);

  lv_obj_t* top = makeRow(screen, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER);
  lv_obj_t* title = lv_label_create(top);
  lv_label_set_text(title, "Wi-Fi setup");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
  timeLabel = lv_label_create(top);
  lv_obj_set_style_text_font(timeLabel, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(timeLabel, kMutedText, 0);

  body = makeRow(screen, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  // Phone cameras offer to join a network from a "WIFI:" code. 29 modules
  // at 4 px (~15 mm here) scan from a few cm; the white border is the quiet
  // zone the dark screen would otherwise lack.
  char join[48];
  snprintf(join, sizeof join, "WIFI:T:nopass;S:%s;;", wifiSetupSsid());
  lv_obj_t* qr = lv_qrcode_create(body);
  lv_qrcode_set_size(qr, 116);
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  lv_qrcode_update(qr, join, strlen(join));
  lv_obj_set_style_border_color(qr, lv_color_white(), 0);
  lv_obj_set_style_border_width(qr, 5, 0);

  lv_obj_t* steps = lv_label_create(body);
  lv_obj_set_flex_grow(steps, 1);
  lv_label_set_long_mode(steps, LV_LABEL_LONG_WRAP);
  lv_label_set_text_fmt(steps,
                        "1  On your phone, join Wi-Fi %s (no password), or "
                        "scan this code.\n"
                        "2  A setup page opens. If not, browse to 192.168.4.1\n"
                        "3  Pick your network, type its password and tap Save.",
                        wifiSetupSsid());
  lv_obj_set_style_text_font(steps, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_line_space(steps, 1, 0);

  statusLabel = lv_label_create(screen);
  lv_obj_set_width(statusLabel, lv_pct(100));
  lv_label_set_long_mode(statusLabel, LV_LABEL_LONG_WRAP);
  lv_label_set_text(statusLabel, "");
  lv_obj_set_style_text_font(statusLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_flex_grow(statusLabel, 1);  // keeps the buttons at the bottom

  lv_obj_t* actions = makeRow(screen, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER);
  lv_label_set_text(makeButton(actions, onBack), "Back");
  toggleText = makeButton(actions, onToggle);
}

void wifiSetupOpen() {
  if (!wifiSetupActive()) netStartSetup();
  if (lv_screen_active() != screen) backTo = lv_screen_active();
  lv_screen_load(screen);
  wifiSetupRefresh();
}

void wifiSetupRefresh() {
  // First boot (nothing saved): the hotspot is the only way in, so show how
  // to use it. After an outage the dashboard's header hint is enough.
  static bool wasActive = false;
  const bool active = wifiSetupActive();
  const bool opened = active && !wasActive;
  wasActive = active;
  if (opened && !wifiConfigured() && lv_screen_active() != screen) {
    wifiSetupOpen();  // refreshes the screen itself
    return;
  }
  if (lv_screen_active() != screen) return;

  const SetupStatus s = setupStatus();
  static uint32_t joinedAt = 0;  // 0 = not joined
  if (s.step == SetupStep::Joined || s.step == SetupStep::Done) {
    if (joinedAt == 0) {
      joinedAt = millis() | 1;
    } else if (millis() - joinedAt >= kShowJoinedMs) {
      joinedAt = 0;
      lv_screen_load(home);
      return;
    }
  } else {
    joinedAt = 0;
  }
  lv_obj_set_hidden(body, !active);
  lv_label_set_text(toggleText, active ? "Stop setup" : "Start setup");
  showTimeLeft(s);
  showStatus(s);
}
