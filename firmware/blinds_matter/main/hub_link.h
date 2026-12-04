// The link to the Tilt Hub over Thread. The hub is Apple Home's Matter device for these blinds and
// passes the app's secured commands along, so this controller can sleep: it only wakes to check in with the hub.
//
// UDP on port 49100, one datagram each way:
//   hub -> controller   type (1) | seq (2) | payload       H hello, X secured command (sec.h), A ask to join,
//                                                        R recover (people.h), Q recovery progress. (No P: the first
//                                                        owner pairs over Bluetooth only.)
//   controller -> hub   type in lower case | seq | status (3 digits, "200") | answer
//   controller -> hub   '#' | seq | piece (1) | count (1) | part   an answer longer than 1000 bytes (status and answer),
//                                                        in up to 16 pieces; the hub joins them before passing it on
//   controller -> hub   'S' | "00" | status JSON           pushed when something changed, and every 10 minutes
//                                                        (b[].st: stalls since this start, for the hub's alerts)
//   controller -> hub   'L' | "00" | one event log line
//   controller -> hub   'G' | "00"                          leaving (factory reset): the hub stops announcing it
//   hub -> controller   's' | seq | "200" | epoch "." mac   the hub's answer to a push: the time, for the Schedules
//   hub -> controller   'B' | seq | size "." mac            begin a firmware file ('W' pieces, 'E' end follow)
// Proof ("mac"): the hub's own key here (an owner marks it, /api/hubkey) makes a link key both sides know; each message
// from the hub, and each push and goodbye from the controller, carries the first 16 bytes of an HMAC with it (sec.h
// hubMac), over a label, this controller's boot id and the message. Only a message with a good proof (or a command
// sealed with the hub's key) counts as the hub's: anything else on the Thread network is not trusted. Pushes carry a
// count ("\n" N "." mac after the JSON), so an old one cannot be sent again.
// After any message from the hub the controller checks in fast (Matter's active mode, 200 ms) for a few seconds.
// Searching: with its parent gone (the hub unplugged), OpenThread would keep the radio on to find one, and drain the
// battery. So after 2 minutes Thread and its interface go off, with a short try at each step (1, 5, then 15 minutes at
// most) and one at once when the controller wakes for its own reasons (hubSearchWake). The rule: hub_search.h. A
// status push the hub does not answer slows down the same way.
// The controller finds the hub with a link-local multicast (the hub is its parent), then uses the hub's own address. Commands are
// sealed end to end with the sender's own key: the hub can pass a phone's command along but cannot read or change it.
// Every decision is here and runs on the Mac (test/controller_test.cpp); every chip call (the UDP socket, OpenThread,
// Matter, the firmware flash) is behind HubChip, which hub_chip.h gives on the chip and the test gives itself.
//
#pragma once
#include <cstddef>
#include <string>
#include <vector>
#include <lwip/sockets.h>                        // the address type only
#include <esp_ota_ops.h>
#include <nvs_flash.h>
#include <esp_crc.h>
#include "api.h"
#include "sec.h"
#include "web.h"                                 // helloJson, ctrlId, FW_VERSION
#include "home_view.h"
#include "update.h"                              // otaWindow, fwSignatureOk, otaPending
#include "ota.h"                                 // OtaReceiver: the decisions about a firmware file
#include "letters.h"                             // letterDo: which letter gets which answer
#include "hub_search.h"                          // HubSearch: the hub lost, Thread off between tries

const uint16_t HUB_PORT = 49100;
const int HUB_ROLE_CHILD = 2;                    // OpenThread's roles: 0 off, 1 detached, 2 child, 3 router, 4 leader
const uint32_t HUB_PUSH_MS = 600000;             // the status push with the hub there: every 10 minutes

// ---- the chip's side (hub_chip.h on the chip, a fake in the test): calls only, no decisions
struct HubThread { int role, ch, rssi; uint16_t rloc; };   // where this controller is on Thread
struct HubOtaSink;
struct HubChip {
  virtual void listen() = 0;                     // open UDP port 49100 and start the hub task (it calls hubHeard)
  virtual int send(const sockaddr_in6 &to, const std::string &dg) = 0;   // bytes sent, or -1 with errno as the socket left it
  virtual sockaddr_in6 everyone() = 0;           // every Thread device next to this one (ff02::1, out of the Thread side)
  virtual HubThread thread() = 0;
  virtual void join(const uint8_t *dataset, size_t n) = 0;   // join that Thread network
  virtual void threadOn(bool on) = 0;            // Thread and its interface on or off (the search: hub_search.h)
  virtual void checkInFast() = 0;                // Matter's active mode for a few seconds
  virtual void listenAlways(bool on) = 0;        // the radio stays on (while a firmware file comes in)
  virtual void leaveHomes() = 0;                 // drop every Matter fabric
  virtual void openCommissioning() = 0;          // Matter's window, and the Bluetooth advertising with it
  virtual void closeCommissioning() = 0;
  virtual void eraseAndRestart() = 0;            // 1.5 s later, on its own task: factoryWipe()
  virtual HubOtaSink &otaSink() = 0;             // where a firmware file's bytes go
  virtual ~HubChip() {}
};
HubChip &hubChip();

volatile uint32_t hubSeen = 0;                   // millis of the last message from the hub (0 = none since this start)
// Thread to the hub works (a hello from it, or a sealed command through it): enough to keep a new firmware on trial,
// even before this controller knows which key is the hub's (an update does not wait for that).
volatile uint32_t hubLinkSeen = 0;
volatile bool hubWantsStatus = false;
static uint32_t bootN = 0;                       // counts every start (flash): pushes carry it, so an old one is never taken again
static volatile bool hubOtaStallReq = false;     // the blinds task saw an update stall; the hub task stops it
// The hub's addresses: written by the hub task and read by the blinds task, so both hold mx for them.
static sockaddr_in6 hubAddr;                     // where the hub last answered from (Thread build)
static bool hubAddrOk = false;
static sockaddr_in6 hubHelloAddr;                // where the hub's last hello came from (not proven: only for sending)
static bool hubHelloOk = false;
// What the link keeps between calls. started: hubBegin() ran (hubTick does nothing before). in: a backup coming in
// (hRestore). lastT: the newest time taken from the hub. lastJoin: the last ask or recovery ('A', 'R'): the same one
// sent again gets the same answer. lastHello: the last hello that asked for a status. The rest is hubTick's: the last
// status sent and when, since when the pushes have had no answer (0: the hub answers), the rejoin after leaving the
// homes, the log lines sent, the role, the homes left, the last open and close of commissioning, the battery percent
// sent, the push count, the failed sends logged, the search for a lost hub and the step it last logged.
struct HubMem {
  bool started = false;
  std::string in;
  long lastT = 0;
  KeptAnswer lastJoin;
  uint32_t lastHello = 0;
  std::string last;
  uint32_t lastAt = 0, quietAt = 0, rejoinAt = 0, logSent = 0;
  int lastRole = -1;
  bool left = false;
  uint32_t lastOpen = 0, lastClose = 0;
  int lastPct = -100;
  uint32_t pushN = 0;
  int fails = 0;
  HubSearch search;
  int searchStep = 0;
} hubMem;

// One Thread message carries about 1.2 KB; a longer answer to the hub goes in pieces (tilt_link.h LINK_PIECE, the hub
// joins them).
bool hubOk() { return hubSeen && millis() - hubSeen < 1200000; }   // heard from the hub in the last 20 minutes

static uint32_t backupCrc();
// What the hub needs to show the blinds in Apple Home. Whole numbers, so it only changes when a blind really moves.
std::string hubStatusJson(int pct) {
  std::string id = ctrlId(), boot = hexOf(bootId, 4);
  WirePushBlind b[PORTS];
  for (int i = 0; i < PORTS; i++) {
    BlindReport r = blindNow(i);
    b[i] = {cfg.b[i].name, cfg.b[i].hidden, r.movable ? 1 : 0, r.tilt, r.target, r.busy ? 1 : 0, (unsigned)movesStalled[i]};
  }
  return statusPushJson({id.c_str(), cfg.name, FW_VERSION, boot.c_str(), bootN, hkSeparate, pct, battOkToMove() ? 0 : 1, strcmp(chargeState(), "battery") ? 1 : 0,
                         powerSource(), cfg.closeUp, firstMoving(), backupCrc(), owned() ? 1 : 0, portsThere, b, PORTS});   // wire.h
}

// ---- the commands (owner; /api/home also for a Guest, so a hub let in as a Guest can move the blinds)
// Apple Home through the hub: the move a Matter command makes. lift = percent closed, hundredths.
esp_err_t hHome(httpd_req_t *r) {
  Lock l;
  std::string b = arg(r, "b");
  int one = b == "all" || b.empty() ? -1 : constrain(atoi(b.c_str()), 0, PORTS - 1), lift = argi(r, "lift");
  if (!homeLiftValid(lift)) return fail(r, "bad tilt");
  MoveResult m = moveBlinds(moveAsk(FROM_HOME, one, tiltOfHomeLift(lift, cfg.closeUp)));
  event("Home (hub): %d %% closed (%d blind%s)", lift / 100, m.started, m.started == 1 ? "" : "s");
  return m.started ? ok(r) : fail(r, m.why);
}
// The hub's Thread network (its dataset, hex). Kept in flash; the Thread build joins it at once.
void hubApply();
esp_err_t hHubJoin(httpd_req_t *r) {
  Lock l;
  std::string hex = arg(r, "ds");
  uint8_t tlv[254];
  size_t n = hex.length() / 2;
  if (n < 20 || n > sizeof tlv || !unhex(hex, tlv, n)) return fail(r, "bad network");
  nvs.putBytes("hubds", tlv, n);
  event("Tilt Hub network saved");
  hubApply();
  return ok(r);
}
// ---- settings backup: everything a replacement needs to carry on (names, schedules, marks, place, tuning, switches).
// Layout: "TB1" | sizes (3 x uint16) | settings (the old Wi-Fi fields cleared) | tune | schedule extras | sync par hksep pwm.
// A restore puts every value in range on the way in (schedules.h storedInRange; the ranges: logic.h and wire.h
// slotInRange) and refuses a bad place, so a damaged or hand-made blob cannot switch off the stall stop.
// A Tilt Hub keeps a copy (it fetches it when "cv", the checksum in the status push, changes) for the app to restore.
static std::string backupBlob() {
  Settings c = cfg;
  memset(c.ssid, 0, sizeof c.ssid); memset(c.pass, 0, sizeof c.pass);
  uint16_t sz[3] = {sizeof c, sizeof tune, sizeof sx};
  std::string b("TB1", 3);
  b.append((const char *)sz, sizeof sz);
  b.append((const char *)&c, sizeof c);
  b.append((const char *)&tune, sizeof tune);
  b.append((const char *)&sx, sizeof sx);
  uint8_t f[4] = {syncMode, parMode, hkSeparate, pwmSaved};
  b.append((const char *)f, sizeof f);
  return b;
}
static uint32_t backupCrc() { std::string b = backupBlob(); return esp_crc32_le(0, (const uint8_t *)b.data(), b.size()); }
esp_err_t hBackup(httpd_req_t *r) {              // the owner, or the hub (a Guest): read only
  Lock l;
  std::string b = backupBlob();
  return sendJson(r, "{\"ok\":1,\"cv\":" + std::to_string(esp_crc32_le(0, (const uint8_t *)b.data(), b.size())) + ",\"d\":\"" + hexOf((const uint8_t *)b.data(), b.size()) + "\"}");
}
// Owner: put a backup back, in pieces (o = offset in bytes, d = hex, end=1 on the last). Settings and the time zone
// take effect at once, and on a Tilt Hub so do Apple Home's tiles (the hub remakes them from the status). Only the
// controller's own Matter endpoints are added or removed only at the next start, for the Home layout (hksep) and,
// with one covering per blind, each blind's hidden (passBegin, blinds_pass.h). This does not restart; the app does,
// after a restore at setup.
esp_err_t hRestore(httpd_req_t *r) {
  Lock l;
  std::string &in = hubMem.in;
  uint32_t o = strtoul(arg(r, "o").c_str(), nullptr, 10);
  std::string hex = arg(r, "d");
  if (o == 0) in.clear();
  if (o != in.size() || hex.size() % 2 || in.size() + hex.size() / 2 > 2048) return fail(r, "pieces out of order");
  std::string piece(hex.size() / 2, 0);
  if (!unhex(hex, (uint8_t *)&piece[0], piece.size())) return fail(r, "bad piece");
  in += piece;
  if (arg(r, "end") != "1") return ok(r);
  static_assert(offsetof(Settings, magic) == 0 && offsetof(SchedExtra, magic) == 0, "backupRefusal reads each magic first");
  static_assert(offsetof(Tune, magic) == 0 && sizeof(Tune::magic) == 2, "backupRefusal reads the tune magic first, 16-bit");
  const BackupLayout lay = {sizeof cfg, sizeof tune, sizeof sx, CFG_MAGIC, SX_MAGIC, offsetof(Settings, tz), sizeof cfg.tz, TUNE_MAGIC};
  if (const char *why = backupRefusal((const uint8_t *)in.data(), in.size(), lay)) { in.clear(); return fail(r, why); }
  const char *p = in.data() + 9;                 // each part into a copy first
  Settings c; memcpy(&c, p, sizeof c); p += sizeof c;
  Tune t; memcpy(&t, p, sizeof t); p += sizeof t;
  SchedExtra x; memcpy(&x, p, sizeof x); p += sizeof x;
  uint8_t sw[4]; memcpy(sw, p, sizeof sw);
  if (!placeOk(x.lat, x.lon)) { in.clear(); return fail(r, "bad place"); }   // as the set path: a clamped place is a wrong place
  // Nothing above this line writes: a refused backup changes nothing.
  storedInRange(c, t, x, sw);                    // every number in range (schedules.h)
  SchedExtra was = sx;
  sx = x;
  // The backup does not carry the Light trigger's latches: a slot that now holds another Schedule has not run today.
  bool lit = false;
  for (int i = 0; i < SCHEDS; i++)
    if (!lightLatchKept(was.x[i].gid, was.x[i].kind, sx.x[i].gid, sx.x[i].kind)) { memset(&lite.l[i], 0, sizeof lite.l[i]); lit = true; }
  if (lit) liteSave();
  // The backup comes through the hub: end every string, and keep the names as if they were typed in the app (keptName).
  c.tzName[sizeof c.tzName - 1] = 0;             // (the zone was ended and checked above)
  { std::string n(c.name, strnlen(c.name, sizeof c.name)); strlcpy(c.name, keptName(n, sizeof c.name - 1).c_str(), sizeof c.name); }
  for (int i = 0; i < PORTS; i++) { std::string n(c.b[i].name, strnlen(c.b[i].name, sizeof c.b[i].name)); strlcpy(c.b[i].name, keptName(n, sizeof c.b[i].name - 1).c_str(), sizeof c.b[i].name); }
  cfgApply(c); tune = t;                         // a move on a blind whose Marks change is stopped first (motion.h)
  syncMode = sw[0]; parMode = sw[1]; hkSeparate = sw[2]; pwmSaved = sw[3];
  tuneSave(); sxSave(); syncSave(); nvs.putUChar("hksep", hkSeparate); nvs.putUChar("pwm", pwmSaved); nvs.putUChar("angv", 2);
  hand.reset();                                  // Follow and Marks may have changed: no old wand turn is followed (ADR 0004)
  in.clear();
  event("settings restored from a backup");
  return ok(r);
}
// Owner: the hub's Thread network this controller keeps, so the app can give it to a new controller.
esp_err_t hHubNet(httpd_req_t *r) {
  Lock l;
  uint8_t tlv[254];
  size_t n = nvs.getBytes("hubds", tlv, sizeof tlv);
  if (!n) return fail(r, "no Tilt Hub network");
  return sendJson(r, "{\"ok\":1,\"ds\":\"" + hexOf(tlv, n) + "\"}");
}
// Owner: back to how it came. Everything in flash is erased (owners, settings, marks, homes, the hub network); it
// keeps the firmware it runs, and setup puts it on a hub again.
esp_err_t hFactory(httpd_req_t *r) {
  Lock l;
  if (arg(r, "sure") != "yes") return fail(r, "add sure=yes");
  event("factory reset");
  if (hubAddrOk)                                 // tell the hub: gone (with proof, so nobody else can say it)
    hubChip().send(hubAddr, dgEncode(DG_BYE, 0x3030, hubMac(proofText(Proof::CtlBye, bootId, ""))));   // seq "00"
  ok(r);
  hubChip().eraseAndRestart();                   // the answer goes out first: factoryWipe() 1.5 s later
  return ESP_OK;
}
// The factory reset itself: no motor runs unasked (motors off and their drivers asleep first), then flash erased and a
// restart. Never returns. The board's kind is written back: a reset does not change which board this is, and a v3
// board run by v2.2's rules would keep its sensors switched on.
void factoryWipe() {
  for (int i = 0; i < PORTS; i++) { motorRaw(i, 0, 0); sensorPower(i, false); }
  nvs_flash_deinit();
  nvs_flash_erase();
  nvs_flash_init();
  nvs.begin("blinds", false);
  nvs.putUChar("board", (uint8_t)board);
  esp_restart();
}
// Owner: mark which key is the Tilt Hub's (the app does this right after letting the hub in). From then on only
// messages proven with it count as the hub's.
esp_err_t hHubKey(httpd_req_t *r) {
  Lock l;
  uint8_t id[8];
  if (!unhex(arg(r, "cid"), id, 8)) return fail(r, "bad id");
  bool found = false;
  for (int i = 0; i < MAX_KEYS; i++) found = found || (keys[i].used == 1 && !memcmp(keys[i].id, id, 8));
  if (!found) return fail(r, "no such key");
  memcpy(hubKeyId, id, 8);
  hubKeySet = true;
  nvs.putBytes("hubkey", id, 8);
  hubLinkRefresh();
  event("Tilt Hub key marked");
  return ok(r);
}
// Go back to the firmware in the other slot (the one before the last update), without a cable.
esp_err_t hSwapFw(httpd_req_t *r) {
  Lock l;
  const esp_partition_t *other = esp_ota_get_next_update_partition(nullptr);
  esp_app_desc_t d;
  if (!other || esp_ota_get_partition_description(other, &d) != ESP_OK) return fail(r, "no other firmware");
  if (esp_ota_set_boot_partition(other) != ESP_OK) return fail(r, "could not switch");
  event("switching to the other firmware (%s)", d.version);
  restartSoon = true;
  std::string j;
  ap(j, "{\"ok\":1,\"fw\":%s}", jq(d.version).c_str());
  return sendJson(r, j);
}

// Join the saved hub network (OpenThread keeps it; Matter then sees a configured Thread network and runs it). A new
// network is searched for eagerly (hub_search.h).
void hubApply() {
  uint8_t tlv[254];
  size_t n = nvs.getBytes("hubds", tlv, sizeof tlv);
  if (!n) return;
  hubChip().join(tlv, n);
  hubMem.search.restart(millis());
}
// The controller woke for its own reasons (a motor start, a Manual move seen, input power connected): a lost hub is
// looked for at once (hub_search.h). The lock is held.
void hubSearchWake() { hubMem.search.wake(millis()); }
// Where the hub is: the address it last answered from. Until it has answered, every Thread device next to this one
// (link-local all-nodes, ff02::1): the hub is this controller's parent, so it hears that, and answers from its own address.
static sockaddr_in6 hubDest() {
  if (hubAddrOk && hubOk()) return hubAddr;
  // Not proven yet (no hub key here, or just restarted): where the hub's hello came from. A sleepy device's multicast
  // does not reliably reach its parent. Only status and log lines go this way; nothing is trusted from it.
  if (hubHelloOk && hubLinkSeen && millis() - hubLinkSeen < 1200000) return hubHelloAddr;
  return hubChip().everyone();
}
static bool hubTime(const std::string &s) {     // "epoch.mac"
  long &lastT = hubMem.lastT;
  size_t dot = s.find('.');
  if (dot == std::string::npos) return false;
  std::string ts = s.substr(0, dot);
  if (!hubMacOk(proofText(Proof::HubTime, bootId, ts), s.substr(dot + 1))) return false;
  long t = atol(ts.c_str());
  if (t < 1700000000 || t <= lastT) return false;   // never an older one again
  lastT = t;
  long d = t - (long)time(nullptr);
  if (d > 2 || d < -2) { timeval tv = {t, 0}; settimeofday(&tv, nullptr); event("time set by the Tilt Hub"); }
  return true;
}
// ---- a firmware file, through the hub. An owner allowed it (/api/otaopen) and the file carries a valid release
// signature. The new firmware starts on trial. The messages, the two kinds of file and every decision: ota.h
// (OtaReceiver). Here: what it does to this controller (OtaSink).
// A patch is only what changed since the firmware this controller runs (esp_delta_ota): usually a tenth of the size,
// so it comes over Thread in about a minute.
// The six calls that are the controller's own; the flash, the patch and the hash are the chip's (hub_chip.h EspOtaSink).
struct HubOtaSink : OtaSink {
  bool verify(const uint8_t hs[32], const uint8_t sig[64]) override { return fwSignatureOk(hs, sig); }
  // While a file comes in, keep the radio on (like a mains-powered device) so the hub can send at full speed instead of
  // one piece per check-in; back to sleeping once it is done or stalls.
  void radio(bool on) override { hubChip().listenAlways(on); }
  void stopBlinds() override { Lock l; stopAll("stopped"); }
  void fastPoll() override { hubChip().checkInFast(); }   // check in quickly while the file comes in
  void accepted() override { Lock l; statsSave(); restartSoon = true; }
  void log(const std::string &line) override { event("%s", line.c_str()); }
};
static OtaReceiver hubOtaRx(hubChip().otaSink(), FW_VERSION);
bool hubOtaBusy() { return hubOtaRx.busy(millis()); }
// 'B': the proof first (only the hub may start one), then the receiver's own checks.
static OtaReply hubOtaBegin(const std::string &in) {
  size_t dot = in.find('.');
  if (dot == std::string::npos || !hubMacOk(proofText(Proof::HubOta, bootId, in.substr(0, dot)), in.substr(dot + 1)))
    return {"403", "{\"err\":\"not from the Tilt Hub\"}"};
  bool allowed;
  { QuietLock l; allowed = otaWindow.open(uptimeMs()); }   // set by the owner's /api/otaopen
  return hubOtaRx.begin(in.substr(0, dot), (long)time(nullptr), allowed, millis());
}
// One datagram from the Thread network, from the hub task (hub_chip.h; n 0 when nothing came for a second): the
// datagrams to send back to `from`, in order (none for anything that is not the hub's, and for a time answer).
std::vector<std::string> hubHeard(const char *buf, int n, const sockaddr_in6 &from) {
  if (hubOtaStallReq) { hubOtaStallReq = false; hubOtaRx.stopIfStalled(millis()); }   // an update that stalled is stopped here
  // Only what the hub sends. (Anything else, such as this controller's own multicast or an answer, is ignored:
  // answering it could start an endless exchange.) Pairing as the first owner is Bluetooth only, never over Thread.
  if (n < 3 || !hubAsks(buf[0])) return {};
  char t = buf[0];
  std::string in(buf + 3, n - 3), out;
  // The hub, proven (a good proof, or a command sealed with its key): where to send pushes, and "the hub is there".
  auto heard = [&]() {
    if (!hubSeen) event("first proven message from the hub ('%c')", t);
    hubSeen = millis() ? millis() : 1;
    QuietLock l;                                 // the blinds task sends pushes there (hubDest)
    hubAddr = from; hubAddrOk = true;
  };
  // Check in fast for a few seconds: the next message (the app's command after its hello, or more) comes soon. Only
  // for a message that was accepted (anything else on the network must not keep the radio busy), and a hello at
  // most every 20 seconds.
  auto awake = []() { hubChip().checkInFast(); };
  if (t == 's') { if (in.size() > 3 && hubTime(in.substr(3))) heard(); return {}; }
  KeptAnswer &lastJoin = hubMem.lastJoin;
  const char *st = "400";
  if (t == DG_HELLO) {
    uint32_t &lastHello = hubMem.lastHello;
    st = letterDo(t, in, out, VIA_HUB);
    hubLinkSeen = millis() ? millis() : 1;
    { QuietLock l; hubHelloAddr = from; hubHelloOk = true; }
    if (!lastHello || millis() - lastHello > 20000) { lastHello = millis() ? millis() : 1; hubWantsStatus = true; awake(); }
  } else if (t == DG_COMMAND) {
    bool fromHub = false;
    st = letterDo(t, in, out, VIA_HUB, &fromHub);
    if (st[0] == '2') { awake(); hubLinkSeen = millis() ? millis() : 1; if (fromHub) heard(); }
  } else if ((t == DG_ASK || t == DG_RECOVER) && lastJoin.again(std::string(1, t) + in, millis())) { st = lastJoin.st; out = lastJoin.out; }   // its answer was lost
  else if (t == DG_ASK || t == DG_RECOVER) {
    st = letterDo(t, in, out, VIA_HUB);
    if (st[0] == '2') { awake(); lastJoin.keep(std::string(1, t) + in, st, out, millis()); }
  } else if (t == DG_RECOVER_STATE) {
    st = letterDo(t, in, out, VIA_HUB);
    if (out.find("\"on\":1") != std::string::npos) awake();   // a recovery is running: its next poll comes in a second
  }
  else if (t == 'B') { OtaReply r = hubOtaBegin(in); st = r.status; out = r.out; if (st[0] == '2') { heard(); awake(); } }
  else if (t == 'E' && !hubOtaRx.going()) { OtaReply r = hubOtaRx.end(millis()); st = r.status; out = r.out; }   // its answer was lost: the same again
  else {                                         // 'W' or 'E': pieces only from where the proven begin came from
    if (!hubOtaRx.going() || !hubAddrOk || memcmp(&from.sin6_addr, &hubAddr.sin6_addr, 16)) { out = "{\"err\":\"no update going\"}"; st = "409"; }
    else { OtaReply r = t == 'W' ? hubOtaRx.piece(in, millis()) : hubOtaRx.end(millis()); st = r.status; out = r.out; }
  }
  // Most answers are one message; a long one (the log, a backup) goes in pieces ('#' seq, piece, count, part).
  uint16_t seq = (uint16_t)((uint8_t)buf[1] << 8 | (uint8_t)buf[2]);
  std::vector<std::string> reps = dgAnswerDatagrams(t, seq, std::string(st, 3) + out);
  if (reps.empty()) reps = dgAnswerDatagrams(t, seq, "500{\"err\":\"answer too long for the Tilt Hub\"}");
  return reps;
}
// After Matter has started.
void hubBegin() {
  uint32_t b = 0;
  nvs.getBytes("bootn", &b, sizeof b);
  bootN = b + 1;
  nvs.putBytes("bootn", &bootN, sizeof bootN);
  hubApply();
  hubChip().listen();
  hubMem.started = true;
}
bool hubJoined();
// Once a second from webTick (the lock is held).
void hubTick() {
  HubMem &m = hubMem;
  if (!m.started) return;
  uint32_t now = millis();
  int role = hubChip().thread().role;
  if (role != m.lastRole) {
    // While searching, the role goes between off and detached at each try: that is not news.
    bool trying = m.searchStep && role < HUB_ROLE_CHILD && m.lastRole >= 0 && m.lastRole < HUB_ROLE_CHILD;
    static const char *const names[] = {"off", "detached", "joined (child)", "router", "leader"};
    if (!trying) event("Thread: %s", role >= 0 && role <= 4 ? names[role] : "?");
    if (role >= HUB_ROLE_CHILD && m.lastRole < HUB_ROLE_CHILD) m.quietAt = 0;   // joined: the fast pushes again
    m.lastRole = role;
  }
  // Not on the network: search for the hub, less and less often, Thread off in between (hub_search.h). Nothing to
  // search for without a network.
  bool joined = role >= HUB_ROLE_CHILD;
  if (joined || hubJoined()) {
    HubSearch::Ask a = m.search.tick(now, joined);
    if (a != HubSearch::NONE) hubChip().threadOn(a == HubSearch::ON);
    int step = m.search.stepMin();
    if (step != m.searchStep) { if (step) event("Thread: searching every %d min", step); m.searchStep = step; }
  }
  // A controller on a hub is not in a home itself: the hub is. Matter forgets its network when it leaves its last
  // home, so this waits until the hub has answered, then joins the hub's network again right away.
  if (!m.left && hubOk() && homesPaired()) {
    m.left = true;
    hubChip().leaveHomes();
    event("left the home (the Tilt Hub shows these blinds now)");
    m.rejoinAt = now + 3000;
  }
  if (m.rejoinAt && (int32_t)(now - m.rejoinAt) >= 0) { m.rejoinAt = 0; hubApply(); }
  if (hubOtaRx.stalled(now)) hubOtaStallReq = true;   // the hub task stops it
  // Nobody owns it yet (new, or just reset): keep it findable over Bluetooth until it is set up. Matter's window
  // closes after 15 minutes; open it again (the Tilt service advertises with it).
  if (!owned() && !hubOk() && firstPairOpen() && now - m.lastOpen > 60000) { m.lastOpen = now; hubChip().openCommissioning(); }
  // On a hub this controller is never added to a home itself: stop offering it for Matter commissioning (Apple Home
  // would try to add it over Thread and spin). Checked every minute: Matter opens the window again after a start.
  if (hubOk() && now - m.lastClose > 60000) { m.lastClose = now; hubChip().closeCommissioning(); }
  if (role < HUB_ROLE_CHILD) return;
  sockaddr_in6 d = hubDest();
  // The event log, for whoever watches the hub's USB log (a controller on Thread has no other way to show it).
  {
    LogLock ll;
    if (m.logSent > logSeq || logSeq - m.logSent > LOG_N) m.logSent = logSeq > LOG_N ? logSeq - LOG_N : 0;
    for (int k = 0; k < 3 && m.logSent < logSeq; k++, m.logSent++) hubChip().send(d, std::string("L00") + logLines[m.logSent % LOG_N].c_str());
  }
  // The status, when it changed, and every 10 minutes. The battery percent jitters by a point: it only counts as a
  // change once it has moved by 3 (else every reading would wake the hub and cost battery).
  int pct = battPercent(vbatRest);
  if (abs(pct - m.lastPct) < 3) pct = m.lastPct;
  std::string j = hubStatusJson(pct);
  // No answer: again in 5 s for 2 minutes, then less and less often, never less often than with the hub there (the
  // search's steps, hub_search.h). Paced by how long it had been quiet at the last push.
  if (hubOk()) m.quietAt = 0;
  else if (!m.quietAt) m.quietAt = now ? now : 1;
  else if (now - m.quietAt > SEARCH_LAST_STEP_AT + HUB_PUSH_MS) m.quietAt = now - (SEARCH_LAST_STEP_AT + HUB_PUSH_MS);   // the clock may run on for ever
  int32_t quiet = (int32_t)(m.lastAt - m.quietAt);
  uint32_t gap = hubOk() ? HUB_PUSH_MS : searchGapMs(quiet < 0 ? 0 : (uint32_t)quiet, HUB_PUSH_MS);
  if (j == m.last && m.lastAt && now - m.lastAt < gap && !hubWantsStatus) return;
  m.lastPct = pct;
  hubWantsStatus = false;
  ++m.pushN;
  // No hub key yet (setup): no proof, and the hub takes it without.
  std::string dg = dgEncode(DG_PUSH, 0x3030, pushPayload(j, m.pushN, hubMac(proofText(Proof::CtlPush, bootId, j + std::to_string(m.pushN)))));
  int sent = hubChip().send(d, dg);
  if (sent != (int)dg.size() && m.fails++ < 3) event("status to hub not sent (errno %d)", errno);
  m.last = j; m.lastAt = now ? now : 1;
}

// Setup gave it a hub network. (Read whole: NVS refuses a blob read into a buffer smaller than the blob.)
bool hubJoined() { uint8_t t[254]; return nvs.getBytes("hubds", t, sizeof t) > 0; }
// For the developer page: where it is on Thread.
std::string hubThreadJson() {
  HubThread t = hubChip().thread();
  std::string j;
  ap(j, "{\"role\":%d,\"ch\":%d,\"parentRssi\":%d,\"rloc\":%u,\"hub\":%d}", t.role, t.ch, t.rssi, t.rloc, hubOk() ? 1 : 0);
  return j;
}
