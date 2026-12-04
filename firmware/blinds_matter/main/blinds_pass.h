// One pass of the blinds task, and what Matter is told: the timers, an ask from Matter turned into a move or a stop,
// the motion code's tick, stay awake or doze, and the Window coverings' tilt, Target, moving state and Battery level.
// app_main.cpp runs it in the blinds task (take the controller lock, blindsPass(), give it, wait what it gave back) and
// hands what it reports to Matter through HomeChip. Tested on the Mac (test/controller_test.cpp), with a fake HomeChip.
//
//   One Window covering for all blinds by default (they move together). Setting "hksep" = 1: one per blind not hidden.
//   Matter counts "percent closed", in hundredths: lift 0 = open (slats level), 10000 = closed (home_view.h).
#pragma once
#include <cstdint>
#include <esp_log.h>
#include <esp_pm.h>
#include <driver/usb_serial_jtag.h>
#include "store.h"
#include "power.h"
#include "motion.h"
#include "api.h"                                 // lastWeb, pokeBlinds
#include "home_view.h"

// 1 while this firmware is being developed over USB: never doze (the Mac suspends an idle USB port, the chip then
// thinks the cable is gone, dozes, and its USB port stays off). Set to 0 for battery use.
#define DEV_STAY_AWAKE 0
static const char *TAG = "blinds";

// What the pass tells Matter, for one Window covering by its index: calls only, no decisions. The chip's is in
// app_main.cpp (Matter's endpoints and attributes); the tests have a fake that notes every call.
struct HomeChip {
  virtual void tilt(int e, int lift) = 0;                          // Current tilt, as lift hundredths
  virtual void target(int e, int lift) = 0;                        // Target, as lift hundredths
  virtual void moving(int e, uint8_t opBits) = 0;                  // still, opening or closing
  virtual void battery(int e, uint8_t halfPercents, uint8_t level) = 0;   // Battery level and its Low / Critical
  virtual ~HomeChip() {}
};
HomeChip &homeChip();
void webTick();                                  // web.h: the once-a-second work
bool hubOtaBusy();                               // hub_link.h: a firmware file is coming in

esp_pm_lock_handle_t awakeLock;                  // no dozing while held: made and taken at the start (app_main.cpp)

// The pass's memory. Set back to this at every start.
struct BlindsPass {
  int nEp = 0;                                   // Window coverings
  int epPort[PORTS] = {};                        // which blind a covering stands for; -1 = all of them
  volatile int32_t pend[PORTS] = {};             // a Target that arrived from Matter, lift hundredths; -1 = none
  int lastLift[PORTS] = {}, lastOp[PORTS] = {};  // what Matter was told last; -1 = nothing yet
  uint32_t lastP = 0, lastW = 0, lastB = 0, lastS = 0, lastR = 0;   // power sample, webTick, battery, status, report
  int lastPct = -1, lastLvl = -1;                // the Battery level Matter was told last
  bool was = false;                              // busy at the last report
  bool held = true;                              // the stay-awake lock (app_main.cpp takes it at the start)
};
BlindsPass pass;

// Which blinds get a Window covering: one for all, or one per blind that is not hidden and is on this board. Nothing asked, nothing sent
// yet. Gives back how many; app_main.cpp makes one Matter endpoint for each, in this order.
int passBegin() {
  BlindsPass &s = pass;
  s.nEp = 0;
  for (int i = 0; i < PORTS; i++) {
    s.pend[i] = -1; s.lastLift[i] = -1; s.lastOp[i] = -1;
    if (hkSeparate ? cfg.b[i].hidden || !portThere(i) : i > 0) continue;
    s.epPort[s.nEp++] = hkSeparate ? i : -1;
  }
  return s.nEp;
}
// A Target from Matter for covering e: a valid one is kept for the next pass and wakes the blinds task; anything
// else (null, over 10000) is dropped, never a close.
void homeAsk(int e, uint32_t lift) {
  if (e < 0 || e >= pass.nEp || !homeLiftValid(lift)) return;
  pass.pend[e] = (int32_t)lift;
  pokeBlinds();
}

// The shown positions are refreshed (wand turned by hand?) for a few seconds every minute.
bool uiActive() { return (lastWeb && millis() - lastWeb < 8000) || millis() % 60000 < 3500; }
float tiltOfLift(int lift) { return tiltOfHomeLift(lift, cfg.closeUp); }

// Tell Matter the Battery level: half percents and Low / Critical, only when one of them changed.
void reportBattery() {
  BlindsPass &s = pass;
  int pct = battPercent(vbatRest), lvl = homeChargeLevel(pct);
  if (pct == s.lastPct && lvl == s.lastLvl) return;
  s.lastPct = pct; s.lastLvl = lvl;
  for (int e = 0; e < pass.nEp; e++) homeChip().battery(e, homeBatPercent(pct), (uint8_t)lvl);
}
// Tell Matter where the blinds are. Lift = how far closed, whichever way the slats are closed.
void report(bool force) {
  BlindsPass &s = pass;
  for (int e = 0; e < s.nEp; e++) {
    BlindNow b[PORTS];
    int n = 0;
    for (int p = 0; p < PORTS; p++) {
      BlindReport r = blindNow(p);               // the same answer the app and the hub get
      if ((s.epPort[e] < 0 || s.epPort[e] == p) && r.movable) b[n++] = {r.tilt, r.busy, r.target};
    }
    HomeView v = homeViewOf(b, n);
    HomeSend h = homeSendOf(v, force, s.lastLift[e], s.lastOp[e]);
    if (h.lift) {
      s.lastLift[e] = v.lift;
      homeChip().tilt(e, v.lift);
      if (h.target) homeChip().target(e, v.lift);
    }
    if (h.op) {
      s.lastOp[e] = v.op;
      homeChip().moving(e, h.opBits);
    }
  }
}

// One pass, with the controller lock held. Gives back how long the blinds task may wait for the next (a command or a
// web request wakes it at once): 2 ms while a blind moves or waits its turn, 20 ms awake at rest, 500 ms dozing.
uint32_t blindsPass() {
  BlindsPass &s = pass;
  uint32_t now = millis();
  if (now - s.lastP >= 200) { s.lastP = now; powerSample(); }
  if (now - s.lastW >= 1000) { s.lastW = now; webTick(); }
  if (now - s.lastB >= 300000 || !s.lastB) { s.lastB = now ? now : 1; reportBattery(); }
  for (int e = 0; e < s.nEp; e++) {
    int32_t v = s.pend[e];
    if (v < 0) continue;
    s.pend[e] = -1;
    if (homeAskIsStop(moving(), v, s.lastLift[e])) { moveStop(); continue; }   // "stop" arrives as: go to where you are
    int started = moveBlinds(moveAsk(FROM_HOME, s.epPort[e], tiltOfLift(v))).started;   // (ends a gentle move too)
    ::event("Home: %d %% closed (%d blind%s)", (int)v / 100, started, started == 1 ? "" : "s");
  }
  if (!s.held) { esp_pm_lock_acquire(awakeLock); s.held = true; }   // no dozing while a sensor or motor is on
  motionTick();
  bool busy = moving() || bs[0].queued || bs[1].queued || bs[2].queued;
  // Dozing switches the chip's USB port off (no logs, no flashing). So: stay awake for the first minute after every
  // start, and for as long as a computer is connected by USB.
  // With nothing to do, the chip dozes between check-ins with the hub (USB charger and solar too; Home and the
  // web app still reach it). It stays fully awake: while moving, for a minute after a start, while
  // a computer is on its USB port, while someone uses the web app, or when asked to (/api/awake).
  bool stay = DEV_STAY_AWAKE || busy || uptimeMs() < 60000 || usb_serial_jtag_is_connected() ||
              (lastWeb && now - lastWeb < 15000) || keepAwake.open(uptimeMs()) || hubOtaBusy();
  if (!stay && s.held) { esp_pm_lock_release(awakeLock); s.held = false; }
  if (now - s.lastS >= 10000) {                  // a status line for whoever is watching the USB log
    s.lastS = now;
    ESP_LOGI(TAG, "battery %.2f V  rail %.2f V  input %.2f V | 1: %s %.0f mV %.1f deg tilt %.0f | 2: %s %.0f mV | 3: %s %.0f mV", vbatRest, vdd, vin,
             bs[0].present ? "plugged" : "empty", bs[0].mv, bs[0].ang, bs[0].tilt, bs[1].present ? "plugged" : "empty", bs[1].mv, bs[2].present ? "plugged" : "empty", bs[2].mv);
  }
  if (busy != s.was || now - s.lastR >= (busy ? 1000u : 5000u)) { s.lastR = now; report(busy != s.was); s.was = busy; }
  return busy ? 2 : stay ? 20 : 500;
}
