#pragma once

// Local web page and JSON API on port 80 (http://sen66-air-monitor.local or
// the IP on the details screen; http://192.168.4.1 on the setup hotspot).
// No authentication, by the operator's choice: anyone on the network can
// read the data and change any setting.
//
// Served from loop() (WebServer is synchronous), the same task that owns
// the UI, history and settings, so handlers need no locking.
//
//   GET  /                  the page (web_page.h)
//   GET  /api/state         latest readings, sensor, Wi-Fi, clock
//   GET  /api/history?range=hour|day      (1 h / 24 h rings)
//   GET  /api/longterm?range=7d|30d|1y    (long-term log)
//   GET  /api/log/months, /api/log.csv?month=YYYY-MM
//   GET  /api/settings      POST /api/settings (JSON, any subset of fields)
//   GET  /api/wifi/scan     starts a scan / returns results
//   POST /api/wifi          {"ssid","password"}: save and rejoin
//   POST /api/calibrate     {"target": ppm}: forced CO2 recalibration
//   POST /api/update        {"action": "check"|"install"}, {"auto": bool}
//                           (firmware updates, ota.h; progress in /api/state)

void webBegin();
void webPoll();
