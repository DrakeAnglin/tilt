// What the Tilt Hub keeps about each controller, in memory and in flash: Saved, Ctrl, the link state (ctrl_link.h),
// the NVS handle and the state lock, save and load. Part of hub.cpp: included once, in order (one compiled file).
// The first part: it includes what it uses by its SDK name, so it compiles with nothing before it (on the Mac too).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include <nvs.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <lwip/sockets.h>
#include "logic.h"                               // PORTS (the controller's own rules)
#include "ctrl_link.h"                           // CtrlLink, KeyState
#include "deadline.h"                            // Deadline: a new controller's 15 minutes (blinds_matter/main)
const uint16_t HUB_PORT = 49100;
const int MAX_CTRL = 4;                          // PORTS: logic.h
static uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }   // plain ages; wraps every 49.7 days
static uint64_t uptimeMs() { return (uint64_t)(esp_timer_get_time() / 1000); }   // timed windows (deadline.h): never wraps
static int rng(void *, unsigned char *b, size_t n) { esp_fill_random(b, n); return 0; }
static uint8_t htopic[16];                       // the hub's own alert topic: made and kept by keysBegin (hub_pair.h)

// ---- what the hub knows about each controller (the part in flash: Saved)
struct Saved {
  char id[13];
  uint8_t keyState;                              // KeyState: the hub's own key on this controller
  uint8_t cid[8], key[32];
  uint16_t ep[PORTS];                            // Home tiles (Matter endpoints, 0 = none): ep[0] alone = all the blinds,
  uint8_t sep;                                   //   or with sep = 1 one tile per blind (the controller's "hksep")
};
// KeyState (ctrl_link.h): no key / asked to join, waiting / let in
enum OtaState { OTA_NONE = 0, OTA_SENDING = 1, OTA_CHECKING = 2, OTA_DONE = 3, OTA_FAILED = 4 };   // the app reads these numbers
struct SavedV1 { char id[13]; uint8_t keyState; uint8_t cid[8], key[32]; uint16_t ep[PORTS]; };
struct Ctrl {
  Saved s;
  bool used;
  char name[33];
  char fw[24];                                   // its firmware version (from its pushes)
  sockaddr_in6 addr;
  bool addrOk;
  uint32_t seen;                                 // ms of the last message from it
  int closeUp, pct, low;
  int chg;                                       // on the charging cable: 1 yes, 0 no, -1 not said (older controller)
  int src;                                       // Power source, passed on as sent (0 battery, 1 solar, 2 USB, 3 unknown); -1 not said
  struct B { char name[33]; int hid, ok, tilt, tgt, mov; } b[PORTS];
  int sep;                                       // what the controller says now (-1 = not heard yet)
  int there = (1 << PORTS) - 1;                  // the Ports its board has, a bit each (bit 0 = Port 1; wire.h thereOfWire)
  int tileLift[PORTS], tileOp[PORTS];            // what each tile last showed Home (-1 = nothing yet)
  char tileLabel[PORTS][33];
  char pushBoot[9];                              // the controller's boot id from its last push
  std::string hello;                             // its last hello answer, given to the app straight from the hub
  char helloBoot[9];
  bool announced;
  uint32_t cv;                                   // checksum of its settings (from its pushes)
  int own;                                       // it has an owner (from its pushes; -1 not known yet)
  bool met;                                      // the hub has heard from it since this start
  Deadline justMet;                              // open 15 minutes from then: it may take an old one's place (/api/replace)
  int otaSt;                                     // OtaState: firmware through the hub
  int otaPct;
  char otaErr[64];
  uint16_t rloc;                                 // its Thread short address, while known
  uint32_t pushN;                                // the count on its last proven push (this boot)
  Deadline upload;                               // an Owner allowed one firmware upload for it while open (sealed /api/upload)
  Deadline topicAsk;                             // its alert topic not asked again while open (10 minutes): hub_alerts.h
  SemaphoreHandle_t mx;                          // one request to this controller at a time
};
static Ctrl ctrls[MAX_CTRL];
// What a controller's place holds before the controller is heard: "not said" for what its pushes tell, nothing shown
// in Home yet. At a start (hub.cpp) and for a clean place (cleanPlace).
static void notHeardYet(Ctrl &k) {
  k.pct = -1; k.chg = -1; k.src = -1; k.sep = -1; k.own = -1;
  k.there = (1 << PORTS) - 1;                    // every Port, until its push says otherwise
  for (auto &b : k.b) b.tilt = b.tgt = INT32_MIN;
  for (int t = 0; t < PORTS; t++) { k.tileLift[t] = k.tileOp[t] = -1; k.tileLabel[t][0] = 0; }
}
// The link to each controller (its boot id, the hub's counter): apart from ctrls[] because it holds locks; cleanPlace
// resets it. It and proofs[] are the only per-place state outside Ctrl: keep any other in Ctrl, so Ctrl{} clears it.
static CtrlLink links[MAX_CTRL];
// Per controller (flash "proof"): it has sent a proven push (from then on only proven ones count), and the boot count
// of the newest one (an older boot's push is never taken again).
struct PushProof { uint8_t on; uint32_t bn; };
static PushProof proofs[MAX_CTRL];
static void proofsSave();
static uint32_t constrain_u(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
struct OtaAck { bool ok, num; uint32_t next; };   // a controller's answer to a firmware piece (num: it gave an offset)
static QueueHandle_t otaAcks;
static bool hubTrial = false;                    // the hub runs new firmware it has not kept yet
static volatile int otaFor = -1;                 // the controller being updated (one at a time)
static SemaphoreHandle_t stateMx;              // ctrls[] (not the per-controller request lock)
static nvs_handle_t nv;
static void proofsSave() { nvs_set_blob(nv, "proof", proofs, sizeof proofs); nvs_commit(nv); }
static void saveCtrls() {
  Saved all[MAX_CTRL] = {};
  for (int i = 0; i < MAX_CTRL; i++) if (ctrls[i].used) all[i] = ctrls[i].s;
  nvs_set_blob(nv, "ctrls", all, sizeof all);
  nvs_commit(nv);
}
static void loadCtrls() {
  { size_t pn = sizeof proofs; if (nvs_get_blob(nv, "proof", proofs, &pn) != ESP_OK || pn != sizeof proofs) memset(proofs, 0, sizeof proofs); }
  Saved all[MAX_CTRL] = {};
  size_t n = sizeof all;
  if (nvs_get_blob(nv, "ctrls", all, &n) != ESP_OK || n != sizeof all) {   // the first layout (no sep): keep the keys
    SavedV1 v1[MAX_CTRL];
    n = sizeof v1;
    if (nvs_get_blob(nv, "ctrls", v1, &n) != ESP_OK || n != sizeof v1) return;
    for (int i = 0; i < MAX_CTRL; i++) { memcpy(&all[i], &v1[i], sizeof v1[i]); all[i].sep = 1; }
  }
  for (int i = 0; i < MAX_CTRL; i++) if (all[i].id[0]) { ctrls[i].used = true; ctrls[i].s = all[i]; strlcpy(ctrls[i].name, "Blinds", sizeof ctrls[i].name); }
}
static int findCtrl(const char *id) { for (int i = 0; i < MAX_CTRL; i++) if (ctrls[i].used && !strcmp(ctrls[i].s.id, id)) return i; return -1; }
// Place c as no controller left it: a clean Ctrl (its request lock kept), its link reset, its push proofs gone (in
// flash too). It neither sets `used` nor saves ctrls. Under stateMx.
static void cleanPlace(int c) {
  Ctrl f{};
  f.mx = ctrls[c].mx;                            // set before the copy: ask() reads it without stateMx
  notHeardYet(f);
  ctrls[c] = f;
  links[c].reset();
  if (proofs[c].on || proofs[c].bn) { proofs[c] = {}; proofsSave(); }
}
// The one way a new controller gets a place (a hello answer, its first push): the first free one; when the hub is full,
// the place of one that never let the hub in, has no tiles, is not announced and has been quiet for 10 minutes (so
// made-up ids cannot fill the hub for good). Never the place being updated. Clean, with its id, saved. -1: none.
// Under stateMx.
static int newPlace(const char *id) {
  int c = -1;
  for (int i = 0; i < MAX_CTRL && c < 0; i++) if (!ctrls[i].used) c = i;   // (never otaFor: a replace waits for the update)
  for (int i = 0; i < MAX_CTRL && c < 0; i++) {
    bool tiles = false;
    for (int p = 0; p < PORTS; p++) tiles = tiles || ctrls[i].s.ep[p];
    if (otaFor != i && ctrls[i].s.keyState == KEY_NONE && !tiles && !ctrls[i].announced && ms() - ctrls[i].seen > 600000) c = i;
  }
  if (c < 0) return -1;
  cleanPlace(c);
  strlcpy(ctrls[c].s.id, id, sizeof ctrls[c].s.id);
  ctrls[c].used = true;
  saveCtrls();
  return c;
}
// A held place: place c and the id it held when the caller looked. /api/replace and a full hub (cleanPlace, newPlace)
// can hand a place on while a task waits (for a controller's answer, in a queue). The rule, for every wait: read the
// id before it; after it, send to the place or write to it only if it is still held. c -1: no place (never held).
struct Held { int c = -1; char id[13] = {0}; };
static Held heldAt(int c) {                      // under stateMx
  Held h;
  if (c < 0 || c >= MAX_CTRL || !ctrls[c].used) return h;
  h.c = c;
  strlcpy(h.id, ctrls[c].s.id, sizeof h.id);
  return h;
}
static Held heldNow(int c) { xSemaphoreTake(stateMx, portMAX_DELAY); Held h = heldAt(c); xSemaphoreGive(stateMx); return h; }
static Held heldOf(const char *id) { xSemaphoreTake(stateMx, portMAX_DELAY); Held h = heldAt(findCtrl(id)); xSemaphoreGive(stateMx); return h; }
// Place h.c still holds the controller it held (under stateMx).
static bool stillHeld(const Held &h) { return h.c >= 0 && ctrls[h.c].used && !strcmp(ctrls[h.c].s.id, h.id); }
