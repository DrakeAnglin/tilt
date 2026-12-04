// The Tilt Hub's Matter side: one bridged Window covering per blind (what Home sees: home_view.h), the hub's own
// Apple Home setup code, the homes it is in, and the Commissioning window. Part of hub.cpp. Every decision is here;
// the Matter SDK's calls are behind MatterChip (hub_chip_matter.h on the chip, a fake in the tests), so this file
// runs on the Mac (firmware/tilt_hub/test/hub_board_test.cpp).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <esp_log.h>
#include <esp_random.h>
#include <bootloader_random.h>
#include <mdns.h>
#include <nvs.h>
#include "logic.h"                               // HomeCode and its rules
#include "home_view.h"                           // what Home sees, the same rules as a controller on Wi-Fi
#include "hub_store.h"                           // ctrls, stateMx, nv, ms, saveCtrls
#include "hub_pair.h"                            // hubOwned, hubId
static std::string ctrlCommand(const Held &h, const std::string &cmd);   // hub_ctrl.h
static std::string hubIp();                                      // hub_api.h
static void announce(int c);                                      // hub_api.h

// ---- the Matter SDK's side: calls only, no decisions. Unless a call says otherwise, it is made on the Matter thread
// (onMatter) or with the Matter stack lock held (lock).
struct MatterHome { unsigned index, vendor; uint64_t node; std::string label; };   // a home (fabric) as Matter keeps it
struct MatterChip {
  virtual void onMatter(void (*fn)(intptr_t), intptr_t arg) = 0;   // any task: fn runs on the Matter thread, later
  virtual void lock() = 0;                       // any task but the Matter thread; not twice
  virtual void unlock() = 0;
  // A Window covering (a bridged endpoint) named `label` with this unique id: made (resumeId 0) or brought back at
  // its old endpoint, and turned on. Its endpoint, or 0 if it could not be made.
  virtual uint16_t tileMake(uint16_t resumeId, const char *label, const char *uid) = 0;
  virtual void tileDrop(uint16_t ep) = 0;
  virtual void tileLabel(uint16_t ep, const char *label) = 0;   // label: kept by the caller
  virtual void tileReachable(uint16_t ep, bool yes) = 0;
  virtual void tileLift(uint16_t ep, uint16_t lift) = 0;         // Current, lift hundredths
  virtual void tileTarget(uint16_t ep, uint16_t lift) = 0;       // Target (its callback comes back: homeAsked)
  virtual void tileMoving(uint16_t ep, uint8_t opBits) = 0;      // OperationalStatus
  virtual void tileBattery(uint16_t ep, uint8_t halfPercents, uint8_t level) = 0;   // Battery level, Low / Critical
  virtual int homeCount() = 0;                   // the homes (fabrics) the hub is in
  virtual std::vector<MatterHome> homes() = 0;
  virtual bool windowOpen() = 0;                 // the Commissioning window
  virtual bool beingAdded() = 0;                 // a home app is adding the hub right now (the fail-safe is armed)
  virtual void openWindow() = 0;                 // 15 minutes, Bluetooth and Wi-Fi, for the hub's own code
  // 15 minutes, Wi-Fi only, for a one-time code (its verifier and salt), opened by the hub's first home. False if not.
  virtual bool openShareWindow(uint16_t disc, const uint8_t verifier[97], const uint8_t salt[32]) = 0;
  virtual void closeWindow() = 0;
  // Any task, no lock: a code's verifier (false if not made), and its 11 digits and QR text (false if not made).
  virtual bool verifier(uint32_t iter, const uint8_t salt[32], uint32_t pin, uint8_t out[97]) = 0;
  virtual bool codeText(uint32_t pin, uint16_t disc, bool onNetwork, std::string &manual, std::string &qr) = 0;
  virtual void useHomeCode() = 0;                // before Matter starts: it takes homeCode, and Tilt's own names
  virtual ~MatterChip() {}
};
static MatterChip &matterChip();

static bool matterUp = false;                    // Matter started (hub.cpp)
static Deadline homeWindow;                      // the owner asked to add the hub to Apple Home: the window kept open (uptimeMs)
static std::string homeManual, homeQr;           // the code to type and the QR text (USB log, and to the controllers)
static std::string shareManual, shareQr;         // the one-time code for another home app (shareCodeJson)
static Deadline shareWindow;                     // that code's Commissioning window is open (uptimeMs)
static volatile bool inHome = false;             // added to Apple Home (or another Matter home)
static const char *BUSY_JSON = "{\"ok\":0,\"err\":\"a home app is adding the Tilt Hub right now: try again in a minute\"}";
static std::string homesJson();

// ---- Matter: one bridged Window covering per blind
static bool epFind(uint16_t ep, int &c, int &p) {
  for (c = 0; c < MAX_CTRL; c++) if (ctrls[c].used) for (p = 0; p < PORTS; p++) if (ctrls[c].s.ep[p] == ep) return true;
  return false;
}
// Blind p's tile (or the one for all of them), named `name` ("Blinds" when it has none).
static uint16_t tileMake(int c, int p, uint16_t resumeId, const char *name) {
  char uid[24];
  snprintf(uid, sizeof uid, "%s-%d", ctrls[c].s.id, ctrls[c].s.sep ? p + 1 : 0);
  return matterChip().tileMake(resumeId, name && name[0] ? name : "Blinds", uid);
}
static bool selfUpd = false;                     // the hub is setting what a tile shows: not an ask from Home
static void dropTile(Ctrl &k, int p) {
  matterChip().tileDrop(k.s.ep[p]);
  ESP_LOGI(TAG, "%s: Home tile %d removed", k.s.id, k.s.ep[p]);
  k.s.ep[p] = 0;
  k.tileLift[p] = k.tileOp[p] = -1;
  k.tileLabel[p][0] = 0;
}
// A Port the controller's board has (Ctrl::there): one it does not have is never shown (#386).
static bool portThere(const Ctrl &k, int p) { return (k.there >> p) & 1; }
// The blinds tile t stands for: all the shown ones (one tile), or blind t (one tile per blind).
static int tileBlinds(const Ctrl &k, int t, BlindNow *out) {
  int n = 0;
  for (int p = 0; p < PORTS; p++) {
    const Ctrl::B &b = k.b[p];
    if (b.hid || !b.ok || !portThere(k, p) || (k.s.sep && p != t)) continue;
    out[n++] = {b.tilt == INT32_MIN ? NAN : (float)b.tilt, b.mov != 0, b.tgt == INT32_MIN ? NAN : (float)b.tgt};
  }
  return n;
}
// What controller c said, on its tiles. On the Matter thread.
static void applyStatus(intptr_t ci) {
  int c = (int)ci;
  MatterChip &mc = matterChip();
  xSemaphoreTake(stateMx, portMAX_DELAY);
  Ctrl &k = ctrls[c];
  bool saved = false;
  if (k.sep >= 0 && k.sep != k.s.sep) {          // the controller's tile setting changed: start the tiles again
    for (int p = 0; p < PORTS; p++) if (k.s.ep[p]) dropTile(k, p);
    k.s.sep = k.sep;
    saved = true;
  }
  for (int t = 0; t < PORTS; t++) {
    BlindNow bl[PORTS];
    int n = tileBlinds(k, t, bl);
    // A tile is made for a blind that is set up; it stays when the blind is unplugged or not set up for a while
    // (Home keeps its room and automations). It goes only when the blind is hidden, its Port is not on the board
    // (it cannot come back), or the tile setting changes.
    bool anyShown = false;
    for (int p = 0; p < PORTS; p++) anyShown = anyShown || (!k.b[p].hid && portThere(k, p) && (!k.s.sep || p == t));
    bool want = k.sep >= 0 && (k.s.sep || t == 0) && (k.s.ep[t] ? anyShown : n > 0);
    const char *label = k.s.sep ? k.b[t].name : k.name;
    if (!want) { if (k.s.ep[t] && k.sep >= 0) { dropTile(k, t); saved = true; } continue; }
    if (!k.s.ep[t]) {                            // a tile Home has not seen
      uint16_t ep = tileMake(c, t, 0, label);
      if (ep) { k.s.ep[t] = ep; saved = true; strlcpy(k.tileLabel[t], label, 33); ESP_LOGI(TAG, "%s: new Home tile '%s' (endpoint %d)", k.s.id, label, ep); }
    }
    uint16_t ep = k.s.ep[t];
    if (!ep) continue;
    selfUpd = true;
    if (strcmp(k.tileLabel[t], label)) {         // renamed in the app
      strlcpy(k.tileLabel[t], label, 33);
      mc.tileLabel(ep, k.tileLabel[t]);
    }
    mc.tileReachable(ep, k.seen && ms() - k.seen < 1500000);   // not heard for 25 minutes: not responding
    HomeView v = homeViewOf(bl, n);
    HomeSend s = homeSendOf(v, k.tileLift[t] < 0, k.tileLift[t], k.tileOp[t]);
    if (s.lift) {
      k.tileLift[t] = v.lift;
      mc.tileLift(ep, (uint16_t)v.lift);
      if (s.target) mc.tileTarget(ep, (uint16_t)v.lift);
    }
    if (s.op) { k.tileOp[t] = v.op; mc.tileMoving(ep, s.opBits); }
    if (k.pct >= 0) mc.tileBattery(ep, homeBatPercent(k.pct), homeChargeLevel(k.pct));
    selfUpd = false;
  }
  if (saved) saveCtrls();
  xSemaphoreGive(stateMx);
}
// Home shows what controller c said, soon (on the Matter thread). Nothing while Matter is not running.
static void homeShow(int c) { if (matterUp) matterChip().onMatter(applyStatus, (intptr_t)c); }
// The tiles Home already knows, at the same endpoints as before, once Matter has started (it reads which endpoint
// numbers are taken). On the Matter thread.
static void tilesBack(intptr_t) {
  inHome = matterChip().homeCount() > 0;
  xSemaphoreTake(stateMx, portMAX_DELAY);
  for (int c = 0; c < MAX_CTRL; c++)
    for (int p = 0; p < PORTS; p++) {
      if (!ctrls[c].used || !ctrls[c].s.ep[p]) continue;
      if (!tileMake(c, p, ctrls[c].s.ep[p], nullptr)) { ESP_LOGW(TAG, "%s: tile %d could not come back", ctrls[c].s.id, ctrls[c].s.ep[p]); ctrls[c].s.ep[p] = 0; }
    }
  xSemaphoreGive(stateMx);
}

// Home asked a tile to move: done by movePass on a worker task (it waits for the controller). The move carries the
// tile, not a place: a replace can move the tile to another controller while the move waits (hub_store.h Held).
struct Move { uint16_t ep; int lift; };
static QueueHandle_t moves;
// A Target from Home (Matter's callback, on its thread): the ones the hub set itself are not asks.
static void homeAsked(uint16_t ep, uint16_t lift) {
  int c, t;
  if (selfUpd || !homeLiftValid(lift) || !epFind(ep, c, t)) return;
  Move m = {ep, lift};
  xQueueSend(moves, &m, 0);
}
// One move from the queue, waiting up to `wait` for it: to whoever has the tile now, as a move or as a stop. False:
// none came.
static bool movePass(TickType_t wait) {
  Move m;
  if (xQueueReceive(moves, &m, wait) != pdTRUE) return false;
  int c, t;
  Held h;
  char cmd[60];
  xSemaphoreTake(stateMx, portMAX_DELAY);
  bool found = epFind(m.ep, c, t);
  if (found) {
    h = heldAt(c);
    const Ctrl &k = ctrls[c];
    BlindNow bl[PORTS];
    int n = tileBlinds(k, t, bl);
    bool moving = false;
    for (int i = 0; i < n; i++) moving = moving || bl[i].busy;
    bool stop = homeAskIsStop(moving, m.lift, k.tileLift[t]);    // Home's "stop": go to where you are
    if (stop) strlcpy(cmd, "/api/stop", sizeof cmd);
    else if (k.s.sep) snprintf(cmd, sizeof cmd, "/api/home?b=%d&lift=%d", t, m.lift);
    else snprintf(cmd, sizeof cmd, "/api/home?b=all&lift=%d", m.lift);
  }
  xSemaphoreGive(stateMx);
  if (!found) { ESP_LOGW(TAG, "Home: tile %u is gone, no move", (unsigned)m.ep); return true; }
  uint32_t t0 = ms();
  std::string r = ctrlCommand(h, cmd);
  ESP_LOGI(TAG, "Home: %s %s -> %s (%lu ms)", h.id, cmd, r.empty() ? "no answer" : r.c_str(), (unsigned long)(ms() - t0));
  return true;
}

// ---- the hub's own Apple Home setup code: made at random on the first start and kept (never the public test code)
static HomeCode homeCode;
static void homeCodeBegin() {                      // before Bluetooth and Matter start (the random source needs the radio off)
  size_t n = sizeof homeCode;
  if (nvs_get_blob(nv, "homecode", &homeCode, &n) != ESP_OK || !homeCodeKeep(homeCode, n)) {
    HomeCode c = {HOME_CODE_MAGIC, 0, 1000, 0, {}, {}};
    bootloader_random_enable();
    do esp_fill_random(&c.pin, sizeof c.pin); while (!setupPinValid(c.pin %= 100000000));
    esp_fill_random(&c.disc, sizeof c.disc);
    c.disc &= 0xFFF;
    esp_fill_random(c.salt, sizeof c.salt);
    bootloader_random_disable();
    if (matterChip().verifier(c.iter, c.salt, c.pin, c.verifier)) {
      homeCode = c;
      nvs_set_blob(nv, "homecode", &homeCode, sizeof homeCode);
      nvs_commit(nv);
    }
  }
  matterChip().useHomeCode();
  std::string manual, qr;
  if (matterChip().codeText(homeCode.pin, homeCode.disc, false, manual, qr)) {
    homeManual = manualCodeDashed(manual);
    homeQr = qr;
    printf("HUB SETUP CODE %s  QR %s\n", homeManual.c_str(), homeQr.c_str());   // USB log
  }
}

// The hub itself on Bonjour (_tilthub._tcp): its address and whether it has an owner (a new hub says owned=0).
static void announceHub() {
  std::string ip = hubIp(), id = hubId();
  if (ip == "0.0.0.0") return;
  mdns_txt_item_t t[] = {{"ip", ip.c_str()}, {"id", id.c_str()}, {"owned", hubOwned() ? "1" : "0"}};
  if (mdns_service_txt_set_for_host("Tilt Hub", "_tilthub", "_tcp", nullptr, t, 3) != ESP_OK) mdns_service_add_for_host("Tilt Hub", "_tilthub", "_tcp", nullptr, 80, t, 3);
}
// The homes the hub is in (Matter fabrics), read fresh: `home` is 1 if there is any. Each one with its maker's
// number (Apple's is 4996), the hub's node ID in it, and its label. Apple adds two (the home and the iPhone's iCloud
// Keychain) and leaves the Keychain one when the hub is removed from Home, so `home` alone can't say "in Apple Home":
// the app compares the node IDs with the accessories Apple Home has (HomeSetup.inHome).
static std::string homesJson() {
  if (!matterUp) return std::string("\"homes\":[],\"home\":") + (inHome ? "1" : "0");   // Matter not running: nothing to lock or read
  matterChip().lock();
  std::vector<MatterHome> hs = matterChip().homes();
  matterChip().unlock();
  std::string j = "\"homes\":[";
  int n = 0;
  for (const MatterHome &h : hs) {
    std::string label;
    for (char c : h.label) if (c != '"' && c != '\\' && (unsigned char)c >= 32 && (unsigned char)c < 127) label += c;   // plain ASCII: always good JSON
    char one[128];                               // node: the hub's own ID in that home (Apple Home shows it per accessory)
    snprintf(one, sizeof one, "%s{\"i\":%u,\"vendor\":%u,\"node\":\"%016llX\",\"label\":\"%s\"}", n ? "," : "", h.index, h.vendor,
             (unsigned long long)h.node, label.c_str());
    j += one;
    n++;
  }
  inHome = n > 0;
  return j + "],\"home\":" + (n ? "1" : "0");
}
// What Matter tells the hub (on its thread): added to a home, a home gone, on Wi-Fi.
static void onHomeAdded() { inHome = true; ESP_LOGI(TAG, "added to a home"); }
static void onHomeRemoved() { inHome = matterChip().homeCount() > 0; }
static void onWifiUp() {
  for (int c = 0; c < MAX_CTRL; c++) ctrls[c].announced = false;
  announceHub();
  for (int c = 0; c < MAX_CTRL; c++) if (ctrls[c].used && ctrls[c].addrOk) announce(c);
  ESP_LOGI(TAG, "on Wi-Fi at %s", hubIp().c_str());
}

// ---- the Commissioning window: a home app adds the hub while it is open. Never opened or closed while a home app is
// adding the hub (beingAdded).
static void windowAgain(intptr_t) {
  if (matterChip().homeCount() == 0 && !matterChip().windowOpen()) {
    matterChip().openWindow();
    ESP_LOGI(TAG, "pairing window open again (not in a home yet)");
  }
}
// Not in a home yet: Apple Home can add the hub in its first 15 minutes after power-on, and for 15 minutes after the
// owner opens "Add Tilt Hub to Apple Home" in the app (sealed /api/homecode). Not open all the time. The care task
// calls this.
static void homeWindowCare() {
  if (matterUp && (uptimeMs() < 900000 || homeWindow.open(uptimeMs()))) matterChip().onMatter(windowAgain, 0);
}
static void windowIfClosed(intptr_t) { if (!matterChip().windowOpen()) matterChip().openWindow(); }
// /api/homecode: the hub's own code, and its window opened now (Apple's add screen comes next).
static std::string homeCodeJson() {
  if (matterUp) {
    // Also when the hub still counts a home: the owner asked, and that home may be gone (removed in its own app
    // without the hub hearing of it). Matter allows a hub in several homes. The automatic window (homeWindowCare)
    // stays for a hub in no home only. The check and the window change happen in one go (under the lock), so the
    // code given is always the one the window takes.
    MatterChip &mc = matterChip();
    mc.lock();
    bool busy = mc.beingAdded();
    if (!busy) {
      // A window open for an Alexa code takes only that code: swap it for one that takes the hub's own code.
      if (mc.windowOpen() && shareWindow.open(uptimeMs())) { mc.closeWindow(); shareWindow.close(); }
      if (!mc.windowOpen()) mc.openWindow();
    }
    mc.unlock();
    if (busy) return BUSY_JSON;
    homeWindow.openFor(uptimeMs(), 900000);
  }
  return "{\"ok\":1,\"code\":\"" + homeManual + "\",\"qr\":\"" + homeQr + "\"," + homesJson() + "}";
}

// ---- a one-time code for another home app (Alexa, Google Home, SmartThings), issue #18
// Matter lets a device be in several homes. A hub already in one gets the next by an "enhanced" Commissioning window:
// a fresh random code, good for 15 minutes and one home, over the home Wi-Fi only (Apple Home's "Turn On Pairing
// Mode" does the same). Every Matter home app must take this kind of code. A hub in no home yet gives its own code,
// opened as for Apple Home (Bluetooth too, so the app can give it Wi-Fi). Asking again while a code is still good
// gives the same code, so a second tap does not break the first.
static std::string shareCodeJson() {
  if (!matterUp) return "{\"ok\":0,\"err\":\"the hub's Matter is not running yet: try again in a minute\"}";
  MatterChip &mc = matterChip();
  mc.lock();
  bool homed = mc.homeCount() > 0;
  bool same = homed && shareWindow.left(uptimeMs()) > 60000 && mc.windowOpen();
  bool busy = mc.beingAdded();
  mc.unlock();
  if (busy && !same) return BUSY_JSON;            // its window stays; the code still good is given (same) as before
  if (!homed) {                                  // the first home: the hub's own code (like /api/homecode)
    homeWindow.openFor(uptimeMs(), 900000);
    mc.onMatter(windowIfClosed, 0);
    return "{\"ok\":1,\"code\":\"" + homeManual + "\",\"qr\":\"" + homeQr + "\",\"mins\":15,\"first\":1," + homesJson() + "}";
  }
  if (!same) {
    uint32_t pin;
    uint16_t disc;
    uint8_t salt[32], ver[97];
    do esp_fill_random(&pin, sizeof pin); while (!setupPinValid(pin %= 100000000));   // the radio is on: true random
    esp_fill_random(&disc, sizeof disc);
    disc &= 0xFFF;
    esp_fill_random(salt, sizeof salt);
    if (!mc.verifier(1000, salt, pin, ver)) return "{\"ok\":0,\"err\":\"could not make a code\"}";
    mc.lock();
    if (mc.beingAdded()) { mc.unlock(); return BUSY_JSON; }   // began just now
    mc.closeWindow();                            // a window still open (the start-up one, an older code) goes
    bool opened = mc.openShareWindow(disc, ver, salt);
    mc.unlock();
    if (!opened) return "{\"ok\":0,\"err\":\"the hub could not open pairing\"}";
    std::string manual, qr;
    if (!mc.codeText(pin, disc, true, manual, qr)) return "{\"ok\":0,\"err\":\"could not make a code\"}";
    shareManual = manualCodeDashed(manual);
    shareQr = qr;
    shareWindow.openFor(uptimeMs(), 900000);
    ESP_LOGI(TAG, "pairing open for another home app for 15 minutes");
  }
  int mins = (int)(shareWindow.left(uptimeMs()) / 60000);
  return "{\"ok\":1,\"code\":\"" + shareManual + "\",\"qr\":\"" + shareQr + "\",\"mins\":" + std::to_string(mins < 1 ? 1 : mins) + "," + homesJson() + "}";
}
