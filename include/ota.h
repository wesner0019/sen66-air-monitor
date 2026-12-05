#pragma once

// Firmware updates from the project's GitHub releases (README "Updates").
//
// A release is made by pushing a tag vX.Y.Z: .github/workflows/release.yml
// builds the firmware and attaches it with manifest.json
// {"version", "file", "size", "sha256"}. The monitor reads
// releases/latest/download/manifest.json 2 minutes after a start and every
// 6 hours after that (or on "Check now"). To install a release it:
//  - downloads it over HTTPS (GitHub's certificate checked against the
//    core's built-in CA bundle) into the spare app slot, checks the size and
//    SHA-256, and only then makes that slot the one to boot;
//  - restarts into it, after saving the VOC baseline and the trend history;
//  - keeps the new firmware only once it has Wi-Fi and a running sensor
//    within 5 minutes. Otherwise, or if it crashes or hangs and is power
//    cycled first, the old firmware comes back (the bootloader's rollback).
//    A version that came back that way is not installed automatically again.
//
// Automatic installs (a setting, on by default) happen between 03:00 and
// 05:00 local time, on USB power, and only on a release build. A
// development build (any other FW_VERSION, see tools/fw_version.py) only
// checks; "Install now" still installs the latest release on it.
//
// Pushed from a PC (tools/push_update.py, `pio run -t ota`): any build can
// also be sent straight to the monitor over the local network, on TCP port
// kPushPort. It goes through the same spare slot, checks and rollback. The
// request is signed with a key only the PC and the monitor know
// (include/ota_push_key.h, gitignored); a build that has the key stores it
// in NVS, so the monitor keeps accepting pushes after it installs a release
// (which has no key of its own). No key known = the port is never opened.
//   POST /firmware HTTP/1.1
//   Content-Length: <image bytes>
//   X-Version: <FW_VERSION of the image>
//   X-SHA256: <image SHA-256, lowercase hex>
//   X-Time: <unix seconds; within 5 minutes of the monitor's clock>
//   X-Signature: hex HMAC-SHA256(key, "<version>\n<length>\n<sha256>\n<time>")
//   Expect: 100-continue
// The monitor answers 100 Continue once the signature checks out, then 200
// when the image is in the spare slot (it restarts into it), or 4xx/5xx with
// the reason as text.
//
// The download runs in its own task; everything here is called from loop().

#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum class OtaPhase : uint8_t {
  Idle,
  Checking,
  Downloading,
  Restarting,  // downloaded and checked; restarting into it
};

struct OtaStatus {
  char version[32];  // the running firmware
  char slot[8];      // app slot it runs from: app0 / app1
  bool release;      // version is vX.Y.Z, not a development build
  bool verifying;    // just updated: kept only once Wi-Fi and the sensor work
  char latest[32];   // latest release, "" until a check has succeeded
  bool available;    // latest can be installed: newer, or this is a dev build
  bool skipped;      // latest came back here once; not installed automatically
  OtaPhase phase;
  char target[32];   // the version being installed (Downloading, Restarting)
  bool byHand;       // that install was started by hand: Install now or a push
  uint8_t progress;  // percent, while downloading
  time_t checkedAt;  // last successful check (epoch), 0 = none
  char message[112]; // outcome of the last check, install or update
  time_t messageAt;  // when (epoch), 0 = unknown
  bool autoInstall;
  bool pushReady;    // a push key is known: builds can be pushed from a PC
};

constexpr uint16_t kPushPort = 8080;

// In setup(), after the clock is set (ds3231Begin()).
void otaBegin();
// Every loop(): scheduled checks and installs, the check after an update,
// and the restart into a downloaded update.
void otaPoll();
OtaStatus otaStatus();
// Start a check or an install in the background. False, with the reason,
// when one is already running or there is no network.
bool otaCheckNow(char* error, size_t size);
bool otaInstallNow(char* error, size_t size);
void otaSetAuto(bool on);

#ifdef OTA_TEST_HOOKS
// Test builds only: installs a copy of the running firmware as if it were
// an update, to try the restart, the check after it and both rollbacks
// without a release. fail: "" (works), "verify" (never confirms, rolls back
// after 2 minutes), "crash" (crashes before confirming).
bool otaTestSelfCopy(const char* fail, char* error, size_t size);
#endif
