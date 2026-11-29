// The status light's rule and the BOOT button's count, one tenth of a second at a time: hub.cpp's statusTask and
// resetTask run them (statusPass, bootPass) for ever. Part of hub.cpp. The color goes out through lights.h (rgbSet),
// Thread's role through hub_care.h's ThreadChip and the Commissioning window through hub_matter.h's MatterChip, so
// this file runs on the Mac (firmware/tilt_hub/test/hub_board_test.cpp).
#pragma once
#include <cstdint>
#include <esp_log.h>
#include "hub_store.h"                           // ctrls, MAX_CTRL, KEY_IN, otaFor, ms
#include "hub_matter.h"                          // matterUp, inHome, matterChip
#include "hub_care.h"                            // newOnes, threadChip
static bool netUp();                             // hub_api.h
static void rgbSet(uint8_t r, uint8_t g, uint8_t b);   // lights.h

static volatile uint32_t lightTestUntil = 0;     // millis: /api/light sets the lights until then (statusPass waits)

// ---- the status light (docs: firmware/tilt_hub/README.md, the app's hub page). Off when all is well; bright and
// plain when something needs a look. The most urgent one shows:
//   blinking white   factory reset (BOOT held)
//   blinking blue    being added to Apple Home or Alexa right now
//   flashing red     a problem: no Wi-Fi (once in a home: a new hub gets its Wi-Fi from Apple Home as it is added),
//                    no Thread network, Matter not running, or a controller set up with the hub silent for 30 min
//                    (not in the first 90 s after a start, while all that comes up)
//   blinking purple  installing an update (the hub's own, or one it sends to a controller)
//   solid blue       ready to be added to Apple Home or Alexa
//   solid green      a new controller nearby, waiting for setup in the app
//   slow yellow      a controller's battery is too low to move its blinds (its `low` flag)
static volatile int resetHeld = 0;               // bootPass: tenths of a second BOOT has been held (1000: resetting)
// The Commissioning window is open; a home app is adding the hub right now. Read on the Matter thread (windowLook).
static volatile bool windowSeen = false, addingSeen = false;
struct StatusSeen {
  int tick = 0;                                  // tenths of a second since statusTask started
  uint32_t shown = 0xFFFFFFFF;                   // the color now on the light (0xRRGGBB), to send only changes
  int role = 0;                                  // Thread's role, looked at once a second
  bool wifi = false;                             // on Wi-Fi, looked at once a second
};
static StatusSeen statusSeen;
static void windowLook(intptr_t) {               // on the Matter thread
  windowSeen = matterChip().windowOpen();
  addingSeen = matterChip().beingAdded();
}
// The color the light should show at this tick (0xRRGGBB; 0: dark).
static uint32_t statusWant(int tick) {
  uint32_t now = ms();
  bool silent = false, low = false, fresh = false;
  for (int c = 0; c < MAX_CTRL; c++) {
    const Ctrl &k = ctrls[c];
    if (!k.used || k.s.keyState != KEY_IN) continue;   // not set up with the hub (new, or factory reset): not missed
    if (now > 1800000 && (!k.seen || now - k.seen > 1800000)) silent = true;
    if (k.low) low = true;
  }
  for (auto &n : newOnes) if (n.seen && now - n.seen < 300000) fresh = true;
  bool problem = now > 90000 && (!matterUp || (!statusSeen.wifi && inHome) || statusSeen.role < 2 || silent);   // 2: a Thread child
  auto blink = [&](int onTicks, int offTicks) { return tick % (onTicks + offTicks) < onTicks; };
  if (resetHeld >= 1000) return blink(1, 1) ? 0xFFFFFF : 0;
  if (resetHeld >= 5) return blink(3, 3) ? 0xFFFFFF : 0;
  if (addingSeen) return blink(2, 2) ? 0x0000FF : 0;
  if (problem) return blink(5, 5) ? 0xFF0000 : 0;
  if (otaFor >= 0) return blink(2, 2) ? 0xA000FF : 0;
  if (windowSeen) return 0x0000FF;
  if (fresh) return 0x00FF00;
  if (low) return blink(10, 20) ? 0xFFA000 : 0;
  return 0;
}
// One tenth of a second of the light (statusTask, after each 100 ms).
static void statusPass() {
  StatusSeen &s = statusSeen;
  int tick = s.tick++;
  if (lightTestUntil) {                          // the owner's light test (/api/light); 0: none (so no false "on" after 25 days)
    if ((int32_t)(lightTestUntil - ms()) > 0) { s.shown = 0xFFFFFFFF; return; }
    lightTestUntil = 0;
  }
  if (tick % 10 == 0) {                          // once a second: Thread, Wi-Fi and Matter
    s.role = threadChip().look().role;
    s.wifi = netUp();
    if (matterUp) matterChip().onMatter(windowLook, 0);
  }
  uint32_t want = statusWant(tick);
  if (want != s.shown) { rgbSet(want >> 16, (want >> 8) & 0xFF, want & 0xFF); s.shown = want; }
}

// ---- factory reset: hold the BOOT button (GPIO9) for 10 seconds. The status light shows it (statusWant): white
// blinking while BOOT is held, fast as it resets. What is erased and kept: resetTask in hub.cpp.
static int bootHeld = 0;                         // tenths of a second BOOT has been held
// One tenth of a second of the BOOT button (pressed: held down). True once it has been held for 10 seconds.
static bool bootPass(bool pressed) {
  bootHeld = pressed ? bootHeld + 1 : 0;
  resetHeld = bootHeld;
  if (bootHeld == 30) ESP_LOGW(TAG, "BOOT held: keep holding for a factory reset");
  if (bootHeld < 100) return false;
  resetHeld = 1000;                              // resetting: fast white
  return true;
}
