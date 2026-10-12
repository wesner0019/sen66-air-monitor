#pragma once

// Template for Wi-Fi credentials. Copy this file to include/secrets.h
// (gitignored, never committed) and fill in your network. Without
// secrets.h the firmware still builds: Wi-Fi stays off and the clock is
// never set.
//
// The ESP32-S3 only supports 2.4 GHz Wi-Fi.

constexpr const char* kWifiSsid = "your-network-name";
constexpr const char* kWifiPassword = "your-password";
