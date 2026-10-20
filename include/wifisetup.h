#pragma once

#include <lvgl.h>

// "Wi-Fi setup" screen: how to reach the setup page from a phone (steps and
// a QR code that joins the SEN66-Setup hotspot) and how the session is going
// (phone joined, joining the saved network, wrong password, connected).
// Opened from the Details screen, from the dashboard header while the
// hotspot is up, and on its own when the hotspot opens with no network saved
// (first boot). Returns to `homeScreen` a few seconds after the saved network
// has been joined.
void wifiSetupBuild(lv_obj_t* homeScreen);

// Starts the hotspot if it is not up, and shows the screen. Back returns to
// the screen it was opened from.
void wifiSetupOpen();

// Live status; call on every UI update. Cheap when not on screen.
void wifiSetupRefresh();
