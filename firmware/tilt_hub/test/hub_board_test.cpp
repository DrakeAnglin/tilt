// Tests for the Tilt Hub's own code on the host board (firmware/blinds_matter/test/host_esp/host_board.h, with the
// hub's own stand-ins in test/host_esp): main/hub_store.h, main/hub_pair.h, main/cloud.h, main/hub_alerts.h,
// main/hub_matter.h, main/hub_ctrl.h, main/hub_care.h, main/hub_update.h, main/hub_status.h and main/hub_api.h, run on
// the Mac with real mbedtls, the real cJSON (tools/host_cjson.py), a fake iCloud (test/host_esp/esp_tls.h), a fake
// Matter (FakeMatter, behind hub_matter.h's MatterChip), a fake Thread and Bluetooth (FakeThread and FakeBle, behind
// hub_care.h's ThreadChip and BleChip), a fake color light (rgbSet: lights.h is chip-only) and fake controllers on
// the stand-in UDP socket (FakeCtl, test/host_esp/lwip/sockets.h): tools/firmware_tests.sh. The real files run
// unchanged; the include path picks the stand-in SDK headers. Each part includes what it uses, so the test program
// includes them in its own order (store, pair, cloud, alerts, matter, ctrl, care, update, status, api). hub.cpp, the
// start and the task loops, is chip-only: start() below does what its app_main does, as far as the tests need.
//   hub_board_test <link.json>   (firmware/blinds_matter/test/wire/link.json: the sealed-command vector)
// Run from firmware/tilt_hub/test: the update files are read from files/ (made by make_files.sh with a test key).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

static const char *TAG = "hub";
static const char *buildPin = "24681357";       // the setup code the build would carry (hub.cpp: setup_pin.h)
#define HUB_SETUP_PIN buildPin
// The iCloud key the build would carry (main/cloud_key.h): a throwaway P-256 key, as variables a test sets. TILT_RELEASE
// keeps a developer's real main/cloud_key.h out of the test program (main/ is on the include path).
#define TILT_RELEASE 1
static const char *const TEST_KEY_HEX = "bcbb97d0d49c2c8f0e0f1d47ffd68d78b55ad4bd1238d59143be67ba14cd7151";
static const char *const TEST_KEY_PUB =          // its public half (uncompressed point), to check the signatures
    "04c4e14182460a8bd2ba6a81e095e585967bb3b086dad8e3ae2a5bbf500f5b472f3031a80a7fa72f1b21ef8d2bd88c1bf3846ad50af6d01dfcae45cb654c3403c8";
static const char *buildKeyId = "devkey1", *buildKeyIdProd = "prodkey1", *buildKeyHex = TEST_KEY_HEX;
#define CLOUD_KEY_ID buildKeyId
#define CLOUD_KEY_ID_PROD buildKeyIdProd
#define CLOUD_KEY_HEX buildKeyHex
// The key update files are signed with (hub.cpp: fwkey.h, the release key): a test key a test sets, the one of
// files/test-key.pub.hex (testKeyFiles) or the program's own for a large hub file (testKeyOwn).
static uint8_t FW_SIGN_PUB[65];
#include "../main/hub_store.h"
#include "../main/hub_pair.h"
#include "../main/cloud.h"
#include "../main/hub_alerts.h"
#include "../main/hub_matter.h"
#include "../main/hub_ctrl.h"
#include "../main/hub_care.h"
#include "../main/hub_update.h"
#include "../main/hub_status.h"
#include "../main/hub_api.h"
#include <nvs_flash.h>
#include <mbedtls/asn1.h>
#include "../../blinds_matter/test/sim_phone.h"

static int passed = 0, failed = 0;
#define CHECK(cond, what) do { if (cond) passed++; else { failed++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

// hub.cpp's iCloud task loop, which is chip-only (the tests call cloudPass themselves).
static void cloudTask(void *) {}
// lights.h's color light, which is chip-only (the RMT pulse hardware): each color sent, in order (0xRRGGBB).
static std::vector<uint32_t> colors;
static void rgbSet(uint8_t r, uint8_t g, uint8_t b) { colors.push_back((uint32_t)r << 16 | g << 8 | b); }
// What the fake controllers (FakeCtl, below) were asked: each sealed command opened (its place, the command; the
// answer each gives: ctrlAnswer) and each Join request (askStatus and askAnswer: what each answers; the place, the
// type and body).
static int ctrlCalls = 0, ctrlSlot = -1;
static bool ctrlLockFree = true;                 // stateMx and keyMx were free while every request was out
static std::string ctrlGot, ctrlAnswer;
static int askCalls = 0, askSlot = -1, askStatus = 200;
static std::string askGot, askAnswer;


// ---- hub_matter.h's chip side (MatterChip), as a fake: the Window coverings by endpoint and what each shows, the
// homes, the Commissioning window, and the work waiting for the Matter thread (runMatter runs it). Every call that
// needs the Matter thread or its lock and has neither is a board fault, as is taking the lock twice or on that thread.
struct Tile { std::string label, uid; bool reachable = false; int lift = -1, target = -1, op = -1, half = -1, level = -1; int lifts = 0, labels = 0; };
struct FakeMatter : MatterChip {
  std::deque<std::pair<void (*)(intptr_t), intptr_t>> work;
  bool locked = false, onThread = false;
  std::map<uint16_t, Tile> tiles;
  uint16_t nextEp = 2;
  std::vector<uint16_t> dropped;
  bool makeFails = false;
  uint16_t resumeFails = 0;                      // this endpoint cannot come back
  std::vector<MatterHome> hs;
  bool open = false, armed = false, shareOpen = false;   // shareOpen: the open window takes a one-time code only
  int opens = 0, shareOpens = 0, closes = 0, verifiers = 0, providers = 0;
  uint16_t shareDisc = 0;
  uint8_t shareVer[97] = {}, shareSalt[32] = {};
  bool verifierFails = false, shareFails = false, textFails = false;
  std::function<void()> duringVerifier;          // what another task does while a verifier is made (once)
  void need(const char *what) { if (!locked && !onThread) host::fault("MatterChip::%s off the Matter thread and without its lock", what); }
  void onMatter(void (*fn)(intptr_t), intptr_t arg) override { work.push_back({fn, arg}); }
  void lock() override {
    if (onThread) host::fault("the Matter lock taken on the Matter thread: it would wait for ever");
    if (locked) host::fault("the Matter lock taken twice");
    locked = true;
  }
  void unlock() override { if (!locked) host::fault("the Matter lock given back without a take"); locked = false; }
  uint16_t tileMake(uint16_t resumeId, const char *label, const char *uid) override {
    need("tileMake");
    if (makeFails || (resumeId && resumeId == resumeFails)) return 0;
    uint16_t ep = resumeId ? resumeId : nextEp++;
    Tile t;
    t.label = label; t.uid = uid;
    tiles[ep] = t;
    return ep;
  }
  Tile *tile(uint16_t ep, const char *what) {
    need(what);
    auto it = tiles.find(ep);
    if (it == tiles.end()) { host::fault("MatterChip::%s on endpoint %d, which is not there", what, ep); return nullptr; }
    return &it->second;
  }
  void tileDrop(uint16_t ep) override { need("tileDrop"); tiles.erase(ep); dropped.push_back(ep); }
  void tileLabel(uint16_t ep, const char *label) override { if (Tile *t = tile(ep, "tileLabel")) { t->label = label; t->labels++; } }
  void tileReachable(uint16_t ep, bool yes) override { if (Tile *t = tile(ep, "tileReachable")) t->reachable = yes; }
  void tileLift(uint16_t ep, uint16_t lift) override { if (Tile *t = tile(ep, "tileLift")) { t->lift = lift; t->lifts++; } }
  void tileTarget(uint16_t ep, uint16_t lift) override {
    if (Tile *t = tile(ep, "tileTarget")) t->target = lift;
    homeAsked(ep, lift);                         // Matter calls back for every Target set, the hub's own too
  }
  void tileMoving(uint16_t ep, uint8_t opBits) override { if (Tile *t = tile(ep, "tileMoving")) t->op = opBits; }
  void tileBattery(uint16_t ep, uint8_t half, uint8_t level) override { if (Tile *t = tile(ep, "tileBattery")) { t->half = half; t->level = level; } }
  int homeCount() override { need("homeCount"); return (int)hs.size(); }
  std::vector<MatterHome> homes() override { need("homes"); return hs; }
  bool windowOpen() override { need("windowOpen"); return open; }
  bool beingAdded() override { need("beingAdded"); return armed; }
  void openWindow() override {
    need("openWindow");
    if (armed) host::fault("a window opened while a home app is adding the hub");
    if (open) host::fault("a window opened while one is open");
    open = true; shareOpen = false; opens++;
  }
  bool openShareWindow(uint16_t disc, const uint8_t ver[97], const uint8_t salt[32]) override {
    need("openShareWindow");
    if (armed) host::fault("a window opened while a home app is adding the hub");
    if (shareFails) return false;
    open = shareOpen = true; shareOpens++;
    shareDisc = disc;
    memcpy(shareVer, ver, 97);
    memcpy(shareSalt, salt, 32);
    return true;
  }
  void closeWindow() override {
    need("closeWindow");
    if (armed) host::fault("a window closed while a home app is adding the hub");
    open = shareOpen = false; closes++;
  }
  bool verifier(uint32_t iter, const uint8_t salt[32], uint32_t pin, uint8_t out[97]) override {
    verifiers++;
    if (duringVerifier) { std::function<void()> fn = duringVerifier; duringVerifier = nullptr; fn(); }
    if (verifierFails) return false;
    for (int i = 0; i < 97; i++) out[i] = (uint8_t)(salt[i % 32] ^ (pin >> (8 * (i % 4))) ^ iter);
    return true;
  }
  bool codeText(uint32_t pin, uint16_t disc, bool onNetwork, std::string &manual, std::string &qr) override {
    if (textFails) return false;
    char m[16];
    snprintf(m, sizeof m, "%04u%07u", (unsigned)disc, (unsigned)(pin % 10000000));
    manual = m;
    qr = "MT:" + std::to_string(pin) + (onNetwork ? "-N" : "-B");
    return true;
  }
  void useHomeCode() override { providers++; }
};
static FakeMatter fakeMatter;
static MatterChip &matterChip() { return fakeMatter; }
static FakeMatter &fm() { return fakeMatter; }
// The Matter thread: the work waiting for it, in order (and what that work adds).
static void runMatter() {
  while (!fm().work.empty()) {
    auto w = fm().work.front();
    fm().work.pop_front();
    fm().onThread = true;
    w.first(w.second);
    fm().onThread = false;
  }
}
// What Matter does on its own thread (its events), run there.
static void onMatterThread(void (*fn)()) { fm().onThread = true; fn(); fm().onThread = false; }

// ---- hub_care.h's chip sides, as fakes: Thread (what a look sees, and the network's data) and the Bluetooth scan
// (each scan asked for; what it answers). What a scan hears, the test gives bleHeard itself.
struct FakeThread : ThreadChip {
  ThreadLook now;
  int looks = 0;
  std::vector<uint8_t> ds;                       // the active dataset (empty: none)
  ThreadLook look() override { looks++; return now; }
  bool dataset(std::vector<uint8_t> &tlvs) override { if (ds.empty()) return false; tlvs = ds; return true; }
};
struct FakeBle : BleChip {
  int scans = 0, err = 0;
  uint32_t lastDur = 0;
  int scan(uint32_t durMs) override { scans++; lastDur = durMs; return err; }
};
static FakeThread fakeThread;
static FakeBle fakeBle;
static ThreadChip &threadChip() { return fakeThread; }
static BleChip &bleChip() { return fakeBle; }

// ---- the controllers on Thread: one fake per place, at that place's address (addrAt), answering on the stand-in
// socket the way a controller's hub_link.h does: a hello with its boot id, a sealed command opened with the hub's key
// (stale for another boot id), a Join request (the controller's half of the exchange, or a set answer), anything else
// with a set status. What it answers arrives for the UDP task, which takes it while the hub waits.
static sockaddr_in6 addrAt(int n) {              // fd00::ff:fe00:<n>: a Thread address whose short address is n
  sockaddr_in6 a = {};
  a.sin6_family = AF_INET6;
  a.sin6_port = htons(HUB_PORT);
  uint8_t *b = (uint8_t *)&a.sin6_addr;
  b[0] = 0xfd; b[11] = 0xff; b[12] = 0xfe; b[14] = (uint8_t)(n >> 8); b[15] = (uint8_t)n;
  return a;
}
struct FakeCtl {
  bool on = false;                               // there, answering
  sockaddr_in6 at = {};
  std::string id;
  uint8_t key[32] = {}, cid[8] = {}, boot[4] = {};
  int status = 200;                              // its answer to a sealed command (200: ctrlAnswer, sealed) and others
  std::string text;                              // the answer with a status other than 200, and to other requests
  bool realJoin = false;                         // a Join request: the controller's half of the exchange (else askAnswer)
  int quiet = 0;                                 // the next requests it does not answer
  bool elsewhere = false;                        // it answers from another address
  bool otherSeq = false;                         // it answers with another sequence number
  size_t piece = 0;                              // its answers in pieces of this size (0: whole)
  bool badSeal = false;                          // its sealed answer has one byte changed
  std::vector<std::string> got;                  // each request: its type, then its payload (a command: opened)
  std::map<char, std::pair<int, std::string>> answers;   // a set answer (status, text) by request type ('B', 'E')
  // A firmware coming in: 'B' starts it, 'W' pieces as blinds_matter/main/ota.h takes them (the next one in order is
  // kept, any other gets 409 and where it is), 'E' checks it against `want` (empty: anything is good).
  std::string rx, want;
  int pieces = 0;                                // the pieces heard
  int pieceMs = 20;                              // the radio time each piece takes, on the board's clock
  size_t bigLost = 0;                            // pieces bigger than this never arrive (an older controller; 0: all do)
  int loseEvery = 0;                             // every n-th piece is lost on the way (0: none)
  long deafAfter = -1;                           // once it has this many bytes it answers no piece (-1: it always does)
  long dropAt = -1;                              // once it has this many bytes it drops the update (an answer with no offset)
  bool stuck = false;                            // it keeps no piece and answers 500 at where it is (its flash fails)
  std::string deafTo;                            // the request types it never answers
};
static FakeCtl fakes[MAX_CTRL];
static int fakeAt(const sockaddr_in6 &a) { for (int i = 0; i < MAX_CTRL; i++) if (fakes[i].on && sameAddr(fakes[i].at, a)) return i; return -1; }
static std::string helloOf(const FakeCtl &f) { return "{\"id\":\"" + f.id + "\",\"name\":\"Den\",\"boot\":\"" + hexOf(f.boot, 4) + "\",\"proto\":1}"; }
static void fakeHears(const hubhost::Dgram &d) {
  int i = fakeAt(d.peer);
  Datagram g;
  if (i < 0 || !dgParse(d.bytes.data(), d.bytes.size(), g)) return;
  FakeCtl &f = fakes[i];
  ctrlLockFree = ctrlLockFree && !host::held(stateMx) && !host::held(keyMx);
  std::string body;
  if (g.type == DG_HELLO) {
    f.got.push_back("H");
    body = dgAnswer(200, helloOf(f));
  } else if (g.type == DG_COMMAND) {
    Frame fr;
    std::string cmd;
    FrameErr e = frameOpen(g.payload, [&](const Frame &x, uint8_t k[32]) {
      if (memcmp(x.cid, f.cid, 8)) return FrameErr::NotPaired;
      if (memcmp(x.nonce, f.boot, 4)) return FrameErr::Stale;
      memcpy(k, f.key, 32);
      return FrameErr::Ok;
    }, fr, cmd);
    f.got.push_back("X" + cmd);
    if (e == FrameErr::Stale) body = dgAnswer(409, "{\"err\":\"stale\"}");
    else if (e != FrameErr::Ok) body = dgAnswer(401, "{\"err\":\"not paired\"}");
    else {
      ctrlCalls++; ctrlSlot = i; ctrlGot = cmd;
      if (f.status != 200) body = dgAnswer(f.status, f.text);
      else {
        uint8_t rnd[12] = {7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7};
        std::string r = replySeal(f.key, f.cid, fr.nonce, rnd, ctrlAnswer);
        if (f.badSeal) r[r.size() - 1] ^= 1;
        body = dgAnswer(200, r);
      }
    }
  } else if (g.type == DG_ASK) {
    f.got.push_back("A" + g.payload);
    askCalls++; askSlot = i; askGot = "A" + g.payload;
    uint8_t cpub[65], noTopic[16] = {};
    PairKeys pk;
    std::string pub = jsonStr(g.payload, "pub");
    if (!f.realJoin) body = dgAnswer(askStatus, askAnswer);
    else if (pairPub(pub, cpub) && pairExchange(cpub, "", rng, pk)) { memcpy(f.key, pk.key, 32); body = dgAnswer(200, pairAnswer(pk, f.cid, false, true, noTopic, nullptr)); }
    else body = dgAnswer(400, "{\"err\":\"bad key\"}");
  } else if (g.type == 'W') {
    f.pieces++;
    host::advanceMs(f.pieceMs);
    if (g.payload.size() < 4 || (f.bigLost && g.payload.size() - 4 > f.bigLost) || (f.loseEvery && f.pieces % f.loseEvery == 0)) return;
    if (f.deafAfter >= 0 && (long)f.rx.size() >= f.deafAfter) return;
    const uint8_t *o = (const uint8_t *)g.payload.data();
    uint32_t off = (uint32_t)o[0] << 24 | o[1] << 16 | o[2] << 8 | o[3];
    std::string at;
    if (f.dropAt >= 0 && (long)f.rx.size() >= f.dropAt) at = "404";
    else if (f.stuck) at = "500" + std::to_string(f.rx.size());
    else if (off != f.rx.size()) at = "409" + std::to_string(f.rx.size());
    else { f.rx += g.payload.substr(4); at = "200" + std::to_string(f.rx.size()); }
    hubhost::arrive(f.at, dgEncode('w', g.seq, at));
    return;
  } else {
    f.got.push_back(std::string(1, g.type) + g.payload);
    if (f.deafTo.find(g.type) != std::string::npos) return;
    if (g.type == 'B') f.rx.clear();
    auto set = f.answers.find(g.type);
    if (set != f.answers.end()) body = dgAnswer(set->second.first, set->second.second);
    else if (g.type == 'E' && !f.want.empty() && f.rx != f.want) body = dgAnswer(500, "{\"err\":\"the image did not check out\"}");
    else body = dgAnswer(f.status, g.type == 'E' && f.status == 200 ? "{\"ok\":1}" : f.text);
  }
  if (f.quiet > 0) { f.quiet--; return; }
  sockaddr_in6 from = f.elsewhere ? addrAt(0x99) : f.at;
  uint16_t seq = f.otherSeq ? (uint16_t)(g.seq + 1) : g.seq;
  for (const std::string &m : dgAnswerDatagrams(g.type, seq, body, f.piece ? f.piece : LINK_PIECE)) hubhost::arrive(from, m);
}
// The UDP task: everything that has arrived, taken in order (hub.cpp udpTask runs udpPass for ever).
static void udpRuns() { while (!hubhost::hubBoard().inbox.empty()) udpPass(); }
static void fakesBack() {
  for (auto &f : fakes) f = FakeCtl();
  hubhost::onSend(fakeHears);
  host::duringWait(udpRuns);
}
// Controller c on the link: its fake answers at addrAt(c + 1), the hub knows its address and has its key there (let
// in), and the fake knows that key.
static FakeCtl &onLink(int c, const char *id) {
  Ctrl &k = ctrls[c];
  FakeCtl &f = fakes[c];
  f = FakeCtl();
  f.on = true;
  f.at = addrAt(c + 1);
  f.id = id;
  for (int i = 0; i < 32; i++) f.key[i] = (uint8_t)(0x40 + c * 32 + i);
  for (int i = 0; i < 8; i++) f.cid[i] = (uint8_t)(0xc0 + c * 8 + i);
  f.boot[0] = 0xb0; f.boot[3] = (uint8_t)c;
  k.used = true;
  strlcpy(k.s.id, id, sizeof k.s.id);
  k.s.keyState = KEY_IN;
  memcpy(k.s.key, f.key, 32);
  memcpy(k.s.cid, f.cid, 8);
  k.addr = f.at;
  k.addrOk = true;
  return f;
}

// The controllers on Bonjour through the hub (announce): their places, in order.
static std::string viaHub(const char *id) { std::string n = id; for (auto &ch : n) ch = toupper(ch); return n + " via Tilt Hub._tilt._tcp"; }
static std::vector<int> announcedOnes() {
  std::vector<int> v;
  for (int c = 0; c < MAX_CTRL; c++) if (ctrls[c].used && hubhost::service(viaHub(ctrls[c].s.id))) v.push_back(c);
  return v;
}

// A restart puts every global of the hub's parts back to its start value, as the chip does; flash stays.
static void hubStartValues() {
  for (auto &c : ctrls) c = Ctrl();
  memset(proofs, 0, sizeof proofs);
  otaAcks = nullptr;
  hubTrial = false;
  homeWindow = Deadline();
  otaFor = -1;
  homeManual.clear(); homeQr.clear(); shareManual.clear(); shareQr.clear();
  shareWindow = Deadline();
  inHome = false;
  stateMx = nullptr;
  nv = 0;
  people = HubPeople();
  memset(hboot, 0, sizeof hboot);
  memset(htopic, 0, sizeof htopic);
  keyMx = nullptr;
  memset(setupPin, 0, sizeof setupPin);
  hubIdKept.clear();
  memset(alertq, 0, sizeof alertq);
  alertN = 0;
  alertMx = nullptr;
  cloudTaskH = nullptr;
  memset(ckKeyId, 0, sizeof ckKeyId);
  memset(ckKey, 0, sizeof ckKey);
  ckKeyOk = false;
  ckLastStatus = 0;
  ckLastErr[0] = 0;
  ckLastOkAt = 0;
  ckMemBefore = 0; ckMemLow = 0; ckMemWorst = SIZE_MAX;
  cloudRun = CloudRun{};
  memset(memos, 0, sizeof memos);
  stage = nullptr; stageSize = 0; stageDelta = false;
  pieceBytes = 480; piecesInFlight = 6;
  hubUpdate.close();
  otaSeen = OtaSeen();
  careSeen = CareSeen();
  memset(newOnes, 0, sizeof newOnes);
  newMx = nullptr;
  fakeThread = FakeThread();
  fakeBle = FakeBle();
  ctrlCalls = 0; ctrlSlot = -1; ctrlLockFree = true; ctrlGot.clear(); ctrlAnswer.clear();
  askCalls = 0; askSlot = -1; askStatus = 200; askGot.clear(); askAnswer.clear();
  sock = -1;
  for (auto &p : pend) p = Pending{};
  pendMx = nullptr;
  nextSeq = 1;
  udpTold = UdpTold{};
  for (auto &l : links) l.reset();
  fakesBack();
  matterUp = false;
  selfUpd = false;
  moves = nullptr;
  homeCode = HomeCode();
  fakeMatter = FakeMatter();
  hubhost::setIp("10.0.0.5");
  colors.clear();
  lightTest.close();
  resetHeld = 0;
  windowSeen = addingSeen = false;
  statusSeen = StatusSeen();
  bootHeld = 0;
}
// A start of the hub as app_main does it, as far as these parts go: the UDP socket is open (hub.cpp), and the UDP task
// takes what has arrived whenever another task waits (udpTask, on the stand-in board).
static void start() {
  host::restart();
  nvs_flash_init();
  nvs_open("hub", NVS_READWRITE, &nv);
  hubId();
  stateMx = xSemaphoreCreateMutex();
  newMx = xSemaphoreCreateMutex();
  keysBegin();
  otaAcks = xQueueCreate(16, sizeof(OtaAck));
  stage = esp_ota_get_next_update_partition(nullptr);
  esp_ota_img_states_t st;
  hubTrial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  pendMx = xSemaphoreCreateMutex();
  for (auto &p : pend) p.sem = xSemaphoreCreateBinary();
  for (auto &k : ctrls) k.mx = xSemaphoreCreateMutex();
  loadCtrls();
  sock = 3;
}
static void firstStart() { host::wipeFlash(); start(); }

static std::vector<uint8_t> bytesOf(const std::string &hex) {
  std::vector<uint8_t> b(hex.size() / 2);
  unhex(hex, b.data(), b.size());
  return b;
}
static std::string strOf(const std::string &hex) { std::vector<uint8_t> b = bytesOf(hex); return std::string(b.begin(), b.end()); }
static std::string field(const std::string &json, const char *key) { return jsonStr(json, key); }
static int numField(const std::string &json, const char *key) {
  cJSON *o = cJSON_Parse(json.c_str());
  cJSON *v = o ? cJSON_GetObjectItem(o, key) : nullptr;
  int n = cJSON_IsNumber(v) ? v->valueint : -1;
  if (o) cJSON_Delete(o);
  return n;
}

// ---- a phone: the test phone both firmwares' tests share (blinds_matter/test/sim_phone.h)

// pairDo and secDo, each followed by the check that keyMx is free again (a held keyMx would hang the hub's next call).
static int pair(const std::string &b, std::string &out, bool ask, const char *what) {
  int st = pairDo(b, out, ask);
  CHECK(!host::held(keyMx), what);
  return st;
}
static int sec(const std::string &b, std::string &resp, const char *what) {
  int st = secDo(b, resp);
  CHECK(!host::held(keyMx), what);
  return st;
}
// A first phone that pairs with the setup code it typed and sends its first command: the status of that command.
static int claim(SimPhone &p, const std::string &typed, std::string &resp) {
  std::string out;
  if (pair(p.body(), out, false, "pairDo (first phone): the lock is free") != 200 || !p.finish(out, typed)) return -1;
  return sec(p.seal("/api/info", hboot), resp, "secDo (first command): the lock is free");
}
static int slotOf(const SimPhone &p) { return people.find(p.cid); }

// ---- storage (hub_store.h)
static void testEmptyFlash() {
  firstStart();
  bool none = true, zero = true;
  for (auto &c : ctrls) none = none && !c.used;
  for (auto &p : proofs) zero = zero && !p.on && !p.bn;
  CHECK(none, "empty flash: no controller in use");
  CHECK(zero, "empty flash: every proof record is zero");
}

static Saved savedOf(const char *id, uint8_t ks, uint8_t fill, uint16_t ep0, uint8_t sep) {
  Saved s = {};
  strlcpy(s.id, id, sizeof s.id);
  s.keyState = ks;
  memset(s.cid, fill, sizeof s.cid);
  memset(s.key, fill + 1, sizeof s.key);
  for (int p = 0; p < PORTS; p++) s.ep[p] = ep0 ? ep0 + p : 0;
  s.sep = sep;
  return s;
}
static void testControllersKept() {
  firstStart();
  ctrls[0].used = true; ctrls[0].s = savedOf("a0b1c2d3e4f5", KEY_IN, 0x11, 3, 1);
  ctrls[2].used = true; ctrls[2].s = savedOf("0011223344ff", KEY_ASKED, 0x22, 7, 0);
  strlcpy(ctrls[0].name, "Den", sizeof ctrls[0].name);
  saveCtrls();
  start();
  Saved a = savedOf("a0b1c2d3e4f5", KEY_IN, 0x11, 3, 1), b = savedOf("0011223344ff", KEY_ASKED, 0x22, 7, 0);
  CHECK(ctrls[0].used && !memcmp(&ctrls[0].s, &a, sizeof a), "two controllers saved: the first is back in its place");
  CHECK(ctrls[2].used && !memcmp(&ctrls[2].s, &b, sizeof b), "two controllers saved: the second is back in its place");
  CHECK(!ctrls[1].used && !ctrls[3].used, "two controllers saved: the other places stay free");
  CHECK(!strcmp(ctrls[0].name, "Blinds") && !strcmp(ctrls[2].name, "Blinds"), "after a restart: named Blinds until heard");
}

static void testFirstLayout() {
  SavedV1 v1[MAX_CTRL] = {};
  strlcpy(v1[1].id, "a0b1c2d3e4f5", sizeof v1[1].id);
  v1[1].keyState = KEY_IN;
  memset(v1[1].cid, 0x33, 8);
  memset(v1[1].key, 0x44, 32);
  for (int p = 0; p < PORTS; p++) v1[1].ep[p] = 10 + p;
  host::wipeFlash();
  host::putFlashBlob("hub", "ctrls", v1, sizeof v1);
  start();
  bool eps = true;
  for (int p = 0; p < PORTS; p++) eps = eps && ctrls[1].s.ep[p] == 10 + p;
  CHECK(ctrls[1].used && !strcmp(ctrls[1].s.id, "a0b1c2d3e4f5") && ctrls[1].s.keyState == KEY_IN, "first layout: the controller is kept");
  CHECK(ctrls[1].s.cid[0] == 0x33 && ctrls[1].s.key[31] == 0x44, "first layout: the hub's key is kept");
  CHECK(eps, "first layout: the Window covering endpoints are kept");
  CHECK(ctrls[1].s.sep == 1, "first layout: one per blind is on");
  CHECK(!ctrls[0].used, "first layout: an empty place stays free");
}

static void testControllersOfAnotherSize() {
  Saved all[MAX_CTRL] = {};
  all[0] = savedOf("a0b1c2d3e4f5", KEY_IN, 0x11, 3, 1);
  std::string bigger((const char *)all, sizeof all);
  bigger += "more";
  host::wipeFlash();
  host::putFlashBlob("hub", "ctrls", bigger.data(), bigger.size());
  start();
  CHECK(!ctrls[0].used, "a ctrls record larger than either layout: no controller in use");
  host::wipeFlash();
  host::putFlashBlob("hub", "ctrls", all, sizeof all - 1);
  start();
  CHECK(!ctrls[0].used, "a ctrls record smaller than this layout: no controller in use");
}

static void testProofs() {
  PushProof other[MAX_CTRL];
  memset(other, 0x5a, sizeof other);
  host::wipeFlash();
  host::putFlashBlob("hub", "proof", other, sizeof other - 1);
  start();
  bool zero = true;
  for (auto &p : proofs) zero = zero && !p.on && !p.bn;
  CHECK(zero, "a proof record of another size: zeros");
  proofs[1] = {1, 42};
  proofs[3] = {1, 7};
  proofsSave();
  start();
  CHECK(proofs[1].on == 1 && proofs[1].bn == 42 && proofs[3].on == 1 && proofs[3].bn == 7, "proofs saved: back after a restart");
  CHECK(!proofs[0].on && !proofs[2].on, "proofs saved: the others stay zero");
}

static void testFindCtrl() {
  firstStart();
  ctrls[0].used = true; strlcpy(ctrls[0].s.id, "a0b1c2d3e4f5", 13);
  ctrls[2].used = true; strlcpy(ctrls[2].s.id, "0011223344ff", 13);
  ctrls[1].used = false; strlcpy(ctrls[1].s.id, "deadbeef0000", 13);
  CHECK(findCtrl("0011223344ff") == 2 && findCtrl("a0b1c2d3e4f5") == 0, "findCtrl: the place of a known id");
  CHECK(findCtrl("ffffffffffff") == -1, "findCtrl: -1 for an unknown id");
  CHECK(findCtrl("deadbeef0000") == -1, "findCtrl: -1 for an id left in a place no longer in use");
}

static void testHelpers() {
  CHECK(constrain_u(5, 0, 10) == 5 && constrain_u(0, 0, 10) == 0 && constrain_u(10, 0, 10) == 10, "constrain_u: in range and at its ends");
  CHECK(constrain_u(-3, 0, 10) == 0 && constrain_u(12, 0, 10) == 10, "constrain_u: under and over its ends");
  start();
  CHECK(ms() == 0, "ms: 0 at a start");
  host::advanceMs(1234);
  CHECK(ms() == 1234, "ms: follows the board's clock");
  host::advanceUs(999);
  CHECK(ms() == 1234, "ms: whole milliseconds");
}

// ---- the hub's people from flash (hub_pair.h)
static void testPeopleFromFlash() {
  std::vector<uint8_t> rnd;
  for (int i = 0; i < 20; i++) rnd.push_back((uint8_t)(0xa0 + i));
  host::wipeFlash();
  // start() restarts the board, which clears queued bytes: do its steps here with the bytes queued after the restart.
  host::restart();
  host::queueRandom(rnd);
  nvs_open("hub", NVS_READWRITE, &nv);
  hubId();
  stateMx = xSemaphoreCreateMutex();
  keysBegin();
  bool none = true;
  for (auto &k : people.keys) none = none && !k.used;
  CHECK(none, "empty flash: no people");
  CHECK(!memcmp(htopic, rnd.data(), 16), "empty flash: a new random alert topic");
  CHECK(host::flashBlob("hub", "htopic") == std::vector<uint8_t>(rnd.begin(), rnd.begin() + 16), "empty flash: the alert topic is saved");
  CHECK(!memcmp(hboot, rnd.data() + 16, 4), "empty flash: the boot id comes from the board's random bytes");
  uint8_t topic[16], boot[4];
  memcpy(topic, htopic, 16);
  memcpy(boot, hboot, 4);
  start();
  CHECK(!memcmp(htopic, topic, 16), "a second start: the same alert topic");
  CHECK(memcmp(hboot, boot, 4) != 0, "a second start: a new boot id");

  HubKey keys[HUB_KEYS] = {};
  keys[0].used = HK_IN; keys[0].role = 1;
  host::putFlashBlob("hub", "hkeys", keys, sizeof keys - 1);
  start();
  CHECK(!people.keys[0].used, "saved people of another size: no people");
}

// The people commands' real way to the controllers (hub_pair.h HubReach): which controllers are ready, the Join
// request and the hub's commands to the right one, and the locks: keyMx only around the people, never while asking.
static void testHubReach() {
  firstStart();
  const char *A = "aaaaaaaaaaaa", *B = "bbbbbbbbbbbb";
  onLink(0, A);
  ctrls[0].seen = ms();
  onLink(1, B);
  ctrls[1].s.keyState = KEY_NONE;
  HubReach r;
  CHECK(r.reach(A) == CR_IN && r.reach(B) == CR_NOT_IN && r.reach("cccccccccccc") == CR_UNKNOWN, "ready, the hub not let in, not on this hub");
  host::advanceMs(31000);
  CHECK(r.reach(A) == CR_QUIET && !host::held(stateMx), "not heard from in 30 s: quiet; stateMx given back");
  std::string ans;
  askAnswer = "{\"cid\":\"x\"}"; askStatus = 200;
  CHECK(r.ask(A, "{\"pub\":\"P\"}", ans) == 200 && askSlot == 0 && askGot == "A{\"pub\":\"P\"}" && ans == askAnswer, "a Join request to that controller");
  fakes[0].quiet = 2;
  uint32_t t0 = ms();
  CHECK(r.ask(A, "{}", ans) == 0 && ms() - t0 == 8000, "no answer: tried twice, 4 s each");
  int asks = askCalls;
  CHECK(r.ask("cccccccccccc", "{}", ans) == 0 && askCalls == asks, "an unknown controller: no answer, nothing sent");
  ctrlAnswer = "{\"ok\":1}";
  ctrls[1].s.keyState = KEY_IN;
  CHECK(r.command(B, "/api/s") == ctrlAnswer && ctrlSlot == 1 && ctrlGot == "/api/s", "a command with the hub's key, to that controller");
  CHECK(r.command("cccccccccccc", "/api/s").empty(), "an unknown controller: no answer");
  r.lock();
  CHECK(host::held(keyMx), "lock: keyMx");
  r.unlock();
  CHECK(!host::held(keyMx), "unlock: given back");
  r.told("let into the hub", "Ann");
  r.told("people reset", "");
  // The care task's retry for one controller: its job sent with the hub's key, and settled.
  int o = 0;
  people.keys[o].used = HK_IN; people.keys[o].role = 1; people.keys[o].id[0] = 1;
  uint8_t cid[8] = {0x42};
  people.grantAdd(people.keys[o].id, A, cid, 0, GP_REVOKE);
  ctrls[0].seen = ms();
  ctrlLockFree = true;
  peopleJobs(0);
  CHECK(ctrlGot == "/api/revoke?cid=4200000000000000" && people.jobs().empty() && ctrlLockFree && !host::held(keyMx), "the job sent and done, no lock held while asking");
}

// Hub access and grants live in their own blob ("hacc"): a hub updated from 0.3.20 has "hkeys" only and keeps every
// phone, each with every room and no grants.
static void testAccessFromFlash() {
  host::wipeFlash();
  HubKey keys[HUB_KEYS] = {};
  keys[0].used = HK_IN; keys[0].role = 1; keys[0].id[0] = 1;
  keys[1].used = HK_IN; keys[1].role = 0; keys[1].id[0] = 2;
  host::putFlashBlob("hub", "hkeys", keys, sizeof keys);
  start();
  CHECK(people.keys[0].used == HK_IN && people.keys[1].used == HK_IN, "hkeys and no hacc: every phone kept");
  CHECK(people.mayUse(1, "aaaaaaaaaaaa") && people.roomsJson(1) == ",\"all\":1" && people.jobs().empty(), "each with every room, no grants");
  Rooms r = roomsOf("ids=aaaaaaaaaaaa");
  people.setRooms(1, r);
  uint8_t cid[8] = {9};
  people.grantAdd(people.keys[1].id, "aaaaaaaaaaaa", cid, 0, GP_NONE);   // saved
  CHECK(host::flashBlob("hub", "hkeys").size() == sizeof people.keys && host::flashBlob("hub", "hacc").size() == sizeof people.access,
        "saved: hkeys its old size, hacc beside it");
  start();
  CHECK(!people.mayUse(1, "bbbbbbbbbbbb") && people.mayUse(1, "aaaaaaaaaaaa") && people.grantOf(people.keys[1].id, "aaaaaaaaaaaa") >= 0,
        "after a restart: its rooms and its grant");
  host::putFlashBlob("hub", "hacc", &people.access, sizeof people.access - 1);
  start();
  CHECK(people.mayUse(1, "bbbbbbbbbbbb") && people.grantOf(people.keys[1].id, "aaaaaaaaaaaa") < 0 && people.keys[1].used == HK_IN,
        "hacc of another size: every room, no grants, the phones kept");
}

static void testSetupCode() {
  host::wipeFlash();
  host::putFlashStr("hub", "pin", "11112222");
  start();
  CHECK(!strcmp(setupPin, "11112222"), "setup code: the one in flash wins over the build's");
  host::wipeFlash();
  start();
  CHECK(!strcmp(setupPin, "24681357"), "setup code: none in flash, the build's");
  CHECK(host::flashStr("hub", "pin") == "24681357", "setup code: the build's is copied to flash");
  buildPin = "";
  host::wipeFlash();
  start();
  CHECK(setupPin[0] == 0 && !host::flashHas("hub", "pin"), "setup code: neither, it stays empty");
  CHECK(host::lastLog().rfind("E hub: no setup code", 0) == 0, "setup code: neither, an error is logged");
  buildPin = "24681357";
}

static void testHubId() {
  host::wipeFlash();
  host::restart();
  const uint8_t mac[6] = {0x40, 0x4c, 0xca, 0x01, 0x02, 0xab};
  host::setMac(mac);
  nvs_open("hub", NVS_READWRITE, &nv);
  CHECK(hubId() == "hub404cca0102ab", "the hub's id: hub and the MAC in hex the first time");
  CHECK(host::flashStr("hub", "hubid") == "hub404cca0102ab", "the hub's id: saved");
  host::restart();                               // another chip (the MAC is put back to the board's default)
  nvs_open("hub", NVS_READWRITE, &nv);
  CHECK(hubId() == "hub404cca0102ab", "the hub's id: the same after a restart on a board with another MAC");
}

static void testHubOwned() {
  firstStart();
  CHECK(!hubOwned(), "hubOwned: false on a new hub");
  SimPhone p;
  std::string resp;
  CHECK(claim(p, "24681357", resp) == 200, "a first phone with the right setup code: in");
  CHECK(hubOwned(), "hubOwned: true once an Owner is in");
  CHECK(host::takeFaults() == 0, "no board fault so far");
  xSemaphoreTake(keyMx, portMAX_DELAY);
  hubOwned();
  CHECK(host::takeFaults() == 1, "hubOwned with keyMx held: a board fault (the lock is not recursive)");
}

static void testCleanName() {
  char out[32];
  cleanName(out, sizeof out, std::string("a\"b\\c\x01" "d\te\xc3\xa9", 11));
  CHECK(!strcmp(out, "abcde\xc3\xa9"), "cleanName: no quotes, backslashes or control characters; UTF-8 kept");
  char small[8];
  memset(small, 'X', sizeof small);
  cleanName(small, 5, "abcdefgh");
  CHECK(!strcmp(small, "abcd") && small[5] == 'X' && small[6] == 'X' && small[7] == 'X', "cleanName: never writes past the buffer");
  cleanName(small, 1, "abc");
  CHECK(small[0] == 0, "cleanName: a buffer of one byte gets an empty name");
}

static void testJsonStr() {
  CHECK(jsonStr("{\"a\":\"x y\",\"n\":5}", "a") == "x y", "jsonStr: the value of a key");
  CHECK(jsonStr("{\"a\":\"x\"}", "b") == "", "jsonStr: a missing key");
  CHECK(jsonStr("{\"n\":5,\"o\":{\"a\":\"x\"}}", "n") == "", "jsonStr: a value that is not a string");
  CHECK(jsonStr("not json", "a") == "" && jsonStr("", "a") == "", "jsonStr: text that is not JSON");
}

// ---- Pairing (pairDo)
static void testBadKey() {
  firstStart();
  std::string out;
  CHECK(pair("{\"pub\":\"bm90IGEga2V5\"}", out, false, "pairDo (bad key): the lock is free") == 400 && field(out, "err") == "bad key",
        "a first phone with a bad public key: 400 bad key");
  CHECK(pair("{}", out, false, "pairDo (no key): the lock is free") == 400, "a first phone with no public key: 400");
  bool free = true;
  for (auto &k : people.keys) free = free && !k.used;
  CHECK(free, "a bad public key: no place taken");
  // 65 bytes that are not a point on the curve: the key exchange fails
  uint8_t bad[65], b64[100];
  memset(bad, 0x04, sizeof bad);
  size_t n = 0;
  mbedtls_base64_encode(b64, sizeof b64, &n, bad, 65);
  CHECK(pair("{\"pub\":\"" + std::string((char *)b64, n) + "\"}", out, false, "pairDo (not on the curve): the lock is free") == 400 &&
        field(out, "err") == "key exchange failed", "a public key not on the curve: 400 key exchange failed");
}

static void testFirstPhone() {
  firstStart();
  SimPhone p;
  std::string out;
  CHECK(pair(p.body(), out, false, "pairDo (first phone): the lock is free") == 200, "a first phone with a good key: 200");
  uint8_t dpub[65];
  CHECK(pairPub(field(out, "pub"), dpub), "the answer: the hub's public key");
  CHECK(field(out, "cid").size() == 16 && numField(out, "owner") == 1 && numField(out, "wait") == 0, "the answer: the phone's id, owner");
  CHECK(field(out, "topic") == hexOf(htopic, 16), "the answer: the hub's alert topic");
  CHECK(p.finish(out, "24681357"), "the phone works out its key with the setup code");
  CHECK(field(out, "check") == p.check, "the check is the same on both sides");
  int slot = slotOf(p);
  CHECK(slot >= 0 && people.keys[slot].used == HK_CLAIM && people.keys[slot].role == 1, "the place is held as a claim");
  CHECK(!strcmp(people.keys[slot].name, "Ann's iPhone"), "the phone's name as typed");
  CHECK(!hubOwned(), "no Owner until its first command opens");
  std::string frame = p.seal("/api/info", hboot), resp;
  CHECK(sec(frame, resp, "secDo (first command): the lock is free") == 200, "its first sealed command opens: 200");
  std::string info = p.open(frame, resp);
  CHECK(field(info, "hub") == "tilt" && field(info, "topic") == hexOf(htopic, 16), "hubCommand gets /api/info from an Owner's place (it has the alert topic); the answer is sealed with the phone's key");
  CHECK(people.keys[slot].used == HK_IN && hubOwned(), "it is the Owner");
  CHECK(host::lastLog() == "I hub: Ann's iPhone connected (owner)", "the log says so");
  CHECK(host::flashBlob("hub", "hkeys").size() == sizeof people.keys, "the people are saved");
}

static void testWrongSetupCode() {
  firstStart();
  std::string resp;
  for (int i = 1; i <= 5; i++) {
    SimPhone p;
    int st = claim(p, "00000000", resp);
    char what[80];
    snprintf(what, sizeof what, "wrong setup code %d: its first command is refused with 401", i);
    CHECK(st == 401 && field(resp, "err") == "wrong setup code", what);
    CHECK(slotOf(p) < 0 && hubhost::hubBoard().apAsks == 0, "a wrong setup code: the place is gone, no command");
  }
  CHECK(host::lastLog() == "W hub: five wrong setup codes: connecting closed for 5 minutes", "the fifth: the log says connecting is closed");
  SimPhone p;
  std::string out;
  CHECK(pair(p.body(), out, false, "pairDo (closed): the lock is free") == 429, "the sixth /hub/x/pair: 429");
  host::advanceMs(299000);
  CHECK(pair(p.body(), out, false, "pairDo (still closed): the lock is free") == 429, "under 5 minutes later: still 429");
  host::advanceMs(2000);
  CHECK(claim(p, "24681357", resp) == 200 && hubOwned(), "after 5 minutes on the board's clock: taken again");
}

static void testClaimBusy() {
  firstStart();
  SimPhone a, b;
  std::string out;
  CHECK(pair(a.body(), out, false, "pairDo (claim): the lock is free") == 200, "a first phone holds a claim");
  host::advanceMs(59000);
  CHECK(pair(b.body(), out, false, "pairDo (busy): the lock is free") == 409, "a second first-phone while the claim is under a minute old: 409");
  host::advanceMs(1000);
  CHECK(pair(b.body(), out, false, "pairDo (after a minute): the lock is free") == 200, "after a minute: taken");
  CHECK(b.finish(out, "24681357"), "the second phone works out its key");
  std::string resp;
  CHECK(sec(b.seal("/api/info", hboot), resp, "secDo (second phone): the lock is free") == 200 && hubOwned(), "the second phone is the Owner");
  bool aGone = true;
  for (auto &k : people.keys) aGone = aGone && !(k.used == HK_CLAIM);
  CHECK(aGone, "the old claim is gone");
}

static void testPairOrAskRefused() {
  firstStart();
  SimPhone o, x;
  std::string out, resp;
  CHECK(pair(x.body(), out, true, "pairDo (ask, no Owner): the lock is free") == 403, "/hub/x/ask on a hub with no Owner: 403");
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  CHECK(pair(x.body(), out, false, "pairDo (pair, Owner): the lock is free") == 403, "/hub/x/pair on a hub with an Owner: 403");
}

static void testJoinRequest() {
  firstStart();
  SimPhone o, a, b, c;
  std::string out, resp;
  host::advanceMs(5000);                         // the hub has been up a while
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  CHECK(pair(a.body("Bo\"b \xf0\x9f\x93\xb1"), out, true, "pairDo (ask): the lock is free") == 200, "a Join request: 200");
  CHECK(numField(out, "owner") == 0 && numField(out, "wait") == 1, "the answer: not an owner, it waits");
  CHECK(a.finish(out, ""), "the joining phone works out its key (no setup code)");
  int slot = slotOf(a);
  CHECK(slot >= 0 && people.keys[slot].used == HK_ASKED, "a place that waits");
  CHECK(field(out, "code").size() == 4 && field(out, "code") == askCode(a.key), "the 4-digit code is askCode of the new key");
  CHECK(!strcmp(people.keys[slot].name, "Bo\"b \xf0\x9f\x93\xb1"), "a name with a quote and an emoji: kept as typed");
  CHECK(host::lastLog() == "I hub: Bo\"b \xf0\x9f\x93\xb1 asked to join the hub", "the log names it");
  host::advanceMs(9000);
  CHECK(pair(b.body(nullptr), out, true, "pairDo (ask too soon): the lock is free") == 429, "a second one inside 10 seconds: 429");
  host::advanceMs(1000);
  CHECK(pair(b.body(nullptr), out, true, "pairDo (second ask): the lock is free") == 200, "a second one after 10 seconds: 200");
  CHECK(b.finish(out, "") && !strcmp(people.keys[slotOf(b)].name, "iPhone"), "no name: iPhone");
  host::advanceMs(10000);
  CHECK(pair(c.body(), out, true, "pairDo (third ask): the lock is free") == 429 &&
        field(out, "err") == "two requests are waiting already. Try again later.", "a third while two wait: 429");
}

static void testNoRoom() {
  HubKey keys[HUB_KEYS] = {};
  for (int i = 0; i < HUB_KEYS; i++) {
    keys[i].used = HK_IN; keys[i].role = i == 0;
    memset(keys[i].id, i + 1, 8);
    strlcpy(keys[i].name, "Phone", sizeof keys[i].name);
  }
  host::wipeFlash();
  host::putFlashBlob("hub", "hkeys", keys, sizeof keys);
  start();
  SimPhone p;
  std::string out;
  CHECK(pair(p.body(), out, true, "pairDo (no room): the lock is free") == 403 && field(out, "err") == "no room for another phone",
        "the hub has no room for another phone: 403");
}

// ---- sealed commands (secDo)
static void testSealedRefused() {
  firstStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  CHECK(sec("abc", resp, "secDo (short): the lock is free") == 400 && field(resp, "err") == "short", "a body shorter than a frame: 400 short");
  SimPhone stranger;
  memset(stranger.cid, 0x77, 8);
  memset(stranger.key, 0x01, 32);
  CHECK(sec(stranger.seal("/api/info", hboot), resp, "secDo (unknown): the lock is free") == 401 && field(resp, "err") == "not paired",
        "an id the hub does not know: 401 not paired");
  uint8_t other[4];
  memcpy(other, hboot, 4);
  other[3] ^= 1;
  CHECK(sec(o.seal("/api/info", other), resp, "secDo (stale): the lock is free") == 409 && field(resp, "err") == "stale" &&
        field(resp, "boot") == hexOf(hboot, 4), "a frame for another boot id: 409 stale, with the hub's boot id");
  std::string frame = o.seal("/api/info", hboot);
  CHECK(sec(frame, resp, "secDo (once): the lock is free") == 200, "a fresh frame: 200");
  CHECK(sec(frame, resp, "secDo (replay): the lock is free") == 409, "the same frame again (a replay): 409");
  o.ctr -= 5;
  CHECK(sec(o.seal("/api/info", hboot), resp, "secDo (older counter): the lock is free") == 409, "a counter under the last one taken: 409");
  o.ctr += 10;
  std::string bent = o.seal("/api/info", hboot);
  bent[22] ^= 0x40;
  int calls = hubhost::hubBoard().apAsks;
  CHECK(sec(bent, resp, "secDo (bad key): the lock is free") == 401 && field(resp, "err") == "bad key", "one byte changed: 401 bad key");
  CHECK(slotOf(o) >= 0 && people.keys[slotOf(o)].used == HK_IN && hubOwned(), "one byte changed: the phone is still in");
  CHECK(hubhost::hubBoard().apAsks == calls, "a refused frame never reaches hubCommand");
  CHECK(sec(o.seal("/api/info", hboot), resp, "secDo (after a bad one): the lock is free") == 200, "its next good frame: 200");
}

static void testLinkVector(const char *path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  cJSON *v = cJSON_Parse(ss.str().c_str());
  CHECK(v != nullptr, "the link vector reads");
  if (!v) return;
  auto s = [&](const char *k) { const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(v, k)); return std::string(t ? t : ""); };
  HubKey keys[HUB_KEYS] = {};
  keys[0].used = HK_IN; keys[0].role = 1;
  unhex(s("cid"), keys[0].id, 8);
  unhex(s("key"), keys[0].key, 32);
  strlcpy(keys[0].name, "Vector", sizeof keys[0].name);
  host::wipeFlash();
  host::putFlashBlob("hub", "hkeys", keys, sizeof keys);
  host::putFlashBlob("hub", "htopic", std::vector<uint8_t>(16, 9).data(), 16);
  // the boot id is the next 4 random bytes at the start: the vector's
  host::restart();
  host::queueRandom(bytesOf(s("boot")));
  nvs_open("hub", NVS_READWRITE, &nv);
  stateMx = xSemaphoreCreateMutex();
  keysBegin();
  CHECK(hexOf(hboot, 4) == s("boot"), "the hub's boot id is the vector's");
  // The vector's reply seals its replyOut; the hub answers the vector's command with its own words, sealed the same way.
  uint8_t key[32], cid[8], nonce[12];
  unhex(s("key"), key, 32);
  unhex(s("cid"), cid, 8);
  std::string fr = strOf(s("frame"));
  memcpy(nonce, fr.data() + 8, 12);
  std::vector<uint8_t> rnd = bytesOf(s("replyRnd"));
  std::string vecReply = replySeal(key, cid, nonce, rnd.data(), s("replyOut"));
  CHECK(hexOf((const uint8_t *)vecReply.data(), (int)vecReply.size()) == s("reply"), "replySeal makes the vector's reply, byte for byte");
  host::queueRandom(rnd);
  std::string resp;
  CHECK(sec(fr, resp, "secDo (vector): the lock is free") == 200, "the vector's frame: 200");
  std::string want = hubCommand(0, s("cmd"));
  CHECK(want == "{\"ok\":0,\"err\":\"unknown command\"}", "the vector's command is a controller's: the hub does not know it");
  CHECK(resp == replySeal(key, cid, nonce, rnd.data(), want), "the answer: hubCommand's for the vector's command, sealed with the vector's key and random bytes");
  CHECK(host::randomQueued() == 0, "the reply took the vector's random bytes");
  cJSON_Delete(v);
}

static void testWaitingPhone() {
  firstStart();
  SimPhone o, w, w2;
  std::string out, resp;
  host::advanceMs(5000);                         // the hub has been up a while
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  CHECK(pair(w.body("Kid"), out, true, "pairDo (ask): the lock is free") == 200 && w.finish(out, ""), "a phone asks to join");
  int calls = hubhost::hubBoard().apAsks;
  CHECK(sec(w.seal("/api/info", hboot), resp, "secDo (waiting): the lock is free") == 403 && field(resp, "err") == "waiting",
        "a phone that waits sends /api/info: 403 waiting");
  CHECK(hubhost::hubBoard().apAsks == calls, "a phone that waits: hubCommand is not called");
  CHECK(sec(w.seal("/api/leave", hboot), resp, "secDo (leave): the lock is free") == 401 && field(resp, "err") == "not paired",
        "a phone that waits sends /api/leave: 401 not paired");
  CHECK(slotOf(w) < 0 && hubhost::hubBoard().apAsks == calls, "its Join request is gone");

  host::advanceMs(10000);
  CHECK(pair(w2.body("Guest"), out, true, "pairDo (ask again): the lock is free") == 200 && w2.finish(out, ""), "another phone asks");
  xSemaphoreTake(keyMx, portMAX_DELAY);
  PeopleResult r = people.apply(PO_APPROVE, slotOf(o), w2.cid);
  xSemaphoreGive(keyMx);
  CHECK(r.err == nullptr, "an Owner approves the waiting phone");
  std::string frame = w2.seal("/api/info", hboot);
  CHECK(sec(frame, resp, "secDo (approved): the lock is free") == 200, "the approved phone's command goes through: 200");
  std::string info = w2.open(frame, resp);
  CHECK(field(info, "hub") == "tilt" && field(info, "topic").empty(), "the answer opens with its key: the hub's info, as a Guest sees it (no alert topic)");

  // a restart: the people back from flash, the old boot id's frames stale
  uint8_t oldBoot[4];
  memcpy(oldBoot, hboot, 4);
  std::string old = w2.seal("/api/info", hboot);
  start();
  CHECK(slotOf(o) >= 0 && people.keys[slotOf(o)].role == 1 && slotOf(w2) >= 0 && people.keys[slotOf(w2)].used == HK_IN,
        "a restart: the people are back from flash");
  CHECK(memcmp(hboot, oldBoot, 4) != 0, "a restart: a new boot id");
  CHECK(sec(old, resp, "secDo (old boot): the lock is free") == 409 && field(resp, "err") == "stale", "a restart: the old boot id's frames are stale");
  CHECK(sec(o.seal("/api/info", hboot), resp, "secDo (new boot): the lock is free") == 200, "a frame for the new boot id: 200");
}

// ---- push alerts: the queue, the key, the request, the answer (cloud.h)
static const time_t T0 = 1767225600;             // 2026-01-01 00:00:00 UTC
static const uint8_t TOPIC[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const std::string OK_BODY = "{\"records\":[{\"recordName\":\"r\"}]}";
using hubhost::requests;
using hubhost::TlsRequest;

// A start of the hub with push alerts on, as app_main does it: the wall clock set (unless noClock), the key from the
// build, the memos from flash. Free memory back to plenty (the shared board keeps it over a restart).
static void cloudStart(bool clock = true) {
  host::board().heapFree = 180000;
  host::board().heapMin = 150000;
  start();
  if (clock) host::setWallClock(T0);
  cloudBegin();
  memosLoad();
}
static void cloudFirstStart(bool clock = true) { host::wipeFlash(); cloudStart(clock); }
static void okBoth() { hubhost::answer(200, OK_BODY); hubhost::answer(200, OK_BODY); }
static void both(hubhost::TlsKind k) { hubhost::answerKind(k); hubhost::answerKind(k); }
static void raiseAlert(const char *kind = "stall", int port = 1, const char *name = "Den", const char *detail = "Left") {
  alertRaise(TOPIC, kind, port, name, detail);
}
static Alert *alertNumbered(uint32_t n) {
  for (auto &a : alertq) if (a.used && a.n == n) return &a;
  return nullptr;
}
static std::vector<Alert> alertsInFlash() {
  std::vector<uint8_t> b = host::flashBlob("hub", "alertq");
  std::vector<Alert> out(ALERT_Q);
  if (b.size() == sizeof alertq) memcpy(out.data(), b.data(), b.size());
  return out;
}
static int usedInFlash() { int n = 0; for (auto &a : alertsInFlash()) n += a.used; return n; }

// What a request held.
static std::string bodyOf(const TlsRequest &r) { size_t h = r.text.find("\r\n\r\n"); return h == std::string::npos ? "" : r.text.substr(h + 4); }
static std::string headerOf(const TlsRequest &r, const std::string &name) {
  size_t h = r.text.find("\r\n" + name + ": ");
  if (h == std::string::npos) return "";
  h += name.size() + 4;
  return r.text.substr(h, r.text.find("\r\n", h) - h);
}
static std::string lineOf(const TlsRequest &r) { return r.text.substr(0, r.text.find("\r\n")); }
static std::string subOf(const TlsRequest &r) { std::string l = lineOf(r); return l.size() > 14 ? l.substr(5, l.size() - 14) : ""; }
static bool isOp(const TlsRequest &r, const char *env, const char *op) {
  return subOf(r) == std::string("/database/1/iCloud.app.tilt.blinds/") + env + "/public/records/" + op;
}
static int countOp(const char *env, const char *op) { int n = 0; for (auto &r : requests()) n += isOp(r, env, op); return n; }
static cJSON *recordOf(cJSON *body) {           // the record of a modify request's body
  return cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(body, "operations"), 0), "record");
}
static std::string fieldOf(const TlsRequest &r, const char *f) {   // a field's value of a modify request, as text
  cJSON *j = cJSON_Parse(bodyOf(r).c_str());
  cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(recordOf(j), "fields"), f), "value");
  std::string out = cJSON_IsString(v) ? v->valuestring : cJSON_IsNumber(v) ? std::to_string((long long)v->valuedouble) : "";
  if (j) cJSON_Delete(j);
  return out;
}
// CloudKit's check of a request's signature, with the throwaway key's public half over date:base64(sha256(body)):subpath.
static bool signatureOk(const std::string &date, const std::string &body, const std::string &sub, const std::string &sigB64) {
  uint8_t h[32], der[160], pub[65];
  size_t dn = 0;
  if (mbedtls_base64_decode(der, sizeof der, &dn, (const uint8_t *)sigB64.data(), sigB64.size()) != 0) return false;
  mbedtls_sha256((const uint8_t *)body.data(), body.size(), h, 0);
  uint8_t bh[48];
  size_t bn = 0;
  mbedtls_base64_encode(bh, sizeof bh, &bn, h, 32);
  std::string msg = date + ":" + std::string((char *)bh, bn) + ":" + sub;
  mbedtls_sha256((const uint8_t *)msg.data(), msg.size(), h, 0);
  unhex(TEST_KEY_PUB, pub, 65);
  mbedtls_ecp_group grp; mbedtls_ecp_point q; mbedtls_mpi r, s;
  mbedtls_ecp_group_init(&grp); mbedtls_ecp_point_init(&q); mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
  uint8_t *p = der, *end = der + dn;
  size_t len = 0;
  bool ok = mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) == 0 && p + len == end &&
            mbedtls_asn1_get_mpi(&p, end, &r) == 0 && mbedtls_asn1_get_mpi(&p, end, &s) == 0 &&
            mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1) == 0 && mbedtls_ecp_point_read_binary(&grp, &q, pub, 65) == 0 &&
            mbedtls_ecdsa_verify(&grp, h, 32, &q, &r, &s) == 0;
  mbedtls_ecp_group_free(&grp); mbedtls_ecp_point_free(&q); mbedtls_mpi_free(&r); mbedtls_mpi_free(&s);
  return ok;
}
static bool requestSigned(const TlsRequest &r) {
  return signatureOk(headerOf(r, "X-Apple-CloudKit-Request-ISO8601Date"), bodyOf(r), subOf(r), headerOf(r, "X-Apple-CloudKit-Request-SignatureV1"));
}
static cJSON *cloudInfo() {                      // cloudJson() as the app's hub page reads it (nullptr: not JSON)
  cJSON *j = cJSON_Parse(("{" + cloudJson() + "}").c_str());
  if (j && !cJSON_IsObject(cJSON_GetObjectItem(j, "cloud"))) { cJSON_Delete(j); j = nullptr; }
  return j;
}
static double infoNum(const char *k) {
  cJSON *j = cloudInfo();
  cJSON *v = j ? cJSON_GetObjectItem(cJSON_GetObjectItem(j, "cloud"), k) : nullptr;
  double n = cJSON_IsNumber(v) ? v->valuedouble : -999;
  if (j) cJSON_Delete(j);
  return n;
}
static bool infoHas(const char *k) {
  cJSON *j = cloudInfo();
  bool has = j && cJSON_GetObjectItem(cJSON_GetObjectItem(j, "cloud"), k);
  if (j) cJSON_Delete(j);
  return has;
}
static std::string infoStr(const char *k) {
  cJSON *j = cloudInfo();
  const char *v = j ? cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "cloud"), k)) : nullptr;
  std::string out = v ? v : "";
  if (j) cJSON_Delete(j);
  return out;
}

static void testAlertQueue() {
  firstStart();
  raiseAlert();
  CHECK(alertsWaiting() == 0 && !host::flashHas("hub", "alertq"), "an alert raised before cloudBegin: nothing queued");
  cloudFirstStart();
  const uint8_t zero[16] = {0};
  alertRaise(zero, "stall", 0, "Den");
  CHECK(alertsWaiting() == 0 && host::lastLog() == "W hub: alert stall for Den not sent: no topic known yet",
        "an alert with an all-zero topic: nothing queued, a warning");
  CHECK(host::tasks().size() == 1 && host::tasks()[0].name == "cloud" && host::tasks()[0].stack == 8192 && host::tasks()[0].prio == 3,
        "cloudBegin makes one task: cloud, 8192 bytes, priority 3");
  raiseAlert();
  CHECK(host::tasks()[0].notified == 1, "a raise wakes the iCloud task once");
  CHECK(alertsWaiting() == 1 && usedInFlash() == 1, "an alert raised: queued and in flash");
  cloudStart();
  CHECK(host::tasks().size() == 1, "a restart: the task is made once again, not twice");
  Alert *a = alertNumbered(1);
  CHECK(a && !strcmp(a->kind, "stall") && a->port == 1 && !strcmp(a->name, "Den") && !strcmp(a->detail, "Left") && !memcmp(a->topic, TOPIC, 16),
        "a restart: the alert is back from flash with its number");
  CHECK(a && a->at == (uint32_t)T0, "it kept its time");
  raiseAlert("silent", 9, "Den", "");
  CHECK(alertNumbered(2) != nullptr && alertsWaiting() == 2, "after a restart the next alert gets the next number");

  cloudFirstStart();
  alertRaise(TOPIC, "a-kind-too-long-for-it", -1, "a room name that is far longer than thirty-two letters",
             "a detail longer than twenty-three");
  a = alertNumbered(1);
  CHECK(a && a->port == 9, "a blind under 0: 9 (the whole controller)");
  CHECK(a && !strcmp(a->kind, "a-kind-too-") && strlen(a->name) == 32 && !strcmp(a->detail, "a detail longer than tw") && strlen(a->name) == 32 && strlen(a->detail) == 23,
        "a kind, name and detail longer than their fields: cut, and still ended");

  cloudFirstStart(false);
  raiseAlert();
  CHECK(alertNumbered(1) && alertNumbered(1)->at == 0, "raised with no clock: time 0");
  host::setWallClock(T0 + 50);
  okBoth();
  cloudPass();
  CHECK(requests().size() == 2 && fieldOf(requests()[0], "n") == "1", "the clock set: it is sent");
  CHECK(bodyOf(requests()[0]).find("\"at\":{\"value\":" + std::to_string((long long)(T0 + 50) * 1000) + ",\"type\":\"TIMESTAMP\"}") != std::string::npos,
        "an alert raised with no clock gets the time of the pass that sends it");

  cloudFirstStart();
  for (int i = 0; i < 11; i++) raiseAlert();
  bool rest = true;
  for (uint32_t n = 2; n <= 11; n++) rest = rest && alertNumbered(n);
  CHECK(alertsWaiting() == 10 && !alertNumbered(1) && rest, "eleven alerts: ten kept, the one with the lowest number gone");
  CHECK(host::lastLog() == "I hub: alert 11: stall, Den, Left", "the eleventh is logged");
  CHECK(usedInFlash() == 10, "ten in flash");
  cloudFirstStart();
  for (int i = 0; i < 10; i++) raiseAlert();
  alertq[4].used = 0;
  raiseAlert();
  CHECK(alertsWaiting() == 10 && alertq[4].used && alertq[4].n == 11 && alertNumbered(1), "a free place in the middle: used, none dropped");

  host::wipeFlash();
  Alert other[ALERT_Q + 1] = {};
  other[0].used = 1; other[0].n = 5;
  host::putFlashBlob("hub", "alertq", other, sizeof other);
  cloudStart();
  CHECK(alertsWaiting() == 0, "an alertq record of another size in flash: an empty queue");

  cloudFirstStart();
  raiseAlert();
  host::advanceMs((int64_t)ALERT_KEEP_S * 1000 + 1000);
  cloudPass();
  CHECK(alertsWaiting() == 0 && usedInFlash() == 0 && requests().empty(), "an alert older than a week at a pass: dropped, flash saved, not sent");
  CHECK(host::lastLog() == "W hub: alert 1 (stall) too old: dropped", "the drop is logged");
  cloudFirstStart();
  raiseAlert();
  host::advanceMs((int64_t)ALERT_KEEP_S * 1000 - 1000);
  okBoth();
  cloudPass();
  CHECK(requests().size() == 2 && alertsWaiting() == 0, "an alert a second under a week old: still sent");
}

static void testCloudKey() {
  buildKeyId = "devkey1"; buildKeyIdProd = "prodkey1"; buildKeyHex = TEST_KEY_HEX;
  cloudFirstStart();
  CHECK(host::flashStr("hub", "ckid") == "devkey1" && host::flashStr("hub", "ckidp") == "prodkey1", "empty flash and a build with a key: both key IDs saved");
  CHECK(host::flashBlob("hub", "ckkey") == bytesOf(TEST_KEY_HEX), "the key is saved");
  CHECK(ckKeyOk && !strcmp(ckKeyId[0], "devkey1") && !strcmp(ckKeyId[1], "prodkey1"), "alerts can go");
  CHECK(infoNum("key") == 1, "the hub page: key 1");

  std::vector<uint8_t> other(32, 0x5a);
  host::putFlashBlob("hub", "ckkey", other.data(), 32);
  cloudStart();
  CHECK(host::flashBlob("hub", "ckkey") == other, "the same build again: nothing rewritten");
  buildKeyId = "devkey2";
  cloudStart();
  CHECK(host::flashStr("hub", "ckid") == "devkey2" && host::flashBlob("hub", "ckkey") == bytesOf(TEST_KEY_HEX), "a build with a new key ID: flash replaced");
  CHECK(host::lastLog() == "I hub: iCloud key saved", "the log says so");
  buildKeyIdProd = "prodkey2";
  host::putFlashBlob("hub", "ckkey", other.data(), 32);
  cloudStart();
  CHECK(host::flashStr("hub", "ckidp") == "prodkey2" && host::flashBlob("hub", "ckkey") == bytesOf(TEST_KEY_HEX), "a new production key ID alone: flash replaced");

  buildKeyId = ""; buildKeyIdProd = ""; buildKeyHex = "";
  cloudStart();
  CHECK(ckKeyOk && !strcmp(ckKeyId[0], "devkey2") && !strcmp(ckKeyId[1], "prodkey2") && !memcmp(ckKey, bytesOf(TEST_KEY_HEX).data(), 32),
        "a build with no key (a release) on a hub with a key in flash: the flash key is used");
  cloudFirstStart();
  CHECK(!ckKeyOk && host::lastLog() == "W hub: no iCloud key: alerts wait in flash (tools/cloudkit_key.py)", "no key anywhere: no key, a warning");
  CHECK(infoNum("key") == 0, "the hub page: key 0");
  raiseAlert();
  CHECK(cloudPass() == 30000 && requests().empty() && alertsWaiting() == 1, "no key: the alert waits");

  buildKeyId = "devkey1"; buildKeyIdProd = "prodkey1";
  std::string short63(TEST_KEY_HEX, 63);
  buildKeyHex = short63.c_str();
  cloudFirstStart();
  CHECK(!host::flashHas("hub", "ckid") && !host::flashHas("hub", "ckkey") && !ckKeyOk, "a build key of 63 characters: not saved");
  std::string notHex(64, 'z');
  buildKeyHex = notHex.c_str();
  cloudFirstStart();
  CHECK(!host::flashHas("hub", "ckid") && !host::flashHas("hub", "ckkey") && !ckKeyOk, "a build key that is not hex: not saved");
  std::string upper = TEST_KEY_HEX;
  for (char &ch : upper) ch = (char)toupper((unsigned char)ch);
  CHECK(upper != TEST_KEY_HEX, "the test key has a letter");
  buildKeyHex = upper.c_str();
  cloudFirstStart();
  CHECK(!host::flashHas("hub", "ckid") && !host::flashHas("hub", "ckkey") && !ckKeyOk, "a build key in upper case: not saved (#349)");
  host::putFlashStr("hub", "ckid", "devkey1");
  cloudStart();
  CHECK(!ckKeyOk, "a key ID in flash with no key: no key");
  buildKeyHex = TEST_KEY_HEX;
}

static void testRequest() {
  cloudFirstStart();
  raiseAlert("stall", 1, "Den", "Left");
  okBoth();
  CHECK(cloudPass() == 30000, "both sent: the next pass in 30 s");
  CHECK(requests().size() == 2, "one alert, both environments answer 200: two requests");
  const char *envs[2] = {"development", "production"}, *ids[2] = {"devkey1", "prodkey1"};
  for (int e = 0; e < 2 && requests().size() == 2; e++) {
    const TlsRequest &r = requests()[e];
    CHECK(r.host == "api.apple-cloudkit.com" && r.port == 443, "to api.apple-cloudkit.com port 443");
    CHECK(lineOf(r) == std::string("POST /database/1/iCloud.app.tilt.blinds/") + envs[e] + "/public/records/modify HTTP/1.0", "the request line");
    CHECK(headerOf(r, "Host") == "api.apple-cloudkit.com" && headerOf(r, "Content-Type") == "application/json", "the host and type");
    CHECK(headerOf(r, "Content-Length") == std::to_string(bodyOf(r).size()), "a Content-Length equal to the body");
    CHECK(headerOf(r, "X-Apple-CloudKit-Request-KeyID") == ids[e], "that environment's key ID");
    CHECK(headerOf(r, "X-Apple-CloudKit-Request-ISO8601Date") == "2026-01-01T00:00:00Z", "the date: the board's wall clock in UTC");
    CHECK(requestSigned(r), "the signature verifies with the key's public half");
    std::string bent = bodyOf(r);
    bent[10] ^= 1;
    CHECK(!signatureOk(headerOf(r, "X-Apple-CloudKit-Request-ISO8601Date"), bent, subOf(r), headerOf(r, "X-Apple-CloudKit-Request-SignatureV1")),
          "with one byte of the body changed it does not verify");
    cJSON *j = cJSON_Parse(bodyOf(r).c_str());
    cJSON *op = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "operations"), 0), *rec = recordOf(j);
    cJSON *at = cJSON_GetObjectItem(cJSON_GetObjectItem(rec, "fields"), "at");
    CHECK(j && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(op, "operationType")), "forceReplace") &&
          !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(rec, "recordType")), "Alert"), "the body: forceReplace of an Alert record");
    CHECK(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(rec, "recordName")), "alert-0102030405060708090a0b0c0d0e0f10-stall-1"),
          "the record name: alert-<topic hex>-<kind>-<blind>");
    CHECK(fieldOf(r, "topic") == "0102030405060708090a0b0c0d0e0f10" && fieldOf(r, "kind") == "stall" && fieldOf(r, "name") == "Den" &&
          fieldOf(r, "detail") == "Left" && fieldOf(r, "port") == "1" && fieldOf(r, "n") == "1", "the fields");
    CHECK(cJSON_IsNumber(cJSON_GetObjectItem(at, "value")) && cJSON_GetObjectItem(at, "value")->valuedouble == (double)T0 * 1000 &&
          !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(at, "type")), "TIMESTAMP"), "at: in ms, type TIMESTAMP");
    if (j) cJSON_Delete(j);
  }
  CHECK(alertsWaiting() == 0 && usedInFlash() == 0, "taken by both: its place is free, flash saved");
  CHECK(hubhost::hubBoard().open == 0 && hubhost::hubBoard().watchStarts == 2 && hubhost::hubBoard().watchStops == 2,
        "every connection closed; the low-point watch started and stopped once a send");

  cloudFirstStart();
  raiseAlert("stall", 0, "a\"b\\c\x01" "d");
  okBoth();
  cloudPass();
  CHECK(requests().size() == 2 && fieldOf(requests()[0], "name") == "a\"b\\c\x01" "d", "a name with a quote, a backslash and a control character: the body parses, the name as typed");

  cloudFirstStart();
  memset(ckKey, 0, sizeof ckKey);
  std::string resp;
  CHECK(ckPost("development", "modify", "{}", resp) == -1 && !strcmp(ckLastErr, "could not sign") && requests().empty(),
        "a key mbedtls refuses (all zeros): could not sign, -1, no connection made");
  raiseAlert();
  cloudPass();
  CHECK(ckLastStatus == -1 && requests().empty() && alertNumbered(1) && alertNumbered(1)->unsure == 0b11, "then a pass: status -1, nothing sent, look first next time");
}

static void testAnswer() {
  cloudFirstStart();
  raiseAlert();
  hubhost::answer(200, OK_BODY);
  hubhost::answer(400, "{}");
  cloudPass();
  Alert *a = alertNumbered(1);
  CHECK(a && a->sent == 1 && alertsInFlash()[0].sent == 1, "200 from development only: marked there, still queued");
  host::advanceMs(30001);                      // 30 s (a next try is an odd ms)
  hubhost::answer(200, OK_BODY);
  cloudPass();
  CHECK(alertsWaiting() == 0 && usedInFlash() == 0, "after production's 200: the place is free, flash saved");
  CHECK(countOp("development", "modify") == 1 && countOp("production", "modify") == 2, "development is not sent to again");
  CHECK(ckLastOkAt == (uint32_t)T0 + 30 && infoNum("okAt") == T0 + 30 && !infoHas("err"), "the hub page: okAt, no err");

  cloudFirstStart();
  raiseAlert();
  hubhost::answer(200, "{\"records\":[{\"recordName\":\"x\",\"serverErrorCode\":\"QUOTA_EXCEEDED\"}]}");
  hubhost::answer(200, "{\"records\":[{\"recordName\":\"x\",\"serverErrorCode\":\"ZONE_BUSY\"}]}");
  cloudPass();
  a = alertNumbered(1);
  CHECK(a && a->sent == 0 && a->unsure == 0, "200 with serverErrorCode in a record: not sent, the next try does not look first");
  CHECK(!strcmp(ckLastErr, "production: ZONE_BUSY") && ckLastStatus == 200, "the error: <environment>: <code>");

  cloudFirstStart();
  raiseAlert();
  hubhost::answer(400, "{\"serverErrorCode\":\"BAD_REQUEST\"}");
  hubhost::answer(400, "{\"serverErrorCode\":\"BAD_REQUEST\"}");
  cloudPass();
  CHECK(alertNumbered(1)->sent == 0 && alertNumbered(1)->unsure == 0 && !strcmp(ckLastErr, "production: BAD_REQUEST"),
        "400 with a top-level serverErrorCode: not sent, no look first");
  cloudFirstStart();
  raiseAlert();
  hubhost::answer(400, "");
  hubhost::answer(400, "");
  cloudPass();
  CHECK(alertNumbered(1)->unsure == 0 && !strcmp(ckLastErr, "production: HTTP 400") && ckLastStatus == 400, "400 with none: HTTP 400, no look first");

  struct Lost { hubhost::TlsKind kind; int status; const char *err; const char *what; };
  const Lost lost[] = {
      {hubhost::TLS_ANSWER, 503, "production: HTTP 503", "503"},
      {hubhost::TLS_NO_CONNECTION, -1, "production: no connection", "no connection"},
      {hubhost::TLS_INIT_FAILS, -1, "production: no connection", "esp_tls_init failing"},
      {hubhost::TLS_WRITE_STOPS, -1, "production: no connection", "a write that stops halfway"},
      {hubhost::TLS_NO_ANSWER, -1, "production: no connection", "no answer at all"},
  };
  for (const Lost &l : lost) {
    cloudFirstStart();
    raiseAlert();
    for (int e = 0; e < 2; e++) {
      hubhost::TlsPlan p;
      p.kind = l.kind;
      p.text = hubhost::httpText(l.status > 0 ? l.status : 200, OK_BODY);
      hubhost::answerWith(p);
    }
    cloudPass();
    char what[120];
    snprintf(what, sizeof what, "%s: not sent, its status and error, the next try looks first", l.what);
    CHECK(alertNumbered(1) && alertNumbered(1)->sent == 0 && alertNumbered(1)->unsure == 0b11 && ckLastStatus == l.status && !strcmp(ckLastErr, l.err), what);
    CHECK(hubhost::hubBoard().open == 0, "every connection closed");
  }
  cloudFirstStart();
  raiseAlert();
  hubhost::TlsPlan junk;
  junk.text = "SMTP ready, not HTTP at all";
  hubhost::answerWith(junk);
  hubhost::answerWith(junk);
  cloudPass();
  CHECK(alertNumbered(1)->unsure == 0b11 && ckLastStatus == -1, "an answer that is not HTTP: -1, look first");

  // the request taken in pieces with one "try again"; the answer 7 bytes at a time with "try again" between
  cloudFirstStart();
  raiseAlert();
  for (int e = 0; e < 2; e++) {
    hubhost::TlsPlan p;
    p.text = hubhost::httpText(200, OK_BODY);
    p.piece = 7;
    p.writePiece = 100;
    p.writeAgainOnce = true;
    hubhost::answerWith(p);
  }
  cloudPass();
  CHECK(alertsWaiting() == 0 && requests().size() == 2 && requestSigned(requests()[0]) && requestSigned(requests()[1]) &&
        headerOf(requests()[1], "Content-Length") == std::to_string(bodyOf(requests()[1]).size()), "in pieces: the same result as whole");

  cloudFirstStart();
  raiseAlert();
  both(hubhost::TLS_QUIET);
  cloudPass();
  CHECK(ms() >= 40000 && ms() <= 40400, "a connection that goes quiet: given up after 20 s on the board's clock, each");
  CHECK(alertNumbered(1)->unsure == 0b11 && ckLastStatus == -1, "then the next try looks first");

  cloudFirstStart();
  raiseAlert();
  hubhost::answer(200, std::string(8000, ' ') + OK_BODY);
  hubhost::answer(200, OK_BODY);
  cloudPass();
  CHECK(requests().size() == 2 && requests()[0].read > 6000 && requests()[0].read < 7000, "an answer over 6000 bytes: the read stops");
  CHECK(alertNumbered(1) == nullptr, "and the status is still read (200)");
}

// One alert never becomes two pushes: a try with no answer looks first.
static void lostOnDevelopment() {               // alert 1: development's try went out and its answer was lost; production took it
  cloudFirstStart();
  raiseAlert();
  hubhost::answerKind(hubhost::TLS_NO_ANSWER);
  hubhost::answer(200, OK_BODY);
  cloudPass();
  host::advanceMs(30001);                      // 30 s (a next try is an odd ms)
}
static std::string lookupAnswer(const std::string &fields) {
  return "{\"records\":[{\"recordName\":\"alert-0102030405060708090a0b0c0d0e0f10-stall-1\"" + fields + "}]}";
}
static void testLookFirst() {
  lostOnDevelopment();
  CHECK(alertNumbered(1) && alertNumbered(1)->unsure == 1 && alertNumbered(1)->sent == 2, "development unsure, production sent");
  hubhost::answer(200, lookupAnswer(",\"fields\":{\"n\":{\"value\":1}}"));
  cloudPass();
  CHECK(countOp("development", "lookup") == 1 && countOp("development", "modify") == 1, "the lookup says it has this number: no second modify");
  CHECK(alertsWaiting() == 0, "counted as sent");
  const TlsRequest &look = requests().empty() ? TlsRequest() : requests().back();
  cJSON *j = cJSON_Parse(bodyOf(look).c_str());
  CHECK(j && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(j, "records"), 0), "recordName")),
                     "alert-0102030405060708090a0b0c0d0e0f10-stall-1") &&
        !strcmp(cJSON_GetStringValue(cJSON_GetArrayItem(cJSON_GetObjectItem(j, "desiredKeys"), 0)), "n") && requestSigned(look),
        "the lookup asks for the record's n, signed");
  if (j) cJSON_Delete(j);

  const char *nots[3] = {",\"fields\":{\"n\":{\"value\":7}}", ",\"serverErrorCode\":\"NOT_FOUND\"", nullptr};
  const char *whats[3] = {"the lookup says another number: one modify", "NOT_FOUND: one modify", "an empty list: one modify"};
  for (int i = 0; i < 3; i++) {
    lostOnDevelopment();
    hubhost::answer(200, nots[i] ? lookupAnswer(nots[i]) : "{\"records\":[]}");
    hubhost::answer(200, OK_BODY);
    cloudPass();
    CHECK(countOp("development", "modify") == 2 && alertsWaiting() == 0, whats[i]);
  }

  // the lookup itself gets no clear answer: nothing is sent in that pass
  struct Unclear { hubhost::TlsKind kind; int status; const char *body; const char *what; };
  const Unclear unclear[] = {
      {hubhost::TLS_NO_CONNECTION, 0, "", "a lookup with no connection: no modify, still look first"},
      {hubhost::TLS_ANSWER, 503, "", "a lookup answered 503: no modify, still look first"},
      {hubhost::TLS_ANSWER, 200, "not json", "a lookup answered with no records list: no modify, still look first"},
  };
  for (const Unclear &u : unclear) {
    lostOnDevelopment();
    hubhost::TlsPlan p;
    p.kind = u.kind;
    p.text = hubhost::httpText(u.status, u.body);
    hubhost::answerWith(p);
    cloudPass();
    CHECK(requests().size() == 3 && countOp("development", "modify") == 1 && alertNumbered(1) && alertNumbered(1)->unsure == 1 &&
          alertNumbered(1)->sent == 2 && hubhost::plansLeft() == 0, u.what);
    CHECK(cloudRun.fails[0] == 2, "it counts as a failure: a longer wait");
  }
  lostOnDevelopment();
  host::board().heapFree = 40000;
  CHECK(cloudPass() == 60000, "memory short at the lookup: again in a minute");
  CHECK(requests().size() == 2 && alertNumbered(1)->unsure == 1, "memory short at the lookup: no modify, still look first");

  // while a request is out, eleven more alerts are raised: the place is taken by a new alert
  cloudFirstStart();
  raiseAlert();
  hubhost::duringRequest([] { for (int i = 0; i < 11; i++) raiseAlert("silent", 9); });
  hubhost::answer(200, OK_BODY);
  hubhost::answerKind(hubhost::TLS_NO_CONNECTION);
  hubhost::answerKind(hubhost::TLS_NO_CONNECTION);
  cloudPass();
  CHECK(alertNumbered(1) == nullptr && alertNumbered(11) && alertNumbered(11)->sent == 0, "the answer is not marked on the new alert");
}

static void testEnvironments() {
  cloudFirstStart();
  raiseAlert();
  hubhost::answer(400, "");
  hubhost::answer(200, OK_BODY);
  CHECK(cloudPass() == 30000, "development failed once: the next pass in 30 s");
  CHECK(alertNumbered(1)->sent == 2, "production marked at once");
  const uint32_t backS[] = {30, 60, 120, 240, 480, 900, 900, 900};
  bool waits = true, tries = true, bounds = true;
  for (int k = 0; k < 8; k++) {
    size_t before = requests().size();
    uint32_t last = ms();
    host::advanceMs((int64_t)backS[k] * 1000 - 1000);
    uint32_t w = cloudPass();
    bounds = bounds && w >= 1000 && w <= 30000;
    waits = waits && requests().size() == before && w <= 1001;   // the next try is about a second away
    host::advanceMs(w);
    hubhost::answer(400, "");
    uint32_t after = ms() - last;
    w = cloudPass();
    bounds = bounds && w >= 1000 && w <= 30000;
    tries = tries && requests().size() == before + 1 && isOp(requests().back(), "development", "modify") && after <= backS[k] * 1000 + 1;
    if (!tries) { printf("  development's try %d did not come %u s after the one before\n", k + 2, backS[k]); hubhost::hubBoard().plans.clear(); break; }
  }
  CHECK(tries, "development tried again after 30 s, 1, 2, 4 and 8 minutes, then every 15 minutes");
  CHECK(waits, "never sooner");
  CHECK(bounds, "cloudPass returns the time to the next try: at least 1 s, at most 30 s");
  hubhost::answer(200, OK_BODY);
  host::advanceMs(900000);
  cloudPass();
  CHECK(alertsWaiting() == 0 && cloudRun.fails[0] == 0, "a success after failures: the count is back to 0");
  raiseAlert();
  hubhost::answer(400, "");
  hubhost::answer(200, OK_BODY);
  cloudPass();
  size_t before = requests().size();
  host::advanceMs(29998);
  CHECK(cloudPass() == 1000 && requests().size() == before, "the next failure: not before 30 s");
  host::advanceMs(3);
  hubhost::answer(200, OK_BODY);
  cloudPass();
  CHECK(requests().size() == before + 1 && alertsWaiting() == 0, "the next failure waits 30 s again");

  cloudFirstStart();
  raiseAlert("stall", 0);
  raiseAlert("stall", 2);
  std::swap(alertq[0], alertq[1]);
  okBoth();
  okBoth();
  cloudPass();
  CHECK(requests().size() == 4 && fieldOf(requests()[0], "n") == "1" && fieldOf(requests()[1], "n") == "2" && isOp(requests()[1], "development", "modify") &&
        fieldOf(requests()[2], "n") == "1" && fieldOf(requests()[3], "n") == "2", "two alerts waiting: the lower number first in each environment");
}

// Long uptime: an environment backing off is tried again once its wait is over, however long the hub has been up.
static void testEnvironmentsLongUptime() {
  cloudFirstStart();
  raiseAlert();
  hubhost::answer(400, "");
  hubhost::answer(200, OK_BODY);
  cloudPass();
  CHECK(cloudRun.fails[0] == 1 && alertsWaiting() == 1, "development failed once: it backs off");
  size_t before = requests().size();
  time_t wall = time(nullptr);
  host::advanceMs((1LL << 31) + 31000);
  host::setWallClock(wall + 31);                 // the board's clock moves on, the alert is not a week old
  hubhost::answer(200, OK_BODY);
  cloudPass();
  CHECK(requests().size() == before + 1 && alertsWaiting() == 0, "2^31 ms after its wait ran out: development tried again, the alert sent");
}

static void testNothingSent() {
  cloudFirstStart();
  raiseAlert();
  ckKeyOk = false;
  CHECK(cloudPass() == 30000 && requests().empty() && alertsWaiting() == 1, "no key: no connection, still queued, 30 s");
  cloudFirstStart();
  raiseAlert();
  hubhost::setIp("0.0.0.0");
  CHECK(cloudPass() == 30000 && requests().empty() && alertsWaiting() == 1, "no Wi-Fi: no connection, still queued, 30 s");
  cloudFirstStart(false);
  raiseAlert();
  CHECK(cloudPass() == 30000 && requests().empty() && alertsWaiting() == 1, "no clock: no connection, still queued, 30 s");

  const char *whats[3] = {"under 50 KB free", "a largest block under 12 KB", "an update on (cloudBusy)"};
  for (int i = 0; i < 3; i++) {
    cloudFirstStart();
    raiseAlert();
    if (i == 0) host::board().heapFree = 49999;
    if (i == 1) hubhost::setLargestBlock(11999);
    if (i == 2) otaFor = 1;
    uint32_t w = cloudPass();
    Alert *a = alertNumbered(1);
    char what[120];
    snprintf(what, sizeof what, "%s: no connection, waiting for memory, 60 s, nothing counted", whats[i]);
    CHECK(w == 60000 && requests().empty() && !strcmp(ckLastErr, "waiting for memory") && a && a->sent == 0 && a->unsure == 0 &&
          cloudRun.fails[0] == 0 && cloudRun.fails[1] == 0 && !cloudRun.wait[0].open(uptimeMs()) && !cloudRun.wait[1].open(uptimeMs()) && ckLastStatus == 0, what);
  }
  cloudFirstStart();
  raiseAlert();
  host::board().heapFree = 49999;
  hubhost::answer(200, OK_BODY);
  alertq[0].sent = 1;                            // development has it: production waits for memory
  CHECK(cloudPass() == 60000 && requests().empty(), "production short of memory: 60 s");
  host::board().heapFree = 180000;
  CHECK(cloudPass() == 30000 && requests().size() == 1 && isOp(requests()[0], "production", "modify") && alertsWaiting() == 0, "then sent");

  cloudFirstStart();
  CHECK(!infoHas("mem"), "before any send: no mem");
  raiseAlert();
  host::board().heapFree = 70000;
  host::board().heapMin = 60000;
  hubhost::duringRequest([] {                    // development's send: down to 30000, and less free after it
    host::board().heapMin = 30000;
    host::board().heapFree = 65000;
    hubhost::duringRequest([] { host::board().heapMin = 45000; });   // production's: down to 45000
  });
  okBoth();
  cloudPass();
  cJSON *j = cloudInfo();
  cJSON *mem = j ? cJSON_GetObjectItem(cJSON_GetObjectItem(j, "cloud"), "mem") : nullptr;
  CHECK(cJSON_GetArraySize(mem) == 3 && cJSON_GetArrayItem(mem, 0)->valueint == 65000 && cJSON_GetArrayItem(mem, 1)->valueint == 45000 &&
        cJSON_GetArrayItem(mem, 2)->valueint == 30000, "mem: the last send's free memory before and at its lowest, and the lowest of any");
  if (j) cJSON_Delete(j);
}

static void testCloudJson() {
  cloudFirstStart();
  raiseAlert();
  raiseAlert();
  CHECK(cloudInfo() != nullptr, "cloudJson parses as JSON inside {}");
  CHECK(infoNum("key") == 1 && infoNum("wait") == 2 && infoNum("st") == 0 && infoNum("okAt") == 0 && !infoHas("mem") && !infoHas("err"),
        "before any send: key, the count waiting, status 0, no mem, no err");
  hubhost::answer(400, "");
  hubhost::answer(400, "");
  cloudPass();
  CHECK(infoNum("st") == 400 && infoStr("err") == "production: HTTP 400" && infoHas("mem"), "after a failure: the status and err");
  host::advanceMs(30001);                      // 30 s (a next try is an odd ms)
  okBoth();
  okBoth();
  cloudPass();
  CHECK(infoNum("st") == 200 && infoNum("okAt") == T0 + 30 && !infoHas("err") && infoNum("wait") == 0, "after a success: okAt and no err");

  cloudFirstStart();
  raiseAlert();
  hubhost::answer(400, "{\"serverErrorCode\":\"BAD\\\"CODE\"}");
  hubhost::answer(400, "{\"serverErrorCode\":\"BAD\\\"CODE\"}");
  cloudPass();
  cJSON *j = cloudInfo();
  CHECK(j != nullptr, "an error code with a quote in it: JSON that parses");
  CHECK(infoStr("err") == "production: BAD\"CODE", "and the error comes back as iCloud gave it");
  if (j) cJSON_Delete(j);
}

// ---- what the hub tells a controller's Owners (hub_alerts.h)
static void ctrlAt(int c, const char *id, const char *name) {
  onLink(c, id);
  strlcpy(ctrls[c].name, name, sizeof ctrls[c].name);
  strlcpy(ctrls[c].b[0].name, "Left", sizeof ctrls[c].b[0].name);
  strlcpy(ctrls[c].b[1].name, "Middle", sizeof ctrls[c].b[1].name);
  strlcpy(ctrls[c].b[2].name, "Right", sizeof ctrls[c].b[2].name);
  ctrls[c].pct = 80;
  ctrls[c].low = 0;
}
static void push(int c, const char *json = "{}") {
  cJSON *j = cJSON_Parse(json);
  xSemaphoreTake(stateMx, portMAX_DELAY);
  alertsFromPush(c, j);
  xSemaphoreGive(stateMx);
  cJSON_Delete(j);
}
static const Alert *newest() {
  const Alert *n = nullptr;
  for (auto &a : alertq) if (a.used && (!n || a.n > n->n)) n = &a;
  return n;
}
static bool isAlert(const Alert *a, const char *kind, int port, const char *name, const char *detail, const uint8_t *topic = TOPIC) {
  return a && !strcmp(a->kind, kind) && a->port == port && !strcmp(a->name, name) && !strcmp(a->detail, detail) && !memcmp(a->topic, topic, 16);
}
static Memo memoInFlash(int i) {
  std::vector<uint8_t> b = host::flashBlob("hub", "amemo2");
  Memo m = {};
  if (b.size() == sizeof memos) memcpy(&m, b.data() + i * sizeof(Memo), sizeof m);
  return m;
}

static void testMemos() {
  cloudFirstStart();
  bool none = true;
  for (auto &m : memos) none = none && !m.id[0];
  CHECK(none, "empty flash: no memos");
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  Memo &m = memoOf(0);
  CHECK(&memoOf(0) == &m && !strcmp(m.id, "a0b1c2d3e4f5") && &m == &memos[0], "memoOf: the same memo for the same id, a free place");
  strlcpy(m.name, "Den", sizeof m.name);
  memcpy(m.topic, TOPIC, 16);
  memosSave();
  cloudStart();
  CHECK(!strcmp(memos[0].id, "a0b1c2d3e4f5") && !strcmp(memos[0].name, "Den") && !memcmp(memos[0].topic, TOPIC, 16), "saved, then a restart: back");
  Memo other[MAX_CTRL + 1] = {};
  strlcpy(other[0].id, "a0b1c2d3e4f5", 13);
  host::putFlashBlob("hub", "amemo2", other, sizeof other);
  cloudStart();
  CHECK(!memos[0].id[0], "an amemo2 record of another size: no memos");

  cloudFirstStart();
  const char *ids[4] = {"aaaaaaaaaaaa", "bbbbbbbbbbbb", "cccccccccccc", "dddddddddddd"};
  for (int c = 0; c < 4; c++) { ctrlAt(c, ids[c], "Room"); memoOf(c); }
  strlcpy(ctrls[2].s.id, "eeeeeeeeeeee", 13);    // a new controller where C was
  CHECK(&memoOf(2) == &memos[2] && !strcmp(memos[2].id, "eeeeeeeeeeee"), "no free place: the place of a controller the hub no longer has");
  CHECK(!strcmp(memos[0].id, ids[0]) && !strcmp(memos[1].id, ids[1]) && !strcmp(memos[3].id, ids[3]), "the others kept");
  strlcpy(memos[2].id, ids[0], 13);              // every place held by a controller the hub has
  strlcpy(ctrls[2].s.id, "ffffffffffff", 13);
  CHECK(&memoOf(2) == &memos[2] && !strcmp(memos[2].id, "ffffffffffff"), "every place held by a known controller: its own number");
}

static void testFromPush() {
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(0).topic, TOPIC, 16);
  ctrls[0].pct = 19;
  push(0);
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "batt-low", 9, "Den", "19"), "Battery level 19 % with the topic known: one batt-low, the room's name, 19");
  CHECK(!strcmp(memoInFlash(0).name, "Den") && memoInFlash(0).r.batt == 1, "the memo saved");
  push(0);
  CHECK(alertsWaiting() == 1, "the same push again: none");
  ctrls[0].pct = 9;
  push(0);
  CHECK(alertsWaiting() == 2 && isAlert(newest(), "batt-crit", 9, "Den", "9"), "then 9 %: batt-crit");
  ctrls[0].low = 1;
  push(0);
  CHECK(alertsWaiting() == 3 && isAlert(newest(), "batt-dead", 9, "Den", "9"), "then too low to move: batt-dead");
  ctrls[0].low = 0; ctrls[0].pct = 25;
  push(0);
  ctrls[0].pct = 19;
  push(0);
  CHECK(alertsWaiting() == 4 && isAlert(newest(), "batt-low", 9, "Den", "19"), "back at 25 %, then 19 %: batt-low again");
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(0).topic, TOPIC, 16);
  ctrls[0].pct = 9;
  push(0);
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "batt-crit", 9, "Den", "9"), "from fine straight to 9 %: only batt-crit");

  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  ctrls[0].pct = 19;
  push(0);
  CHECK(alertsWaiting() == 0 && memoOf(0).r.batt == 0, "no topic yet: no alert, nothing kept as told");
  memcpy(memoOf(0).topic, TOPIC, 16);
  push(0);
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "batt-low", 9, "Den", "19"), "once the topic is known the next push tells");

  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(0).topic, TOPIC, 16);
  push(0, "{\"b\":[{\"st\":2},{\"st\":0},{\"st\":1}],\"bn\":5}");
  CHECK(alertsWaiting() == 0 && memoInFlash(0).r.stBase == 1, "stalls: the first push only learns the counts");
  push(0, "{\"b\":[{\"st\":2},{\"st\":1},{\"st\":1}],\"bn\":5}");
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "stall", 1, "Den", "Middle"), "a count that went up: one stall for that blind, with its name");
  push(0, "{\"b\":[{\"st\":2},{\"st\":1},{\"st\":1}],\"bn\":5}");
  CHECK(alertsWaiting() == 1, "the same count again: none");
  push(0, "{\"b\":[{\"st\":0},{\"st\":0},{\"st\":0}],\"bn\":6}");
  CHECK(alertsWaiting() == 1, "a new start of the controller: none");
  push(0, "{\"b\":[{\"st\":1},{\"st\":0},{\"st\":0}],\"bn\":6}");
  CHECK(alertsWaiting() == 2 && isAlert(newest(), "stall", 0, "Den", "Left"), "a new start counts from 0");
  push(0, "{\"b\":[{\"x\":1},{},{}],\"bn\":6}");
  push(0, "{\"b\":[{\"st\":5},{\"st\":5},{\"st\":5}]}");
  CHECK(alertsWaiting() == 2, "a push with no stall counts (an older controller): none");
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  push(0, "{\"b\":[{\"st\":0},{\"st\":0},{\"st\":0}],\"bn\":5}");
  push(0, "{\"b\":[{\"st\":1},{\"st\":0},{\"st\":0}],\"bn\":5}");
  CHECK(alertsWaiting() == 0, "a stall while the topic is not known yet: stays untold");

  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(0).topic, TOPIC, 16);
  memoOf(0).r.silent = 1;
  push(0);
  CHECK(memoOf(0).r.silent == 0 && memoInFlash(0).r.silent == 0 && memoInFlash(0).id[0] && alertsWaiting() == 0, "a controller told silent, then a push: the memo cleared and saved, no alert");
  CHECK(host::lastLog() == "I hub: a0b1c2d3e4f5 heard again", "the log says it is heard again");
  strlcpy(ctrls[0].name, "Kitchen", sizeof ctrls[0].name);
  push(0);
  CHECK(!strcmp(memoOf(0).name, "Kitchen") && !strcmp(memoInFlash(0).name, "Kitchen"), "a new room name: kept in the memo and saved");
}

static void care() {
  alertsCare();
  CHECK(!host::held(stateMx), "alertsCare: stateMx free after");
}
static void testCare() {
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  saveCtrls();
  memcpy(memoOf(0).topic, TOPIC, 16);
  strlcpy(memoOf(0).name, "Den", sizeof memoOf(0).name);
  memosSave();
  host::advanceMs(1000);
  ctrls[0].seen = ms();
  host::advanceMs(ALERT_SILENT_MS);
  care();
  CHECK(alertsWaiting() == 0, "not heard for 25 minutes exactly: none");
  host::advanceMs(1000);
  care();
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "silent", 9, "Den", ""), "not heard for 25 minutes and a second: one silent");
  CHECK(memoInFlash(0).r.silent == 1, "kept as told in flash");
  care();
  CHECK(alertsWaiting() == 1, "a second round: none");

  cloudStart();                                  // a restart: the controller's own name is not known yet
  memoOf(0).r.silent = 0;
  memset(alertq, 0, sizeof alertq);
  CHECK(!strcmp(ctrls[0].name, "Blinds"), "after a restart: the controller is Blinds until heard");
  host::advanceMs(ALERT_SILENT_MS + 1000);
  care();
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "silent", 9, "Den", ""), "after a restart, never heard: silent with the name from the memo");

  struct Not { int what; const char *text; };
  const Not nots[3] = {{0, "none while that controller is being updated"}, {1, "none while the hub's key on it is not in"}, {2, "none with no topic"}};
  for (const Not &n : nots) {
    cloudFirstStart();
    ctrlAt(0, "a0b1c2d3e4f5", "Den");
    memcpy(memoOf(0).topic, TOPIC, 16);
    if (n.what == 0) otaFor = 0;
    if (n.what == 1) ctrls[0].s.keyState = KEY_ASKED;
    if (n.what == 2) memset(memoOf(0).topic, 0, 16);
    host::advanceMs(ALERT_SILENT_MS + 1000);
    ctrlAnswer = "{}";
    care();
    CHECK(alertsWaiting() == 0, n.text);
  }

  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  host::advanceMs(100000);
  ctrls[0].seen = ms() - 59000;
  ctrlAnswer = "{\"topic\":\"0102030405060708090a0b0c0d0e0f10\"}";
  care();
  CHECK(ctrlCalls == 1 && ctrlGot == "/api/s" && ctrlSlot == 0 && ctrlLockFree, "heard in the last minute with no topic: one /api/s, stateMx free during it");
  CHECK(!memcmp(memoOf(0).topic, TOPIC, 16) && !memcmp(memoInFlash(0).topic, TOPIC, 16), "the topic in the answer: kept in flash");
  CHECK(host::lastLog() == "I hub: a0b1c2d3e4f5: alert topic known", "the log says so");
  care();
  CHECK(ctrlCalls == 1, "known: not asked again");

  const char *bad[3] = {"not json", "{\"ok\":1}", "{\"topic\":\"0102\"}"};
  for (const char *b : bad) {
    cloudFirstStart();
    ctrlAt(0, "a0b1c2d3e4f5", "Den");
    host::advanceMs(100000);
    ctrls[0].seen = ms();
    ctrlAnswer = b;
    care();
    bool none = true;
    for (auto v : memoOf(0).topic) none = none && !v;
    CHECK(ctrlCalls == 1 && none, "an answer that is not JSON, has no topic or a short one: nothing kept");
    host::advanceMs(599000);
    ctrls[0].seen = ms();
    care();
    CHECK(ctrlCalls == 1, "not asked again inside 10 minutes");
    host::advanceMs(1002);
    ctrls[0].seen = ms();
    care();
    CHECK(ctrlCalls == 2, "asked again after 10 minutes");
  }
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  host::advanceMs(100000);
  ctrls[0].seen = ms() - 60000;
  care();
  ctrls[0].seen = 0;
  care();
  CHECK(ctrlCalls == 0, "not heard in the last minute: not asked");

  // Long uptime (issue #311): an ask 2^32 ms + 1 s ago is not "just asked". The old 32-bit time (ms | 1) read it so.
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  host::advanceMs(100000);
  ctrls[0].seen = ms();
  ctrlAnswer = "not json";
  care();
  CHECK(ctrlCalls == 1, "no topic: asked once");
  host::advanceMs((1LL << 32) + 1000);
  ctrls[0].seen = ms();
  care();
  CHECK(ctrlCalls == 2, "2^32 ms + 1 s later the controller checks in: asked again at once");
}

static void testUpdates() {
  cloudFirstStart();
  ctrlAt(1, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(1).topic, TOPIC, 16);
  alertUpdateFailed(1, "bad signature");
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "update", 9, "Den", "bad signature"), "alertUpdateFailed: one update with the room's name and the reason");
  CHECK(!host::held(stateMx), "stateMx free after");
  ctrlAt(2, "0011223344ff", "Hall");
  alertUpdateFailed(2, "no answer");
  CHECK(alertsWaiting() == 1, "with no topic nothing is queued");

  host::Slots keep = host::slots();
  cloudFirstStart();
  alertHubUpdate();
  CHECK(alertsWaiting() == 0 && !host::flashHas("hub", "badver"), "no failed slot: none");
  host::slots().otherFailed = true;
  host::slots().otherHasFirmware = false;
  alertHubUpdate();
  CHECK(alertsWaiting() == 0 && !host::flashHas("hub", "badver"), "a failed slot that cannot be read: none");
  host::slots().otherHasFirmware = true;
  strlcpy(host::slots().otherVersion, "3.0.1", sizeof host::slots().otherVersion);
  alertHubUpdate();
  CHECK(alertsWaiting() == 0 && host::flashStr("hub", "badver") == "3.0.1", "a failed version with nothing kept yet: kept, no alert");
  strlcpy(host::slots().otherVersion, "3.0.2", sizeof host::slots().otherVersion);
  cloudStart();
  alertHubUpdate();
  CHECK(alertsWaiting() == 1 && isAlert(newest(), "hub-update", 9, "Tilt Hub", "3.0.2", htopic), "a new failed version: one hub-update on the hub's own topic");
  CHECK(host::flashStr("hub", "badver") == "3.0.2", "kept");
  cloudStart();
  alertHubUpdate();
  CHECK(alertsWaiting() == 1, "the same version at the next start: none");
  host::slots() = keep;
}

// The README's table: each alert kind, raised the way the hub raises it, reaches the fake iCloud once per environment.
static void testEveryKind() {
  host::Slots keep = host::slots();
  host::wipeFlash();
  host::putFlashStr("hub", "badver", "3.0.1");
  cloudStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  memcpy(memoOf(0).topic, TOPIC, 16);
  ctrls[0].seen = 1;
  push(0, "{\"b\":[{\"st\":0},{\"st\":0},{\"st\":0}],\"bn\":5}");
  push(0, "{\"b\":[{\"st\":1},{\"st\":0},{\"st\":0}],\"bn\":5}");
  ctrls[0].pct = 19; push(0);
  ctrls[0].pct = 9; push(0);
  ctrls[0].low = 1; push(0);
  host::advanceMs(ALERT_SILENT_MS + 1000);
  alertsCare();
  alertUpdateFailed(0, "bad signature");
  host::slots().otherFailed = true; host::slots().otherHasFirmware = true;
  strlcpy(host::slots().otherVersion, "3.0.2", sizeof host::slots().otherVersion);
  alertHubUpdate();
  alertRaise(htopic, "test", 9, "Tilt Hub");     // as /api/testalert does it
  for (int i = 0; i < 8; i++) okBoth();
  cloudPass();
  const char *kinds[8] = {"stall", "silent", "batt-low", "batt-crit", "batt-dead", "update", "hub-update", "test"};
  for (const char *k : kinds) {
    int dev = 0, prod = 0;
    for (auto &r : requests()) {
      if (fieldOf(r, "kind") != k) continue;
      dev += isOp(r, "development", "modify");
      prod += isOp(r, "production", "modify");
    }
    char what[80];
    snprintf(what, sizeof what, "%s: sent once to each environment", k);
    CHECK(dev == 1 && prod == 1, what);
  }
  CHECK(requests().size() == 16 && alertsWaiting() == 0, "eight kinds, sixteen requests, none left waiting");
  host::slots() = keep;
}

// ---- Apple Home (hub_matter.h)
// A start with Matter up, the controllers' memory as app_main sets it.
static void homeStart() {
  firstStart();
  for (auto &k : ctrls) notHeardYet(k);
  moves = xQueueCreate(8, sizeof(Move));
  matterUp = true;
  host::advanceMs(1000);
}
// Controller c, heard just now and on the link (onLink): `blinds` blinds set up at tilt 50, one tile for all (sep 0) or one per blind (sep 1).
static Ctrl &plugIn(int c, const char *id, int sep, int blinds) {
  Ctrl &k = ctrls[c];
  onLink(c, id);
  k.s.sep = (uint8_t)sep;
  k.sep = sep;
  strlcpy(k.name, "Den", sizeof k.name);
  for (int p = 0; p < blinds; p++) { snprintf(k.b[p].name, sizeof k.b[p].name, "Blind %d", p + 1); k.b[p].ok = 1; k.b[p].tilt = 50; }
  k.pct = 80;
  k.seen = ms();
  return k;
}
static void show(int c) { homeShow(c); runMatter(); }
static Saved flashSaved(int c) {
  Saved all[MAX_CTRL] = {};
  std::vector<uint8_t> b = host::flashBlob("hub", "ctrls");
  if (b.size() == sizeof all) memcpy(all, b.data(), sizeof all);
  return all[c];
}

static void testTileMade() {
  homeStart();
  Ctrl &k = plugIn(1, "a0b1c2d3e4f5", 0, 2);
  matterUp = false;
  homeShow(1);
  CHECK(fm().work.empty(), "Matter not running: nothing for Home");
  matterUp = true;
  show(1);
  uint16_t ep = k.s.ep[0];
  CHECK(ep && fm().tiles.size() == 1 && !k.s.ep[1] && !k.s.ep[2], "one tile for all: one Window covering");
  const Tile &t = fm().tiles[ep];
  CHECK(t.label == "Den" && t.uid == "a0b1c2d3e4f5-0", "one tile for all: named as the controller, its unique id ends in 0");
  CHECK(t.reachable && t.lift == 5000 && t.target == 5000 && t.op == 0, "a new tile shows the tilt as lift, at rest: Target the same, still");
  CHECK(t.half == 160 && t.level == 0, "the Battery level in half percents, and OK");
  CHECK(flashSaved(1).ep[0] == ep, "a new tile: its endpoint is saved");
  CHECK(!uxQueueMessagesWaiting(moves), "the Target the hub set itself is not a move");
  CHECK(!host::held(stateMx), "the state lock is free again");
  show(1);
  CHECK(fm().tiles[ep].lifts == 1, "the same tilt again: the lift is not sent again");
  k.b[0].tilt = 70;                              // the two blinds: 70 and 50, so 60
  show(1);
  CHECK(fm().tiles[ep].lift == 6000 && fm().tiles[ep].lifts == 2, "a change of 1 % or more: the lift is sent");
  k.b[0].mov = 1; k.b[0].tgt = 90; k.b[0].tilt = 80;
  show(1);
  CHECK(fm().tiles[ep].lift == 6500 && fm().tiles[ep].target == 6000, "moving: the lift sent as it is, the Target kept");
  CHECK(fm().tiles[ep].op == 10, "moving to close: OperationalStatus says closing");
  host::advanceMs(1500000);
  show(1);
  CHECK(!fm().tiles[ep].reachable, "not heard for 25 minutes: not responding");
  k.pct = -1;
  fm().tiles[ep].half = -1;
  show(1);
  CHECK(fm().tiles[ep].half == -1, "no Battery level said: none sent");
}

static void testTileKeptAndGone() {
  homeStart();
  Ctrl &k = plugIn(0, "a0b1c2d3e4f5", 0, 2);
  show(0);
  uint16_t ep = k.s.ep[0];
  k.b[0].ok = k.b[1].ok = 0;                     // both unplugged, or not set up for a while
  show(0);
  CHECK(k.s.ep[0] == ep && fm().tiles.count(ep) && fm().dropped.empty(), "a blind unplugged: its tile stays");
  k.b[0].hid = k.b[1].hid = 1;
  for (int p = 2; p < PORTS; p++) k.b[p].hid = 1;
  show(0);
  CHECK(!k.s.ep[0] && !fm().tiles.count(ep) && fm().dropped.size() == 1 && fm().dropped[0] == ep, "every blind hidden: the tile goes");
  CHECK(flashSaved(0).ep[0] == 0 && k.tileLift[0] == -1 && k.tileOp[0] == -1 && !k.tileLabel[0][0], "a tile gone: saved, and what it showed forgotten");
  CHECK(host::lastLog().find("Home tile") != std::string::npos, "a tile gone: logged");
}

static void testNoTileYet() {
  homeStart();
  Ctrl &k = plugIn(0, "a0b1c2d3e4f5", 0, 2);
  k.sep = -1;                                    // its tile setting not heard yet
  show(0);
  CHECK(fm().tiles.empty(), "the tile setting not heard: no tile");
  k.sep = 0;
  k.b[0].ok = k.b[1].ok = 0;
  show(0);
  CHECK(fm().tiles.empty() && !k.s.ep[0], "no blind set up: no tile made");
  k.b[0].ok = 1;
  fm().makeFails = true;
  show(0);
  CHECK(!k.s.ep[0] && !host::flashHas("hub", "ctrls"), "a tile that cannot be made: none kept, nothing saved");
}

static void testOnePerBlind() {
  homeStart();
  Ctrl &k = plugIn(2, "0011223344ff", 0, 3);
  show(2);
  uint16_t all = k.s.ep[0];
  k.sep = 1;                                     // the owner turned on one tile per blind
  k.b[1].hid = 1;
  show(2);
  CHECK(fm().dropped.size() == 1 && fm().dropped[0] == all, "one per blind turned on: the tile for all goes");
  CHECK(k.s.sep == 1 && flashSaved(2).sep == 1, "one per blind: kept, and saved");
  CHECK(k.s.ep[0] && !k.s.ep[1] && k.s.ep[2] && fm().tiles.size() == 2, "one per blind: a tile for each shown blind");
  CHECK(fm().tiles[k.s.ep[0]].label == "Blind 1" && fm().tiles[k.s.ep[2]].uid == "0011223344ff-3", "one per blind: named as the blind, its unique id its port");
  uint16_t first = k.s.ep[0];
  k.sep = 0;
  show(2);
  CHECK(!fm().tiles.count(first) && k.s.ep[0] && k.s.ep[0] != first && fm().tiles.size() == 1, "one per blind turned off: the tiles start again, one for all");
}

// A Port the controller's board does not have ("there" in its push, #386): never a tile, and a tile that stands for it
// alone goes at the next push.
static void testTilesForPortsThere() {
  homeStart();
  CHECK(ctrls[0].there == 7, "a place not heard yet: every Port there");
  Ctrl &k = plugIn(0, "a0b1c2d3e4f5", 1, 3);
  show(0);
  uint16_t ep[3] = {k.s.ep[0], k.s.ep[1], k.s.ep[2]};
  CHECK(ep[0] && ep[1] && ep[2] && fm().tiles.size() == 3 && fm().dropped.empty(), "every Port there, one tile per blind: three tiles, as before");
  k.there = 1;
  k.sep = -1;                                    // a hub start: the controller's first push not heard yet
  show(0);
  CHECK(fm().tiles.size() == 3 && fm().dropped.empty(), "before the first push after a start: nothing dropped");
  k.sep = 1;
  show(0);
  CHECK((fm().dropped == std::vector<uint16_t>{ep[1], ep[2]}) && k.s.ep[0] == ep[0] && !k.s.ep[1] && !k.s.ep[2] && fm().tiles.size() == 1,
        "a push with Port 1 only: the tiles of Ports 2 and 3 go, Port 1's stays");
  Saved sv = flashSaved(0);
  CHECK(sv.ep[0] == ep[0] && !sv.ep[1] && !sv.ep[2], "the tiles left are saved");
  uint8_t mark = 0x5a;
  host::putFlashBlob("hub", "ctrls", &mark, 1);
  show(0);
  CHECK(host::flashBlob("hub", "ctrls") == std::vector<uint8_t>{0x5a} && fm().dropped.size() == 2, "the next push: nothing dropped or saved again");

  homeStart();
  Ctrl &one = plugIn(0, "a0b1c2d3e4f5", 1, 3);  // blind 2's entry says ok 1, but the board has Port 1 only
  one.there = 1;
  show(0);
  show(0);
  CHECK(fm().tiles.size() == 1 && one.s.ep[0] && !one.s.ep[1] && !one.s.ep[2] && fm().dropped.empty(), "Port 1 only from the start: only one tile is ever made");

  homeStart();
  Ctrl &all = plugIn(0, "a0b1c2d3e4f5", 0, 3);
  show(0);
  uint16_t ep0 = all.s.ep[0];
  all.there = 1;
  all.b[0].hid = 1;
  show(0);
  CHECK(ep0 && !all.s.ep[0] && fm().dropped == std::vector<uint16_t>{ep0}, "one tile for all, Port 1 hidden, Ports 2 and 3 not there: the tile goes");
}

static void testRenamed() {
  homeStart();
  Ctrl &k = plugIn(0, "a0b1c2d3e4f5", 0, 1);
  show(0);
  uint16_t ep = k.s.ep[0];
  CHECK(!fm().tiles[ep].labels, "a new tile: named as it is made");
  strlcpy(k.name, "Kitchen", sizeof k.name);
  show(0);
  CHECK(fm().tiles[ep].label == "Kitchen" && fm().tiles[ep].labels == 1, "renamed in the app: the tile's name follows");
  show(0);
  CHECK(fm().tiles[ep].labels == 1, "the same name again: not sent again");
  k.name[0] = 0;
  k.s.ep[0] = 0;
  fm().tiles.clear();
  show(0);
  CHECK(fm().tiles[k.s.ep[0]].label == "Blinds", "no name: Blinds");
}

static void testTilesBack() {
  homeStart();
  plugIn(0, "a0b1c2d3e4f5", 1, 2);
  plugIn(3, "0011223344ff", 0, 1);
  ctrls[0].s.ep[0] = 4; ctrls[0].s.ep[1] = 5;
  ctrls[3].s.ep[0] = 9;
  fm().resumeFails = 5;
  fm().hs.push_back({1, 4996, 0x1122334455667788ULL, "Home"});
  matterChip().onMatter(tilesBack, 0);
  runMatter();
  CHECK(inHome, "after a start: in a home if Matter has one");
  CHECK(fm().tiles.count(4) && fm().tiles.count(9) && fm().tiles[4].label == "Blinds", "after a start: the tiles come back at their endpoints, named Blinds until heard");
  CHECK(ctrls[0].s.ep[1] == 0 && !fm().tiles.count(5), "a tile that cannot come back: forgotten");
  CHECK(host::lastLog().find("could not come back") != std::string::npos, "a tile that cannot come back: logged");
  CHECK(!host::held(stateMx), "after a start: the state lock is free again");
}

static void testHomeAsks() {
  homeStart();
  Ctrl &k = plugIn(1, "a0b1c2d3e4f5", 0, 2);
  show(1);
  uint16_t ep = k.s.ep[0];
  CHECK(!movePass(0), "no ask from Home: no move");
  ctrlAnswer = "{\"ok\":1}";
  homeAsked(ep, 10000);
  CHECK(movePass(0) && ctrlSlot == 1 && ctrlGot == "/api/home?b=all&lift=10000", "Home asks one tile for all: a move of all the blinds");
  CHECK(host::lastLog().find("{\"ok\":1}") != std::string::npos, "a move: logged with the controller's answer");
  homeAsked(ep, HOME_LIFT_NULL);
  homeAsked(ep + 40, 2000);
  CHECK(!uxQueueMessagesWaiting(moves), "a null Target, or an endpoint that is no tile: no move");
  k.b[0].mov = 1;                                // moving, and Home asks for where it is: Home's "stop"
  homeAsked(ep, 5050);
  ctrlAnswer.clear();
  CHECK(movePass(0) && ctrlGot == "/api/stop", "Home's stop is a stop");
  CHECK(host::lastLog().find("no answer") != std::string::npos, "no answer from the controller: logged");
  homeAsked(ep, 9000);
  CHECK(movePass(0) && ctrlGot == "/api/home?b=all&lift=9000", "moving, and Home asks for somewhere else: a move");
  k.b[0].mov = 0;
  homeAsked(ep, 5050);
  CHECK(movePass(0) && ctrlGot == "/api/home?b=all&lift=5050", "at rest, Home asks for where it is: a move, not a stop");
  homeStart();
  Ctrl &j = plugIn(0, "0011223344ff", 1, 3);
  show(0);
  homeAsked(j.s.ep[2], 3000);
  CHECK(movePass(0) && ctrlSlot == 0 && ctrlGot == "/api/home?b=2&lift=3000", "one per blind: a move of that blind");
}

static void testHomeCode() {
  firstStart();
  host::queueRandom({0, 0, 0, 0});               // a pin of 0: not a Matter code, drawn again
  homeCodeBegin();
  CHECK(!hubhost::hubBoard().randomSourceOn, "the random source is off again after the draw");
  CHECK(homeCode.magic == HOME_CODE_MAGIC && setupPinValid(homeCode.pin) && homeCode.disc <= 0xFFF && homeCode.iter == 1000, "a first start: a new Apple Home code by Matter's rules");
  CHECK(fm().verifiers == 1 && fm().providers == 1, "a first start: its verifier made, and Matter takes it");
  std::vector<uint8_t> kept = host::flashBlob("hub", "homecode");
  CHECK(kept.size() == sizeof homeCode && !memcmp(kept.data(), &homeCode, sizeof homeCode), "a first start: the code is kept in flash");
  CHECK(homeManual.size() == 13 && homeManual[4] == '-' && homeManual[8] == '-' && homeQr == "MT:" + std::to_string(homeCode.pin) + "-B", "the code to type, dashed, and its QR text (Bluetooth)");
  HomeCode first = homeCode;
  start();
  homeCode = HomeCode();
  homeCodeBegin();
  CHECK(!memcmp(&homeCode, &first, sizeof first) && fm().verifiers == 0, "a second start: the same code, none made");
  host::putFlashBlob("hub", "homecode", &first, sizeof first - 1);
  start();
  homeCodeBegin();
  CHECK(homeCode.pin != first.pin && fm().verifiers == 1, "a code in flash of another size: a new one");
  host::wipeFlash();
  start();
  homeCode = HomeCode();
  fm().verifierFails = true;
  fm().textFails = true;
  homeCodeBegin();
  CHECK(!host::flashHas("hub", "homecode") && homeCode.magic != HOME_CODE_MAGIC, "no verifier: nothing kept");
  CHECK(homeManual.empty() && homeQr.empty(), "no code text: none given");
}

static void testHomesJson() {
  homeStart();
  matterUp = false;
  CHECK(homesJson() == "\"homes\":[],\"home\":0", "Matter not running: no homes");
  inHome = true;
  CHECK(homesJson() == "\"homes\":[],\"home\":1", "Matter not running: in a home as last known");
  matterUp = true;
  fm().hs.push_back({1, 4996, 0x1122334455667788ULL, "Ho\"me\\\x01 \xc3\xa9"});
  fm().hs.push_back({2, 4937, 0xABCULL, ""});
  std::string j = homesJson();
  CHECK(j == "\"homes\":[{\"i\":1,\"vendor\":4996,\"node\":\"1122334455667788\",\"label\":\"Home \"},{\"i\":2,\"vendor\":4937,\"node\":\"0000000000000ABC\",\"label\":\"\"}],\"home\":1",
        "the homes: each one's number, maker, node and label in plain ASCII");
  cJSON *o = cJSON_Parse(("{" + j + "}").c_str());
  CHECK(o != nullptr, "the homes: good JSON");
  if (o) cJSON_Delete(o);
  fm().hs.clear();
  CHECK(homesJson() == "\"homes\":[],\"home\":0" && !inHome, "no home left: not in a home");
}

static void testMatterEvents() {
  homeStart();
  onHomeAdded();
  CHECK(inHome, "added to a home: in a home");
  onMatterThread(onHomeRemoved);
  CHECK(!inHome, "its last home gone: not in a home");
  fm().hs.push_back({1, 4996, 1, "Home"});
  onMatterThread(onHomeRemoved);
  CHECK(inHome, "a home gone, another kept: still in a home");
  hubhost::setIp("0.0.0.0");
  onWifiUp();
  CHECK(!hubhost::service("Tilt Hub._tilthub._tcp"), "no address yet: the hub is not announced");
  hubhost::setIp("10.0.0.5");
  plugIn(0, "a0b1c2d3e4f5", 0, 1);
  plugIn(2, "0011223344ff", 0, 1).addrOk = false;
  ctrls[0].announced = ctrls[2].announced = true;
  ctrls[1].addrOk = true;                        // not in use
  onWifiUp();
  const hubhost::Service *s = hubhost::service("Tilt Hub._tilthub._tcp");
  CHECK(s && s->port == 80 && s->txt.at("ip") == "10.0.0.5" && s->txt.at("id") == hubId() && s->txt.at("owned") == "0", "on Wi-Fi: the hub announced, with its address and id, no owner yet");
  CHECK(announcedOnes() == std::vector<int>{0}, "on Wi-Fi: each controller in use with an address is announced again");
  CHECK(!ctrls[2].announced, "on Wi-Fi: every controller to be announced again");
  CHECK(host::lastLog().find("10.0.0.5") != std::string::npos, "on Wi-Fi: logged");
  onWifiUp();
  s = hubhost::service("Tilt Hub._tilthub._tcp");
  CHECK(s && s->adds == 1 && s->sets == 1, "on Wi-Fi again: its text set, not added twice");
}

static void testWindowCare() {
  homeStart();
  matterUp = false;
  homeWindowCare();
  CHECK(fm().work.empty(), "Matter not running: no window");
  matterUp = true;
  homeWindowCare();
  runMatter();
  CHECK(fm().open && fm().opens == 1, "a new hub in its first 15 minutes: the window opens");
  CHECK(host::lastLog().find("open again") != std::string::npos, "the window opened: logged");
  homeWindowCare();
  runMatter();
  CHECK(fm().opens == 1, "the window open: not opened again");
  fm().open = false;
  fm().hs.push_back({1, 4996, 1, "Home"});
  homeWindowCare();
  runMatter();
  CHECK(!fm().open, "in a home: the automatic window stays shut");
  fm().hs.clear();
  host::advanceMs(900000);
  homeWindowCare();
  CHECK(fm().work.empty(), "after 15 minutes: no automatic window");
  homeWindow.openFor(uptimeMs(), 60000);
  homeWindowCare();
  runMatter();
  CHECK(fm().open, "the owner asked within 15 minutes: the window opens again");
}

// Long uptime (issue #234): the automatic window is for a hub's first 15 minutes and 15 minutes after the owner asks,
// however long it has been up. The old 32-bit compare read "never asked" as asked from day 24.9 to day 49.7.
static void testWindowCareLongUptime() {
  const int64_t B31 = 1LL << 31, B32 = 1LL << 32;
  homeStart();
  host::advanceMs(B31 + 1000 - host::nowUs() / 1000);
  homeWindowCare();
  CHECK(fm().work.empty(), "in no home, never asked, 2^31 ms + 1 s up: no automatic window");
  host::advanceMs(B32 + 1000 - host::nowUs() / 1000);
  homeWindowCare();
  CHECK(fm().work.empty(), "in no home, never asked, 2^32 ms + 1 s up: no automatic window");
  homeCodeJson();
  runMatter();
  fm().open = false;
  homeWindowCare();
  runMatter();
  CHECK(fm().open, "/api/homecode: the window kept open");
  fm().open = false;
  host::advanceMs(900000 + B31);
  homeWindowCare();
  CHECK(fm().work.empty(), "/api/homecode, then 15 minutes + 2^31 ms: no automatic window");

  // A one-time code that ran out 2^31 ms ago: not taken for one still good.
  homeStart();
  homeManual = "1234-567-8901"; homeQr = "MT:HUB";
  fm().hs.push_back({1, 4996, 1, "Home"});
  std::string code = field(shareCodeJson(), "code");
  int closes = fm().closes;
  host::advanceMs(900000 + B31);
  homeCodeJson();
  CHECK(fm().closes == closes, "a one-time code, then 15 minutes + 2^31 ms: /api/homecode does not close the open window for it");
  fm().shareOpen = true;
  std::string j = shareCodeJson();
  CHECK(field(j, "code") != code && fm().shareOpens == 2 && numField(j, "mins") == 15, "and the next ask makes a new code, not the old one");
}

static void testHomeCodeAsk() {
  homeStart();
  homeManual = "1234-567-8901"; homeQr = "MT:HUB";
  matterUp = false;
  std::string j = homeCodeJson();
  CHECK(field(j, "code") == "1234-567-8901" && field(j, "qr") == "MT:HUB" && !fm().opens && !homeWindow.open(uptimeMs()), "Matter not running: the code, no window");
  matterUp = true;
  j = homeCodeJson();
  CHECK(numField(j, "ok") == 1 && field(j, "code") == "1234-567-8901" && numField(j, "home") == 0, "/api/homecode: the hub's own code and its homes");
  CHECK(fm().open && fm().opens == 1 && homeWindow.left(uptimeMs()) == 900000, "/api/homecode: the window opens for 15 minutes");
  CHECK(!fm().locked, "/api/homecode: the Matter lock is free again");
  homeCodeJson();
  CHECK(fm().opens == 1 && !fm().closes, "the window open for the hub's code: kept");
  fm().shareOpen = true;
  shareWindow.openFor(uptimeMs(), 600000);
  homeCodeJson();
  CHECK(fm().closes == 1 && fm().opens == 2 && !fm().shareOpen && !shareWindow.open(uptimeMs()), "a window open for a one-time code: swapped for one that takes the hub's own");
  homeWindow.close();
  fm().armed = true;
  CHECK(homeCodeJson() == BUSY_JSON && fm().closes == 1 && fm().opens == 2 && !homeWindow.open(uptimeMs()), "a home app adding the hub: busy, no window opened or closed");
}

static void testShareCode() {
  homeStart();
  homeManual = "1234-567-8901"; homeQr = "MT:HUB";
  matterUp = false;
  CHECK(field(shareCodeJson(), "err").find("not running") != std::string::npos, "Matter not running: no code");
  matterUp = true;
  std::string j = shareCodeJson();
  CHECK(field(j, "code") == "1234-567-8901" && numField(j, "first") == 1 && numField(j, "mins") == 15, "in no home: the hub's own code, for 15 minutes");
  CHECK(!fm().open && fm().work.size() == 1, "in no home: the window opens on the Matter thread");
  runMatter();
  CHECK(fm().open && fm().opens == 1 && homeWindow.left(uptimeMs()) == 900000, "in no home: the window open");
  fm().open = false;
  fm().hs.push_back({1, 4996, 1, "Home"});
  host::queueRandom({0, 0, 0, 0});               // a pin of 0: drawn again
  j = shareCodeJson();
  std::string code = field(j, "code");
  CHECK(numField(j, "ok") == 1 && code.size() == 13 && code != "1234-567-8901" && numField(j, "mins") == 15 && numField(j, "home") == 1, "in a home: a one-time code for 15 minutes");
  CHECK(fm().shareOpen && fm().shareOpens == 1 && fm().closes == 1 && fm().verifiers == 1, "in a home: the old window closed, one for the one-time code opened");
  char disc[8];
  snprintf(disc, sizeof disc, "%04u", (unsigned)fm().shareDisc);
  CHECK(code.substr(0, 4) == disc && field(j, "qr").find("-N") != std::string::npos, "the one-time code: its window's discriminator, over Wi-Fi only");
  CHECK(!fm().locked, "a one-time code: the Matter lock is free again");
  host::advanceMs(300000);
  j = shareCodeJson();
  CHECK(field(j, "code") == code && numField(j, "mins") == 10 && fm().shareOpens == 1, "a second ask inside its 15 minutes: the same code");
  fm().armed = true;
  j = shareCodeJson();
  CHECK(field(j, "code") == code && fm().closes == 1, "a home app adding the hub, the code still good: the same code, the window kept");
  fm().armed = false;
  host::advanceMs(560000);                       // under a minute left: a new one
  j = shareCodeJson();
  CHECK(field(j, "code") != code && fm().shareOpens == 2 && numField(j, "mins") == 15, "under a minute left: a new code");
  host::advanceMs(1000000);
  fm().armed = true;
  CHECK(shareCodeJson() == BUSY_JSON && fm().shareOpens == 2 && fm().closes == 2, "a home app adding the hub, no code good: busy, no window opened or closed");
  fm().armed = false;
  fm().duringVerifier = [] { fm().armed = true; };
  CHECK(shareCodeJson() == BUSY_JSON && fm().closes == 2 && !fm().locked, "a home app began adding the hub just now: busy, the window kept");
  fm().armed = false;
  fm().verifierFails = true;
  CHECK(field(shareCodeJson(), "err") == "could not make a code", "no verifier: no code");
  fm().verifierFails = false;
  fm().shareFails = true;
  CHECK(field(shareCodeJson(), "err") == "the hub could not open pairing" && !fm().locked, "the window does not open: said so");
  fm().shareFails = false;
  fm().textFails = true;
  CHECK(field(shareCodeJson(), "err") == "could not make a code", "no code text: no code");
}

// ---- the link to the controllers (hub_ctrl.h): requests and their answers, the hub's key, and each datagram taken
// One datagram from `from`, taken as the UDP task takes it: what the hub sends back.
static std::string take(const sockaddr_in6 &from, const std::string &bytes) {
  std::vector<char> b(bytes.begin(), bytes.end());
  b.push_back(0);                                // the room for the end mark (udpPass's buffer has it)
  return udpTake(b.data(), (int)bytes.size(), from);
}
static std::string pushOf(const std::string &id, const char *boot = "a1b2c3d4", const std::string &more = "") {
  return "S" + std::string(2, '\0') + "{\"id\":\"" + id + "\",\"boot\":\"" + boot + "\"" + more + "}";
}
static int pendingUsed() { int n = 0; for (auto &p : pend) n += p.used; return n; }
static bool bootIs(int c, const uint8_t want[4]) { uint8_t b[4]; return links[c].boot(b) && !memcmp(b, want, 4); }

static void testAsk() {
  firstStart();
  FakeCtl &f = onLink(1, "a0b1c2d3e4f5");
  std::string ans;
  ctrls[1].addrOk = false;
  CHECK(ask(heldNow(1), 'B', "x", ans) == 0 && hubhost::sent().empty(), "no address yet: no answer, nothing sent");
  ctrls[1].addrOk = true;
  f.text = "{\"next\":0}";
  host::advanceMs(5000);
  CHECK(ask(heldNow(1), 'B', "123", ans) == 200 && ans == f.text && f.got.back() == "B123", "a request to its address, its answer");
  CHECK(hubhost::sent().size() == 1 && sameAddr(hubhost::sent()[0].peer, f.at), "sent once, to that controller");
  CHECK(ctrls[1].seen == ms() && !pendingUsed() && !host::held(ctrls[1].mx) && !host::held(pendMx), "it answered: heard from; the waiting place and the locks are free");
  uint32_t t0 = ms();
  f.quiet = 1;
  CHECK(ask(heldNow(1), 'B', "1", ans) == 200 && f.got.size() == 3 && ms() - t0 == 2500, "no answer in 2.5 s: one more try, answered");
  t0 = ms();
  f.quiet = 2;
  CHECK(ask(heldNow(1), 'B', "1", ans, 700) == 0 && ms() - t0 == 1400 && !pendingUsed(), "no answer to either try: 0, the waiting place free");
  f.elsewhere = true;
  CHECK(ask(heldNow(1), 'B', "1", ans) == 0, "an answer from another address: not taken");
  f.elsewhere = false;
  f.otherSeq = true;
  CHECK(ask(heldNow(1), 'B', "1", ans) == 0, "an answer to another request: not taken");
  f.otherSeq = false;
  f.text = std::string(2500, 'z');
  f.piece = 1000;
  CHECK(ask(heldNow(1), 'B', "1", ans) == 200 && ans == f.text, "a long answer in pieces: joined");
  f.elsewhere = true;
  CHECK(ask(heldNow(1), 'B', "1", ans) == 0, "pieces from another address: not taken");
  f.elsewhere = false;
  for (auto &p : pend) p.used = true;
  size_t sends = hubhost::sent().size();
  CHECK(ask(heldNow(1), 'B', "1", ans) == 0 && hubhost::sent().size() == sends && !host::held(ctrls[1].mx), "every waiting place in use: no answer, nothing sent");
  for (auto &p : pend) p.used = false;
  nextSeq = 0xffff;
  f.piece = 0;
  f.text = "{}";
  CHECK(ask(heldNow(1), 'B', "1", ans) == 200 && nextSeq == 1, "the sequence number never comes round to 0");
  // A piece or an answer nobody waits for changes nothing.
  CHECK(take(f.at, dgEncode(DG_PIECES, 7, std::string("\0\2ab", 4))).empty() && take(f.at, dgEncode('b', 7, "200")).empty(), "pieces and answers nobody waits for: nothing");
  // A held place (hub_store.h): the request goes only to the controller it was made for (#355).
  Held h = heldNow(1);
  CHECK(h.c == 1 && !strcmp(h.id, "a0b1c2d3e4f5") && heldOf("a0b1c2d3e4f5").c == 1, "held: the place and its id");
  CHECK(heldNow(3).c < 0 && heldOf("ffffffffffff").c < 0 && ask(heldNow(3), 'B', "1", ans) == 0, "an empty place, an unknown id: no place, no answer");
  size_t before = hubhost::sent().size();
  xSemaphoreTake(stateMx, portMAX_DELAY);
  strlcpy(ctrls[1].s.id, "0011223344ff", sizeof ctrls[1].s.id);   // another controller in the place now
  xSemaphoreGive(stateMx);
  CHECK(ask(h, 'B', "1", ans) == 0 && hubhost::sent().size() == before && !host::held(ctrls[1].mx), "the place changed hands: status 0, no datagram sent");
}

static void testAskToJoin() {
  firstStart();
  FakeCtl &f = onLink(2, "a0b1c2d3e4f5");
  ctrls[2].s.keyState = KEY_NONE;
  memset(ctrls[2].s.key, 0, 32);
  memset(ctrls[2].s.cid, 0, 8);
  f.realJoin = true;
  askToJoin(2);
  CHECK(jsonStr(askGot.substr(1), "name") == "Tilt Hub" && askSlot == 2, "a Join request as Tilt Hub");
  CHECK(ctrls[2].s.keyState == KEY_ASKED && !memcmp(ctrls[2].s.key, f.key, 32) && !memcmp(ctrls[2].s.cid, f.cid, 8), "answered: the hub's key and its client id kept, waiting to be let in");
  Saved all[MAX_CTRL];
  std::vector<uint8_t> fl = host::flashBlob("hub", "ctrls");
  memcpy(all, fl.data(), sizeof all);
  CHECK(fl.size() == sizeof all && all[2].keyState == KEY_ASKED && !memcmp(all[2].key, f.key, 32), "and saved");
  CHECK(host::lastLog().find("asked to join as Tilt Hub") != std::string::npos && !host::held(stateMx), "logged; the state lock free");
  ctrlAnswer = "{\"ok\":1}";
  CHECK(ctrlCommand(2, "/api/s") == ctrlAnswer && ctrls[2].s.keyState == KEY_IN, "its first command answered: let in");
  CHECK(host::lastLog().find("Tilt Hub let in") != std::string::npos, "logged");

  const char *bad[3] = {"not json", "{\"pub\":\"AAAA\",\"cid\":\"0102030405060708\"}", "{\"cid\":\"0102030405060708\"}"};
  for (const char *b : bad) {
    ctrls[2].s.keyState = KEY_NONE;
    f.realJoin = false;
    askAnswer = b;
    askToJoin(2);
    CHECK(ctrls[2].s.keyState == KEY_NONE, "an answer that is not JSON, with a bad key or none: nothing kept");
  }
  askStatus = 403;
  askAnswer = "{\"err\":\"no\"}";
  askToJoin(2);
  CHECK(ctrls[2].s.keyState == KEY_NONE && host::lastLog().find("ask to join refused (403)") != std::string::npos, "refused: nothing kept, logged");
}

static void testCommands() {
  firstStart();
  host::setWallClock(1795319000);
  FakeCtl &f = onLink(0, "a0b1c2d3e4f5");
  ctrlAnswer = "{\"ok\":1}";
  CHECK(ctrlCommand(0, "/api/s") == ctrlAnswer && f.got.size() == 2 && f.got[0] == "H" && f.got[1] == "X/api/s", "the first command: a hello for its boot id, then the command sealed with the hub's key");
  CHECK(ctrls[0].hello == helloOf(f) && !strcmp(ctrls[0].helloBoot, hexOf(f.boot, 4).c_str()), "its hello kept for the app");
  CHECK(ctrlCommand(0, "/api/stop") == ctrlAnswer && f.got.size() == 3, "the next: no hello");
  f.boot[1] = 0x55;                              // it restarted: a new boot id
  CHECK(ctrlCommand(0, "/api/s") == ctrlAnswer && f.got.size() == 6 && f.got[4] == "H", "a controller that restarted: stale, a hello for its new boot id, then the command");
  f.boot[1] = 0x66;
  take(f.at, pushOf(f.id, hexOf(f.boot, 4).c_str()));
  CHECK(bootIs(0, f.boot), "it restarted and pushed: its new boot id for the hub's own commands");
  size_t n = f.got.size();
  CHECK(ctrlCommand(0, "/api/s") == ctrlAnswer && f.got.size() == n + 1, "the next command: sealed for the new boot id at once");
  f.status = 409;
  f.text = "{\"err\":\"stale\"}";
  CHECK(ctrlCommand(0, "/api/s").empty() && host::lastLog().find("failed (409)") != std::string::npos, "stale twice: failed, logged");
  f.status = 403;
  f.text = "{\"err\":\"waiting\"}";
  CHECK(ctrlCommand(0, "/api/s").empty() && host::lastLog().find("waiting to be let in") != std::string::npos, "waiting: logged");
  f.status = 500;
  f.text = "{\"err\":\"x\"}";
  CHECK(ctrlCommand(0, "/api/s").empty() && host::lastLog().find("failed (500)") != std::string::npos, "another status: logged");
  f.status = 200;
  f.badSeal = true;
  CHECK(ctrlCommand(0, "/api/s").empty() && host::lastLog().find("did not open") != std::string::npos, "an answer that does not open: logged");
  f.badSeal = false;
  proofs[0] = {1, 7};
  f.status = 401;
  f.text = "{\"err\":\"not paired\"}";
  CHECK(ctrlCommand(0, "/api/s").empty() && ctrls[0].s.keyState == KEY_NONE && !proofs[0].on, "401: the hub's key there is gone, its proofs too");
  std::vector<uint8_t> pf = host::flashBlob("hub", "proof");
  CHECK(pf.size() == sizeof proofs && !pf[0], "and saved");
  n = f.got.size();
  CHECK(ctrlCommand(0, "/api/s").empty() && f.got.size() == n, "no key: nothing sent");
  ctrls[0].s.keyState = KEY_IN;
  links[0].forgetBoot();
  f.quiet = 2;
  CHECK(ctrlCommand(0, "/api/s").empty(), "no answer to the hello: nothing");
  HubSeam seam(heldNow(0));
  CHECK(seam.clockMs() / 1000 == (uint64_t)time(nullptr), "the counter's clock: the wall clock, in ms");
  // The proofs on the hub's own messages, over the boot id it knows.
  uint8_t link[32];
  CHECK(linkOf(0, link), "let in: a link key");
  links[0].forgetBoot();
  CHECK(links[0].proofNow(link, Proof::HubOta, "1@2").empty(), "no boot id known: no proof");
  links[0].setBoot(f.boot);
  CHECK(links[0].proofNow(link, Proof::HubOta, "1@2") == proof(link, Proof::HubOta, f.boot, "1@2"), "a proof over its boot id");
}

static void testBye() {
  firstStart();
  FakeCtl &f = onLink(0, "a0b1c2d3e4f5");
  FakeCtl &g = onLink(1, "0011223344ff");
  ctrls[1].s.keyState = KEY_NONE;
  mdns_txt_item_t none[1];
  mdns_service_add_for_host("0011223344FF via Tilt Hub", "_tilt", "_tcp", nullptr, 80, none, 0);
  ctrls[1].announced = true; ctrls[1].seen = 5; ctrls[1].hello = "{}";
  take(g.at, dgEncode(DG_BYE, 0, ""));
  CHECK(!ctrls[1].announced && !ctrls[1].seen && ctrls[1].hello.empty() && !hubhost::service("0011223344FF via Tilt Hub._tilt._tcp"), "a goodbye from one that never let the hub in: off Bonjour, new again");
  CHECK(host::lastLog().find("was reset") != std::string::npos && !host::held(stateMx), "logged; the state lock free");
  uint8_t link[32];
  linkKey(f.key, link);
  links[0].setBoot(f.boot);
  ctrls[0].announced = true;
  proofs[0] = {1, 3};
  take(f.at, dgEncode(DG_BYE, 0, ""));
  take(f.at, dgEncode(DG_BYE, 0, proof(link, Proof::CtlPush, f.boot, "")));
  take(g.at, dgEncode(DG_BYE, 0, proof(link, Proof::CtlBye, f.boot, "")));   // its proof, from another address
  CHECK(ctrls[0].s.keyState == KEY_IN && ctrls[0].announced && proofs[0].on, "a goodbye without its proof (none, a wrong one, from elsewhere): nothing changes");
  links[0].forgetBoot();
  take(f.at, dgEncode(DG_BYE, 0, proof(link, Proof::CtlBye, f.boot, "")));
  CHECK(ctrls[0].s.keyState == KEY_IN, "its proof, but its boot id not known: nothing changes");
  links[0].setBoot(f.boot);
  take(f.at, dgEncode(DG_BYE, 0, proof(link, Proof::CtlBye, f.boot, "")));
  std::vector<uint8_t> pf = host::flashBlob("hub", "proof");
  CHECK(ctrls[0].s.keyState == KEY_NONE && !ctrls[0].announced && !proofs[0].on && pf.size() == sizeof proofs && !pf[0], "a goodbye with its proof: the hub's key and proofs gone, saved");
  take(addrAt(0x77), dgEncode(DG_BYE, 0, ""));
  CHECK(ctrls[1].used && ctrls[0].used, "a goodbye from an address no controller has: nothing");
}

static void testLogLines() {
  firstStart();
  FakeCtl &f = onLink(3, "a0b1c2d3e4f5");
  take(f.at, dgEncode(DG_LOG, 0, "moved to 50"));
  CHECK(host::lastLog() == "I hub: [a0b1c2d3e4f5] moved to 50", "a log line: with the controller's id");
  take(addrAt(0x77), dgEncode(DG_LOG, 0, "hi"));
  CHECK(host::lastLog() == "I hub: [?] hi", "from an address no controller has: ?");
  CHECK(take(f.at, "L0").empty(), "a datagram under 3 bytes: nothing");
}

static void testHellos() {
  firstStart();
  host::advanceMs(1000);
  sockaddr_in6 a = addrAt(0x1c00);
  take(a, dgEncode('h', 0, "200{\"id\":\"a0b1c2d3e4f5\",\"name\":\"Den \\\"Caf\\u00e9\\\"\"}"));
  int c = findCtrl("a0b1c2d3e4f5");
  CHECK(c == 0 && ctrls[0].addrOk && sameAddr(ctrls[0].addr, a) && ctrls[0].rloc == 0x1c00 && ctrls[0].seen, "a hello answer from a new controller: a place, its address and short address");
  CHECK(!strcmp(ctrls[0].name, "Den \"Caf\xc3\xa9\"") && !ctrls[0].announced, "its name as typed; to be announced");
  CHECK(host::flashBlob("hub", "ctrls").size() == sizeof(Saved) * MAX_CTRL && host::lastLog().find("answered on Thread") != std::string::npos, "saved and logged");
  ctrls[0].s.keyState = KEY_IN;
  ctrls[0].announced = true;
  sockaddr_in6 b = addrAt(0x2400);
  sockaddr_in6 plain = b;
  ((uint8_t *)&plain.sin6_addr)[11] = 0;
  take(b, dgEncode('h', 0, "200{\"id\":\"a0b1c2d3e4f5\"}"));
  CHECK(sameAddr(ctrls[0].addr, a) && ctrls[0].announced, "let in and heard in the last minute: a hello answer moves it nowhere");
  host::advanceMs(60001);
  otaFor = 0;
  take(b, dgEncode('h', 0, "200{\"id\":\"a0b1c2d3e4f5\"}"));
  CHECK(sameAddr(ctrls[0].addr, a), "quiet a minute, but being updated: not moved");
  otaFor = -1;
  take(plain, dgEncode('h', 0, "200{\"id\":\"a0b1c2d3e4f5\"}"));
  CHECK(sameAddr(ctrls[0].addr, plain) && ctrls[0].rloc == 0 && !ctrls[0].announced && !strcmp(ctrls[0].name, "Den \"Caf\xc3\xa9\""), "quiet a minute: moved to its new address (no short address in it), its name kept");
  take(a, dgEncode('h', 0, "200{\"id\":\"short\"}"));
  take(a, dgEncode('h', 0, "200not json"));
  CHECK(findCtrl("short") < 0 && ctrls[1].used == false, "an id that is not 12 characters, or not JSON: nothing");
  for (int i = 1; i < MAX_CTRL; i++) { ctrls[i].used = true; snprintf(ctrls[i].s.id, 13, "00000000000%d", i); }
  take(a, dgEncode('h', 0, "200{\"id\":\"ffffffffffff\"}"));
  CHECK(findCtrl("ffffffffffff") < 0, "a full hub: no place");
  // The hello a controller gives the hub's own requests, kept for the app only with a boot id of 8.
  ctrls[2].hello.clear();
  take(a, dgEncode('h', 5, "200{\"id\":\"000000000002\",\"boot\":\"0102\"}"));
  CHECK(ctrls[2].hello.empty(), "a hello with a short boot id: not kept");
  take(a, dgEncode('h', 5, "200{\"id\":\"000000000002\",\"boot\":\"01020304\"}"));
  CHECK(ctrls[2].hello == "{\"id\":\"000000000002\",\"boot\":\"01020304\"}" && !strcmp(ctrls[2].helloBoot, "01020304"), "with one of 8: kept");
}

static void testPieceAnswers() {
  firstStart();
  FakeCtl &f = onLink(1, "a0b1c2d3e4f5");
  OtaAck a;
  take(f.at, dgEncode('w', 1, "2004096"));
  CHECK(!xQueueReceive(otaAcks, &a, 0), "no update going on: nothing");
  otaFor = 1;
  take(addrAt(0x77), dgEncode('w', 1, "2004096"));
  CHECK(!xQueueReceive(otaAcks, &a, 0), "from another address: nothing");
  ctrls[1].seen = 0;
  host::advanceMs(10);
  take(f.at, dgEncode('w', 1, "2004096"));
  CHECK(xQueueReceive(otaAcks, &a, 0) && a.ok && a.num && a.next == 4096 && ctrls[1].seen == ms(), "from it: ok, the next offset it wants; heard from");
  for (int i = 0; i < 4; i++) {
    host::espLog('I', "t", "-");
    take(f.at, dgEncode('w', 1, "500no"));
    CHECK(xQueueReceive(otaAcks, &a, 0) && !a.ok && !a.num, "refused: not ok, no offset");
    CHECK((host::lastLog().find("piece answer: '500no'") != std::string::npos) == (i < 3), "the first three refusals logged, no more");
  }
}

// A status push: every field of wire/push.json (the controller's own tests check that it sends exactly this).
static void testPushFields(const std::string &wireDir) {
  firstStart();
  std::ifstream fs(wireDir + "/push.json");
  std::stringstream ss;
  ss << fs.rdbuf();
  std::string fix = ss.str();
  while (!fix.empty() && (fix.back() == '\n' || fix.back() == ' ')) fix.pop_back();
  CHECK(!fix.empty(), "wire/push.json reads");
  sockaddr_in6 a = addrAt(0x0c01);
  CHECK(take(a, "S" + std::string(2, '\0') + fix).empty(), "from a controller that never let the hub in: no time sent back");
  int c = findCtrl("6055f9aabb0c");
  CHECK(c == 0 && ctrls[0].used && sameAddr(ctrls[0].addr, a) && ctrls[0].seen && ctrls[0].met && ctrls[0].justMet.open(uptimeMs()), "a new controller: a place, its address, heard from");
  const Ctrl &k = ctrls[0];
  CHECK(!strcmp(k.name, "Den \"Caf\xc3\xa9\"") && !strcmp(k.fw, "2.3.0"), "its name as typed, its firmware");
  CHECK(k.pct == 64 && k.low == 0 && k.chg == 1 && k.src == 2 && k.closeUp == 1, "battery, under the cut-off, charging, Power source, close up");
  CHECK(k.cv == 3735928559u && k.own == 1 && k.sep == 1 && k.there == 3, "settings checksum, owned, one tile per blind, Ports 1 and 2 there");
  uint8_t boot[4] = {0xa1, 0xb2, 0xc3, 0xd4};
  CHECK(!strcmp(k.pushBoot, "a1b2c3d4") && bootIs(0, boot), "its boot id, for the hub's own commands too");
  CHECK(!strcmp(k.b[0].name, "Left") && k.b[0].hid == 0 && k.b[0].ok == 1 && k.b[0].tilt == 42 && k.b[0].tgt == -50 && k.b[0].mov == 1, "the first blind");
  CHECK(!strcmp(k.b[1].name, "Middle") && k.b[1].hid == 1 && k.b[1].ok == 0 && k.b[1].tilt == INT32_MIN && k.b[1].tgt == INT32_MIN && k.b[1].mov == 0, "the second: tilt and target not known");
  CHECK(!strcmp(k.b[2].name, "Right") && k.b[2].ok == 0 && k.b[2].tilt == INT32_MIN && k.b[2].tgt == INT32_MIN, "the third: not on that board");
  CHECK(announcedOnes() == std::vector<int>{0} && ctrls[0].announced, "announced");
  CHECK(host::lastLog() == "I hub: announced 6055F9AABB0C via Tilt Hub as 10.0.0.5/c/6055f9aabb0c: ESP_OK", "logged");
  // What is not said: "not said" for charging and the source, one tile for all.
  take(a, pushOf("6055f9aabb0c", "a1b2c3d4", ",\"own\":1,\"b\":[]"));
  CHECK(k.chg == -1 && k.src == -1 && k.sep == 0 && k.there == 7 && !strcmp(k.name, "Den \"Caf\xc3\xa9\""),
        "a push without them: not said, one tile, every Port there (an older controller); the name kept");
  const hubhost::Service *sv = hubhost::service(viaHub("6055f9aabb0c"));
  int sets = sv ? sv->sets : -1;
  ctrls[0].hello = "{}";
  take(a, pushOf("6055f9aabb0c", "a1b2c3d4", ",\"own\":0,\"name\":\"Den\""));
  sv = hubhost::service(viaHub("6055f9aabb0c"));
  CHECK(sv && sv->sets == sets + 1 && sv->txt.at("owned") == "0" && sv->txt.at("name") == "Den" && ctrls[0].hello.empty() && k.own == 0 && !strcmp(k.name, "Den"),
        "a new owner state or name: announced again with them, its hello asked again");
  take(a, pushOf("6055f9aabb0c", "a1b2c3d4", ",\"own\":0,\"name\":\"Den\""));
  CHECK(ctrls[0].announced && sv->sets == sets + 1, "the same again: not announced again");
  const char *bad[6] = {"S00not json", "S00{\"boot\":\"a1b2c3d4\"}", "S00{\"id\":\"short\",\"boot\":\"a1b2c3d4\"}", "S00{\"id\":\"ffffffffffff\"}", "S00{\"id\":\"ffffffffffff\",\"boot\":\"zz\"}",
                        "S00{\"id\":\"ffffffffffff\",\"boot\":\"A1B2C3D4\"}"};
  for (const char *b : bad) take(a, b);
  CHECK(findCtrl("ffffffffffff") < 0 && !ctrls[1].used, "not JSON, no id or a short one, no boot id or a bad one (upper case too, #349): nothing");
}

// Proven pushes (tilt_link.h pushAccept), with wire/link.json's push and the time sent back with its proof.
static void testProvenPushes(const char *path) {
  std::ifstream fs(path);
  std::stringstream ss;
  ss << fs.rdbuf();
  cJSON *v = cJSON_Parse(ss.str().c_str());
  CHECK(v != nullptr, "the link vector reads");
  if (!v) return;
  auto s = [&](const char *k) { const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(v, k)); return std::string(t ? t : ""); };
  firstStart();
  host::setWallClock(1795319000);
  FakeCtl &f = onLink(1, "a0b1c2d3e4f5");
  unhex(s("hubKey"), ctrls[1].s.key, 32);
  uint8_t link[32], boot[4];
  unhex(s("linkKey"), link, 32);
  unhex(s("boot"), boot, 4);
  hubhost::arrive(f.at, strOf(s("pushDatagram")));
  udpPass();
  CHECK(proofs[1].on == 1 && proofs[1].bn == 7 && ctrls[1].pushN == 12, "the vector's proven push: taken, its boot count and count kept");
  std::vector<uint8_t> pf = host::flashBlob("hub", "proof");
  CHECK(pf.size() == sizeof proofs && !memcmp(pf.data() + sizeof(PushProof), &proofs[1], sizeof(PushProof)), "proofs on: saved");
  CHECK(hubhost::sent().size() == 1 && sameAddr(hubhost::sent()[0].peer, f.at), "the time sent back to it");
  Datagram d;
  std::string ans;
  bool parsed = dgParse(hubhost::sent()[0].bytes.data(), hubhost::sent()[0].bytes.size(), d);
  int st = parsed ? dgStatus(d.payload, ans) : 0;
  size_t dot = ans.find('.');
  CHECK(parsed && d.type == DG_TIME && st == 200 && ans.substr(0, dot) == "1795319000" && proofOk(link, Proof::HubTime, boot, "1795319000", ans.substr(dot + 1)), "the time, with its proof");
  ctrls[1].pct = 50;
  host::advanceMs(60001);                        // the first refusal in a minute is logged (none in the first minute)
  take(f.at, pushOf("a0b1c2d3e4f5", "a1b2c3d4", ",\"bn\":8,\"pct\":5"));
  CHECK(ctrls[1].pct == 50 && host::lastLog().find("without a good proof was ignored") != std::string::npos, "once it proved one: a push without a good proof is ignored, logged");
  host::espLog('I', "t", "-");
  take(f.at, pushOf("a0b1c2d3e4f5", "a1b2c3d4", ",\"bn\":8,\"pct\":5") + "\n13.00ff");
  CHECK(ctrls[1].pct == 50 && host::lastLog().find("ignored") == std::string::npos, "a bad proof too; logged once a minute only");
  take(f.at, strOf(s("pushDatagram")));
  CHECK(ctrls[1].pushN == 12 && proofs[1].bn == 7, "the same proven push again: an old one, ignored");
  std::string json = "{\"id\":\"a0b1c2d3e4f5\",\"boot\":\"a1b2c3d4\",\"bn\":7,\"pct\":33}";
  take(f.at, "S" + std::string(2, '\0') + pushPayload(json, 13, proof(link, Proof::CtlPush, boot, json + "13")));
  CHECK(ctrls[1].pct == 33 && ctrls[1].pushN == 13, "a newer proven one: taken");
  host::setWallClock(1600000000);
  json = "{\"id\":\"a0b1c2d3e4f5\",\"boot\":\"a1b2c3d4\",\"bn\":7,\"pct\":34}";
  CHECK(take(f.at, "S" + std::string(2, '\0') + pushPayload(json, 14, proof(link, Proof::CtlPush, boot, json + "14"))).empty() && ctrls[1].pct == 34, "the hub's clock not set yet: taken, no time sent back");
  cJSON_Delete(v);
}

// A place for a new controller: a free one, else one that never let the hub in and has been quiet for 10 minutes.
static void testNewPlaces() {
  firstStart();
  hubhost::setIp("0.0.0.0");                     // off Wi-Fi: none is announced on its own
  host::advanceMs(1000);
  const char *ids[MAX_CTRL] = {"000000000001", "000000000002", "000000000003", "000000000004"};
  for (int i = 0; i < MAX_CTRL; i++) take(addrAt(0x10 + i), pushOf(ids[i], "0a0b0c0d"));
  bool all = true;
  for (int i = 0; i < MAX_CTRL; i++) all = all && findCtrl(ids[i]) == i;
  CHECK(all, "four made-up ids: each gets a place");
  take(addrAt(0x20), pushOf("aaaaaaaaaaaa"));
  CHECK(findCtrl("aaaaaaaaaaaa") < 0, "full, every one heard in the last 10 minutes: no place");
  ctrls[0].s.keyState = KEY_IN;
  ctrls[1].s.ep[0] = 4;
  ctrls[2].announced = true;
  host::advanceMs(600001);
  uint8_t old[4] = {1, 2, 3, 4};
  links[3].setBoot(old);
  take(addrAt(0x20), pushOf("aaaaaaaaaaaa", "0f0e0d0c", ",\"pct\":70"));
  uint8_t boot[4] = {0x0f, 0x0e, 0x0d, 0x0c};
  CHECK(findCtrl("aaaaaaaaaaaa") == 3 && findCtrl(ids[3]) < 0, "full, and a made-up id quiet for 10 minutes: its place taken over (one let in, with a tile or announced keeps its own)");
  CHECK(ctrls[3].pct == 70 && ctrls[3].chg == -1 && ctrls[3].b[0].tilt == INT32_MIN && ctrls[3].tileLift[0] == -1 && ctrls[3].mx && bootIs(3, boot), "a clean place: nothing of the old one, its own boot id, the request lock kept");
}

// ---- firmware updates through the hub (hub_update.h): a controller's file, and the hub's own
// An update file of files/ (make_files.sh, signed with the test key there).
static std::string fileOf(const std::string &name) {
  std::ifstream f("files/" + name, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
static void testKeyFiles() {                     // the key files/ is signed with
  std::ifstream f("files/test-key.pub.hex");
  std::string h;
  f >> h;
  unhex(h, FW_SIGN_PUB, 65);
}
// The program's own key, for a hub file as large as a real one (files/ has small ones only): made once, from the
// board's random stream.
static mbedtls_ecp_group ownGrp;
static mbedtls_mpi ownD;
static uint8_t ownPub[65];
static bool ownMade = false;
static void testKeyOwn() {
  if (!ownMade) {
    mbedtls_ecp_point q;
    mbedtls_ecp_group_init(&ownGrp); mbedtls_mpi_init(&ownD); mbedtls_ecp_point_init(&q);
    mbedtls_ecp_group_load(&ownGrp, MBEDTLS_ECP_DP_SECP256R1);
    mbedtls_ecdh_gen_public(&ownGrp, &ownD, &q, rng, nullptr);
    size_t n = 0;
    mbedtls_ecp_point_write_binary(&ownGrp, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &n, ownPub, sizeof ownPub);
    mbedtls_ecp_point_free(&q);
    ownMade = true;
  }
  memcpy(FW_SIGN_PUB, ownPub, 65);
}
// A full update file of `size` bytes before its signature, shaped as make_files.sh makes them (image header, segment
// header, app description, code), signed with the program's own key: image | r | s | "TILTSIG1".
static std::string ownFile(const char *project, const char *version, size_t size) {
  std::string b(size, '\0');
  b[0] = (char)0xE9; b[1] = 1; b[2] = 2; b[3] = 0x20;
  uint32_t magic = APP_DESC_MAGIC;
  memcpy(&b[APP_DESC_AT], &magic, 4);
  strlcpy(&b[APP_DESC_AT + 16], version, 32);
  strlcpy(&b[APP_DESC_AT + 48], project, 32);
  for (size_t i = 300; i < size; i++) b[i] = (char)(i * 31 + i / 251);
  uint8_t hash[32], sig[64];
  mbedtls_sha256_context sh;
  mbedtls_sha256_init(&sh); mbedtls_sha256_starts(&sh, 0);
  mbedtls_sha256_update(&sh, (const uint8_t *)b.data(), b.size());
  mbedtls_sha256_finish(&sh, hash); mbedtls_sha256_free(&sh);
  mbedtls_mpi r, s;
  mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
  mbedtls_ecdsa_sign(&ownGrp, &r, &s, &ownD, hash, 32, rng, nullptr);
  mbedtls_mpi_write_binary(&r, sig, 32); mbedtls_mpi_write_binary(&s, sig + 32, 32);
  mbedtls_mpi_free(&r); mbedtls_mpi_free(&s);
  return b + std::string((const char *)sig, 64) + "TILTSIG1";
}
static httpd_req_t requestOf(const std::string &body, const std::string &query = "") {
  httpd_req_t r;
  r.content_len = body.size();
  r.body = body;
  r.query = query;
  return r;
}
static bool tasksNamed(const char *name) { for (auto &t : host::tasks()) if (t.name == name) return true; return false; }
static std::string spareHas(size_t n) { std::vector<uint8_t> &b = hubhost::spare().bytes; return b.size() < n ? "" : std::string(b.begin(), b.begin() + n); }
static int beginsSent(const FakeCtl &f) { int n = 0; for (auto &g : f.got) n += g[0] == 'B'; return n; }
static void allowUpload(int c) { ctrls[c].upload.openFor(uptimeMs(), 300000); }   // as hub_api.h's sealed /api/upload does
// Controller c on the link, running 2.2.0, ready for an update from the hub.
static FakeCtl &updatable(int c, const char *fw = "2.2.0") {
  FakeCtl &f = onLink(c, "a0b1c2d3e4f5");
  strlcpy(ctrls[c].fw, fw, sizeof ctrls[c].fw);
  strlcpy(ctrls[c].name, "Den", sizeof ctrls[c].name);
  ctrlAnswer = "{\"ok\":1}";
  return f;
}
static void updateStart() {
  cloudFirstStart(false);                        // with alerts (hub_alerts.h), as app_main starts them
  hubhost::wipeSpare();
  host::setWallClock(1795319000);
  testKeyFiles();
}

// No upload without an Owner's allowance, and only one per allowance; nothing else writes the spare slot while the
// hub tries its own new firmware, or while another file is in it.
static void testUploadAllowed() {
  updateStart();
  updatable(1);
  std::string file = fileOf("tilt-2.3.0.bin.signed");
  CHECK(file.size() > 3000, "files/tilt-2.3.0.bin.signed reads");
  httpd_req_t r = requestOf(file);
  CHECK(hUpload(&r, 1) == ESP_OK && r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos, "no allowance: 403");
  CHECK(hubhost::spare().writes == 0 && hubhost::spare().erases == 0 && otaFor == -1 && !tasksNamed("ota"), "nothing written, nothing sent");
  allowUpload(1);
  host::advanceMs(300002);
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && hubhost::spare().writes == 0, "an allowance more than 5 minutes old: 403");
  allowUpload(1);
  hubTrial = true;
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "409 Conflict" && r.sent.find("trying its own new firmware") != std::string::npos && hubhost::spare().writes == 0 && ctrls[1].upload.open(uptimeMs()), "the hub on trial: 409, the spare slot untouched, the allowance kept");
  hubTrial = false;
  const esp_partition_t *keep = stage;
  stage = nullptr;
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "500 Internal Server Error" && r.sent.find("no room for firmware") != std::string::npos, "no spare slot: 500");
  stage = keep;
  otaFor = 2;
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "409 Conflict" && r.sent.find("updating another controller") != std::string::npos && hubhost::spare().writes == 0 && otaFor == 2, "another controller being updated: 409, its file untouched");
  otaFor = -1;
  r = requestOf(std::string(999, 'x'));
  hUpload(&r, 1);
  CHECK(r.status == "400 Bad Request" && r.sent.find("not a firmware file") != std::string::npos, "under 1000 bytes: 400");
  r = requestOf("");
  r.content_len = stage->size + 1;
  hUpload(&r, 1);
  CHECK(r.status == "400 Bad Request", "more than the spare slot: 400");
  CHECK(hubhost::spare().writes == 0, "none of those wrote the spare slot");

  r = requestOf(file, "ch=1300&win=0");
  r.timeouts = 2;
  r.piece = 1000;
  CHECK(hUpload(&r, 1) == ESP_OK && r.status == "200 OK" && r.sent == "{\"ok\":1,\"hub\":1}" && r.type == "application/json", "allowed: stored, checked, 200");
  CHECK(spareHas(file.size()) == file && stageSize == file.size() && !stageDelta, "the file in the spare slot as it came (two \"try again\" reads on the way)");
  CHECK(hubhost::spare().erases == 1 && pieceBytes == 1200 && piecesInFlight == 1, "one erase; the piece size and pieces in flight from the query, kept in their ranges");
  CHECK(!ctrls[1].upload.open(uptimeMs()) && otaFor == 1 && tasksNamed("ota") && ctrls[1].otaSt == OTA_SENDING && ctrls[1].otaPct == 0, "the allowance used up; the update task started for it");
  CHECK(host::lastLog().find("firmware stored") != std::string::npos, "logged");
  otaFor = -1;
  int writes = hubhost::spare().writes;
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && hubhost::spare().writes == writes, "a second upload on the same allowance: 403, nothing written");
  allowUpload(1);
  r = requestOf(file, "ch=10&win=99");
  hUpload(&r, 1);
  CHECK(pieceBytes == 32 && piecesInFlight == 16, "the query under and over its ranges: kept in them");
  otaFor = -1;
  allowUpload(1);
  r = requestOf(file, "other=1");
  hUpload(&r, 1);
  CHECK(r.status == "200 OK" && pieceBytes == 480 && piecesInFlight == 6, "no piece size in the query: the default");
  otaFor = -1;

  // The hub's own update coming in: the spare slot is its, nothing else may write it meanwhile.
  testKeyOwn();
  std::string hub = ownFile("tilt_hub", "0.3.9", 120000);
  hubUpdate.openFor(uptimeMs(), 300000);
  allowUpload(1);
  httpd_req_t h = requestOf(hub);
  httpd_req_t during = requestOf(file);
  bool busy = false;
  h.duringRead = [&]() { busy = cloudBusy(); hUpload(&during, 1); };
  hHubUpdate(&h);
  CHECK(during.status == "409 Conflict" && busy && h.status == "200 OK", "while the hub's own file comes in: a controller's upload gets 409, and no iCloud meanwhile");
}

// A file with a bad signature or an older version is never sent on.
static void testUploadRefused() {
  updateStart();
  FakeCtl &f = updatable(1, "2.3.0");
  std::string file = fileOf("tilt-2.3.0.bin.signed");
  file[2000] ^= 1;
  allowUpload(1);
  httpd_req_t r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && r.sent.find("signature is not valid") != std::string::npos, "one byte changed: 403, the signature is not valid");
  CHECK(otaFor == -1 && !tasksNamed("ota") && ctrls[1].otaSt == OTA_NONE && beginsSent(f) == 0 && host::lastLog().find("upload refused") != std::string::npos, "not sent on; logged");
  allowUpload(1);
  r = requestOf(fileOf("tilt-2.2.0.bin.signed"));
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && r.sent.find("older than the one it runs") != std::string::npos && !tasksNamed("ota") && beginsSent(f) == 0, "an older version than it runs: 403, not sent on");
  allowUpload(1);
  testKeyOwn();
  r = requestOf(fileOf("tilt-2.3.0.bin.signed"));
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && !tasksNamed("ota"), "signed with another key: 403");
  testKeyFiles();
  allowUpload(1);
  strlcpy(ctrls[1].fw, "2.2.0", sizeof ctrls[1].fw);
  r = requestOf(fileOf("tilt-2.3.0.bin.patch"));
  hUpload(&r, 1);
  CHECK(r.status == "200 OK" && stageDelta && tasksNamed("ota"), "a patch: stored as a patch, sent on");
  otaFor = -1;
  allowUpload(1);
  r = requestOf(file.substr(0, 2000));
  r.content_len = file.size();
  CHECK(hUpload(&r, 1) == ESP_FAIL && otaFor == -1, "the connection closes halfway: ESP_FAIL, the spare slot free again");
}

// One update to its end: the update task runs against a controller that answers each piece.
static void runOta(int c) {
  int ended = host::tasksEnded();
  otaTask((void *)(intptr_t)c);
  CHECK(otaFor == -1 && host::tasksEnded() == ended + 1, "the update task ends itself, the spare slot free");
}
static FakeCtl &staged(int c, const std::string &file, const char *query = "") {
  FakeCtl &f = updatable(c);
  allowUpload(c);
  httpd_req_t r = requestOf(file, query);
  hUpload(&r, c);
  f.want = file;
  return f;
}
static void testOtaRun() {
  updateStart();
  std::string file = fileOf("tilt-2.3.0.bin.signed");
  FakeCtl &f = staged(1, file);
  runOta(1);
  CHECK(f.rx == file && ctrls[1].otaSt == OTA_DONE && ctrls[1].otaPct == 100, "every piece taken in order, the end accepted: done, 100 %");
  CHECK(f.got.size() >= 3 && f.got[f.got.size() - 1] == "E" && host::lastLog().find("update accepted") != std::string::npos, "then the end ('E'); logged");
  uint8_t b[4];
  CHECK(!links[1].boot(b), "its boot id forgotten: it restarts");
  std::string begin;
  for (auto &g : f.got) if (g[0] == 'B') begin = g.substr(1);
  std::string sz = std::to_string(file.size()) + "@1795319000";
  uint8_t link[32];
  linkKey(ctrls[1].s.key, link);
  CHECK(begin.substr(0, sz.size() + 1) == sz + "." && proofOk(link, Proof::HubOta, f.boot, sz, begin.substr(sz.size() + 1)), "the begin: its size and the time, proven with the link key for its boot id");

  updateStart();
  std::string patch = fileOf("tilt-2.3.0.bin.patch");
  FakeCtl &p = staged(1, patch);
  runOta(1);
  std::string pb;
  for (auto &g : p.got) if (g[0] == 'B') pb = g.substr(1);
  CHECK(pb.find(std::to_string(patch.size()) + ",d@") == 0 && p.rx == patch && ctrls[1].otaSt == OTA_DONE, "a patch: the begin says so, sent whole");

  updateStart();
  FakeCtl &o = staged(1, file);
  o.bigLost = 80;                                // an older controller: big pieces never arrive
  runOta(1);
  CHECK(o.rx == file && ctrls[1].otaSt == OTA_DONE, "an older controller: after two misses small pieces, then it goes through");
  CHECK(pieceBytes == 480, "the pieces made smaller for this update only");

  updateStart();
  FakeCtl &l = staged(1, file);
  l.loseEvery = 4;                               // pieces lost on the way: it says where it is, the hub goes back
  runOta(1);
  CHECK(l.rx == file && ctrls[1].otaSt == OTA_DONE, "pieces lost on the way: sent again from where it is, then done");

  // A longer file, put in the spare slot as hUpload leaves it (the sending does not look at what it sends).
  updateStart();
  std::string big = file;
  for (int i = 0; i < 20; i++) big += file;      // 21 x 3592 bytes: past 50 000, logged on the way
  FakeCtl &g = updatable(1);
  esp_partition_erase_range(stage, 0, (big.size() + 4095) & ~4095u);
  esp_partition_write(stage, 0, big.data(), big.size());
  stageSize = big.size();
  otaFor = 1;
  runOta(1);
  CHECK(g.rx == big && ctrls[1].otaSt == OTA_DONE && otaSeen.logged == big.size(), "a longer file: sent whole, its last offset kept");
}

static void otaFails(const char *why, const char *what) {
  runOta(1);
  CHECK(ctrls[1].otaSt == OTA_FAILED && !strcmp(ctrls[1].otaErr, why), what);
}
static void testOtaFailures() {
  std::string file = fileOf("tilt-2.3.0.bin.signed");
  updateStart();
  FakeCtl *f = &staged(1, file);
  f->on = false;
  otaFails("the controller did not answer", "no answer to its first command: failed");

  const int sts[3] = {403, 500, 0};
  const char *whys[3] = {"updates are locked (allow them first)", "the controller refused to start", "no answer"};
  for (int i = 0; i < 3; i++) {
    updateStart();
    f = &staged(1, file);
    if (sts[i]) f->answers['B'] = {sts[i], "{}"};
    else f->deafTo = "B";
    otaFails(whys[i], "the begin refused (403, another status) or not answered: failed");
  }

  updateStart();
  f = &staged(1, file);
  f->dropAt = 960;
  otaFails("the controller dropped the update", "an answer to a piece with no offset: failed");

  updateStart();
  f = &staged(1, file);
  f->deafAfter = 960;
  uint32_t t0 = ms();
  otaFails("the controller stopped answering", "it stops answering pieces: failed after 25 tries");
  CHECK(ms() - t0 >= 25 * 2500, "25 tries of 2.5 s each");

  updateStart();
  f = &staged(1, file);
  f->stuck = true;
  t0 = ms();
  otaFails("the controller stopped answering", "it answers but keeps no piece: failed after 2 minutes with no progress");
  CHECK(ms() - t0 >= 120000, "2 minutes");

  updateStart();
  f = &staged(1, file);
  f->want = "another file";
  otaFails("the image did not check out", "the end refused with a reason: failed with it");
  updateStart();
  f = &staged(1, file);
  f->answers['E'] = {500, "not json"};
  otaFails("the controller did not take it", "the end refused with no reason: failed");

  // An Owner with an alert topic hears of it (hub_alerts.h alertUpdateFailed).
  updateStart();
  f = &staged(1, file);
  memcpy(memoOf(1).topic, TOPIC, 16);
  f->answers['B'] = {403, "{}"};
  runOta(1);
  const Alert *a = newest();
  CHECK(alertsWaiting() == 1 && a && !strcmp(a->kind, "update") && !strcmp(a->name, "Den") && !strncmp(a->detail, "updates are locked", 18), "a failed update: an update alert with why (cut to its room)");
}

// The hub's own firmware: allowed by its Owner, checked, then started on trial.
static void testHubUpdate() {
  updateStart();
  testKeyOwn();
  std::string file = ownFile("tilt_hub", "0.3.9", 120000);
  httpd_req_t r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos && hubhost::spare().writes == 0, "no allowance: 403, nothing written");
  hubUpdate.openFor(uptimeMs(), 300000);
  host::advanceMs(300002);
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden", "an allowance more than 5 minutes old: 403");
  hubUpdate.openFor(uptimeMs(), 300000);
  hubTrial = true;
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "409 Conflict" && r.sent.find("still trying the last update") != std::string::npos && hubhost::spare().writes == 0, "on trial: 409, the spare slot (the way back) untouched");
  hubTrial = false;
  otaFor = 1;
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "409 Conflict" && r.sent.find("updating a controller") != std::string::npos && hubhost::spare().writes == 0, "a controller being updated: 409, its file untouched");
  otaFor = -1;
  r = requestOf(fileOf("hub-0.3.5.bin.signed"));
  hHubUpdate(&r);
  CHECK(r.status == "400 Bad Request" && r.sent.find("not a hub firmware file") != std::string::npos, "under 100 000 bytes: 400");
  const esp_partition_t *keep = stage;
  stage = nullptr;
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "400 Bad Request", "no spare slot: 400");
  stage = keep;
  CHECK(hubUpdate.open(uptimeMs()) && hubhost::spare().writes == 0, "refused before reading: the allowance kept, nothing written");

  r = requestOf(file);
  r.timeouts = 1;
  CHECK(hHubUpdate(&r) == ESP_OK && r.status == "200 OK" && r.sent == "{\"ok\":1,\"fw\":\"0.3.9\"}" && r.type == "application/json", "a good file: 200 with its version");
  CHECK(spareHas(file.size()) == file && host::slots().bootOther && tasksNamed("restart") && otaFor == -1 && !hubUpdate.open(uptimeMs()), "in the spare slot, set to start next, a restart on the way; the allowance used up");
  CHECK(host::lastLog().find("hub firmware 0.3.9 accepted") != std::string::npos, "logged");
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden", "one update per allowance");

  struct Bad { std::string file; const char *status, *why, *what; };
  std::string tampered = file;
  tampered[5000] ^= 1;
  const Bad bad[4] = {
      {tampered, "403 Forbidden", "signature is not valid", "one byte changed: 403, not started"},
      {ownFile("tilt_hub", "0.3.1", 120000), "403 Forbidden", "older than the one the hub runs", "an older version: 403, not started"},
      {ownFile("blinds_matter", "9.0.0", 120000), "400 Bad Request", "not a hub firmware file", "a controller's file: 400, not started"},
      {fileOf("hub-0.3.5.bin.signed") + std::string(100000, '\0'), "403 Forbidden", "signature is not valid", "not signed at its end: 403"},
  };
  for (const Bad &b : bad) {
    updateStart();
    testKeyOwn();
    host::slots().bootOther = false;
    hubUpdate.openFor(uptimeMs(), 300000);
    r = requestOf(b.file);
    hHubUpdate(&r);
    CHECK(r.status == b.status && r.sent.find(b.why) != std::string::npos && !host::slots().bootOther && !tasksNamed("restart") && otaFor == -1, b.what);
  }
  updateStart();
  testKeyOwn();
  host::slots().bootOther = false;
  host::slots().refuseSwitch = true;
  hubUpdate.openFor(uptimeMs(), 300000);
  r = requestOf(file);
  hHubUpdate(&r);
  CHECK(r.status == "500 Internal Server Error" && !tasksNamed("restart"), "the switch to it refused: 500, no restart");
  host::slots().refuseSwitch = false;
  hubUpdate.openFor(uptimeMs(), 300000);
  r = requestOf(file.substr(0, 50000));
  r.content_len = file.size();
  CHECK(hHubUpdate(&r) == ESP_FAIL && otaFor == -1 && !tasksNamed("restart"), "the connection closes halfway: ESP_FAIL, the spare slot free again");
}

// No iCloud while a firmware file moves (memory): cloudBusy.
static void testCloudBusy() {
  updateStart();
  CHECK(!cloudBusy(), "nothing moving: not busy");
  otaFor = 2;
  CHECK(cloudBusy(), "a controller being updated: busy");
  otaFor = -1;
  hubUpdate.openFor(uptimeMs(), 300000);
  CHECK(cloudBusy(), "the hub's own update allowed: busy for its 5 minutes");
  host::advanceMs(300001);
  CHECK(!cloudBusy(), "and not after");
  hubUpdate.close();
  allowUpload(3);
  CHECK(cloudBusy(), "a controller's upload allowed: busy");
  host::advanceMs(300001);
  CHECK(!cloudBusy(), "and not after");
}

// ---- the care round (hub_care.h)
static void testBackups() {
  firstStart();
  host::setWallClock(1795319000);
  FakeCtl &f = onLink(0, "a0b1c2d3e4f5");
  (void)f;
  strlcpy(ctrls[0].name, "Den", sizeof ctrls[0].name);
  ctrls[0].cv = 77;
  ctrls[0].seen = ms();
  ctrlAnswer = "{\"d\":\"0102ab\",\"cv\":77}";
  carePass();
  BackupMeta m = {};
  std::vector<uint8_t> meta = host::flashBlob("hub", "bm0"), blob = host::flashBlob("hub", "bk0");
  if (meta.size() == sizeof m) memcpy(&m, meta.data(), sizeof m);
  CHECK(ctrlGot == "/api/backup" && blob == std::vector<uint8_t>({1, 2, 0xab}), "its settings changed: a backup asked for and kept");
  CHECK(meta.size() == sizeof m && !strcmp(m.id, "a0b1c2d3e4f5") && !strcmp(m.name, "Den") && m.cv == 77 && m.when == 1795319000, "with its id, name, settings checksum and when");
  CHECK(backupCv("a0b1c2d3e4f5") == 77 && host::lastLog().find("settings backed up (3 bytes)") != std::string::npos, "logged");
  int calls = ctrlCalls;
  carePass();
  CHECK(ctrlCalls == calls, "the same settings: no backup again");
  ctrls[0].cv = 78;
  ctrlAnswer = "{\"d\":\"ff\",\"cv\":78}";
  host::setWallClock(0);
  carePass();
  meta = host::flashBlob("hub", "bm0");
  memcpy(&m, meta.data(), sizeof m);
  CHECK(m.cv == 78 && m.when == 0 && host::flashBlob("hub", "bk0") == std::vector<uint8_t>({0xff}) && !host::flashHas("hub", "bm1"), "changed again: the same place; the clock not set: when 0");
  ctrls[0].cv = 0;
  calls = ctrlCalls;
  carePass();
  CHECK(ctrlCalls == calls, "no checksum yet: no backup");

  const char *bad[6] = {"not json", "{\"cv\":79}", "{\"d\":\"010\",\"cv\":79}", "{\"d\":\"zz\",\"cv\":79}", "{\"d\":\"01\",\"cv\":\"79\"}", ""};
  for (const char *b : bad) {
    ctrls[0].cv = 79;
    ctrlAnswer = b;
    carePass();
    CHECK(backupCv("a0b1c2d3e4f5") == 78, "an answer that is not JSON, with no blob, an odd or bad one, no number: nothing kept");
  }
  ctrlAnswer = "{\"d\":\"" + std::string(4098, 'a') + "\",\"cv\":79}";
  carePass();
  CHECK(backupCv("a0b1c2d3e4f5") == 78, "a blob over 2 KB: not kept");
  ctrlAnswer = "{\"d\":\"" + std::string(4096, 'a') + "\",\"cv\":79}";
  carePass();
  CHECK(backupCv("a0b1c2d3e4f5") == 79 && host::flashBlob("hub", "bk0").size() == 2048, "one of 2 KB: kept");

  // Eight places, by controller id; a ninth takes the first. A record of another size is a free place.
  firstStart();
  const char *ids[9] = {"000000000001", "000000000002", "000000000003", "000000000004", "000000000005", "000000000006", "000000000007", "000000000008", "000000000009"};
  for (int i = 0; i < 9; i++) {
    onLink(0, ids[i]);
    ctrls[0].cv = 100 + i;
    ctrlAnswer = "{\"d\":\"00\",\"cv\":" + std::to_string(100 + i) + "}";
    carePass();
  }
  CHECK(backupSlot("000000000009", false) == 0 && backupSlot("000000000001", false) == -1 && backupSlot("000000000008", false) == 7, "full: the ninth controller's backup takes the first place");
  host::putFlashBlob("hub", "bm3", "x", 1);
  CHECK(backupSlot("000000000004", false) == -1 && backupSlot("000000000099", true) == 3 && backupCv("000000000099") == 0, "a record of another size: a free place, no checksum");
}

static void trialStart(bool otherFirmware) {
  host::slots().state = host::SLOT_ON_TRIAL;
  host::slots().otherHasFirmware = otherFirmware;
  hubhost::rollbackAsks() = 0;
  firstStart();
  carePass();                                    // the first round, Wi-Fi and Apple Home not up yet
}
static void testTrial() {
  host::Slots keep = host::slots();
  trialStart(true);
  CHECK(hubTrial, "a start on new firmware: on trial");
  matterUp = true;
  hubhost::appVersion() = "0.3.9";
  host::advanceMs(20000);
  carePass();
  host::advanceMs(60000);
  carePass();
  CHECK(hubTrial && host::slots().state == host::SLOT_ON_TRIAL, "Wi-Fi and Apple Home up for a minute exactly: still on trial");
  host::advanceMs(1);
  carePass();
  CHECK(!hubTrial && host::slots().state == host::SLOT_KEPT && hubhost::rollbackAsks() == 0, "up for over a minute: kept");
  host::advanceMs(400000);
  hubhost::setIp("0.0.0.0");
  carePass();
  CHECK(host::slots().state == host::SLOT_KEPT && hubhost::rollbackAsks() == 0, "kept: Wi-Fi gone later changes nothing");

  trialStart(true);
  matterUp = true;
  hubhost::setIp("0.0.0.0");                             // Apple Home up, Wi-Fi not
  host::advanceMs(300000);
  carePass();
  CHECK(hubTrial && hubhost::rollbackAsks() == 0, "5 minutes exactly: still waiting");
  host::advanceMs(1);
  bool restarted = false;
  try { carePass(); } catch (host::Restarted &) { restarted = true; }
  CHECK(restarted && host::slots().state == host::SLOT_GONE_BACK && hubhost::rollbackAsks() == 1, "not up 5 minutes after the start: back to the firmware before");

  trialStart(false);
  matterUp = false;
  host::advanceMs(300001);
  carePass();
  CHECK(hubhost::rollbackAsks() == 1 && hubTrial && host::lastLog().find("cannot go back (ESP_ERR_OTA_ROLLBACK_FAILED)") != std::string::npos, "nothing to go back to: refused, logged, still on trial");
  host::advanceMs(15000);
  carePass();
  host::advanceMs(15000);
  carePass();
  CHECK(hubhost::rollbackAsks() == 1, "a refused go-back is asked once");
  matterUp = true;
  carePass();
  host::advanceMs(60001);
  carePass();
  CHECK(!hubTrial && host::slots().state == host::SLOT_KEPT, "both up later for a minute: kept the normal way");
  hubhost::appVersion() = "0.3.4";
  host::slots() = keep;
}

static ThreadChild kid(uint8_t n) {
  ThreadChild k = {};
  k.rloc16 = (uint16_t)(0x2c00 + n);
  for (int i = 0; i < 8; i++) k.ext[i] = (uint8_t)(0x10 * n + i);
  k.age = 3; k.timeout = 240;
  return k;
}
static void testThreadAndScan() {
  firstStart();
  host::advanceMs(30001);
  CHECK(carePass() == 5000 && fakeBle.scans == 1 && fakeBle.lastDur == 4000, "30 s after the start: a Bluetooth scan of 4 s; the next round in 5 s");
  host::advanceMs(5000);
  carePass();
  CHECK(fakeBle.scans == 1, "5 s later: no scan");
  host::advanceMs(30000);
  carePass();
  CHECK(fakeBle.scans == 2, "after 30 s: another");
  fakeBle.err = 3;
  bleScan();
  CHECK(host::lastLog() == "W hub: Bluetooth scan did not start (3)", "a scan that did not start: logged");
  host::advanceMs(60000);
  CHECK(carePass() == 15000, "past 90 s after the start: the next round in 15 s");

  firstStart();
  fakeThread.now.role = 4;
  fakeThread.now.channel = 15;
  fakeThread.now.scope = 7;
  fakeThread.now.kids = {kid(1), kid(2)};
  hubhost::hubBoard().sent.clear();
  carePass();
  CHECK(host::lastLog() == "I hub: Thread: role 4, channel 15, 2 children", "who is on Thread: logged");
  const std::vector<hubhost::Dgram> &s = hubhost::sent();
  bool hellos = s.size() == 2;
  for (size_t i = 0; hellos && i < 2; i++) {
    const uint8_t *a = (const uint8_t *)&s[i].peer.sin6_addr;
    ThreadChild k = kid((uint8_t)(i + 1));
    hellos = a[0] == 0xfe && a[1] == 0x80 && a[8] == (k.ext[0] ^ 0x02) && !memcmp(a + 9, k.ext + 1, 7) && s[i].peer.sin6_scope_id == 7 &&
             ntohs(s[i].peer.sin6_port) == HUB_PORT && s[i].bytes == std::string("H\0\0", 3);
  }
  CHECK(hellos, "no controller heard lately: a hello to each device attached, at its link-local address");
  carePass();
  CHECK(host::lastLog().find("I hub:   child 2c02 ext 20212223 age 3 s timeout 240 s") == 0, "the same again: each device logged, the Thread line not");
  fakeThread.now.kids = {kid(1)};
  carePass();
  CHECK(host::lastLog() == "I hub: Thread: role 4, channel 15, 1 child", "one device: logged again");
  fakeThread.now.kids.clear();
  fakeThread.now.role = 3;
  carePass();
  CHECK(host::lastLog() == "I hub: Thread: role 3, channel 15, 0 children", "a new role: logged again");
  for (uint8_t i = 1; i <= 9; i++) fakeThread.now.kids.push_back(kid(i));
  hubhost::hubBoard().sent.clear();
  carePass();
  CHECK(hubhost::sent().size() == 8, "nine attached: hellos to the first eight");
  onLink(1, "a0b1c2d3e4f5");
  ctrls[1].seen = ms();
  hubhost::hubBoard().sent.clear();
  carePass();
  bool none = true;
  for (auto &d : hubhost::sent()) none = none && d.bytes[0] != 'H';
  CHECK(none, "a controller heard in the last minute: no hellos");
  ctrls[1].used = false;
  sock = -1;
  fakeThread.now.kids = {kid(1)};
  host::espLog('I', "t", "-");
  helloTo(kid(1).ext, 7);
  CHECK(host::lastLog().find("hello not sent") != std::string::npos, "a hello the socket did not take: logged");
}

static void testCareControllers() {
  firstStart();
  host::advanceMs(100000);
  onLink(0, "a0b1c2d3e4f5");
  ctrls[0].seen = ms() - 1199999;
  ctrlAnswer = "{\"ok\":1}";
  carePass();
  CHECK(announcedOnes() == std::vector<int>{0}, "heard in the last 20 minutes, not announced: announced");
  ctrls[0].announced = true;
  ctrls[0].seen = ms();
  hubhost::hubBoard().services["A0B1C2D3E4F5 via Tilt Hub._tilt._tcp"] = hubhost::Service();
  host::advanceMs(1500000);
  carePass();
  CHECK(ctrls[0].announced, "quiet for 25 minutes exactly: still announced");
  host::advanceMs(2);
  carePass();
  CHECK(!ctrls[0].announced && hubhost::hubBoard().removed == std::vector<std::string>{"A0B1C2D3E4F5 via Tilt Hub._tilt._tcp"}, "quiet for longer: no longer announced on Bonjour");
  CHECK(host::lastLog() == "I hub: a0b1c2d3e4f5 quiet: no longer announced" && announcedOnes().empty(), "logged; too quiet to be announced again");

  firstStart();
  FakeCtl &f = onLink(2, "0011223344ff");
  ctrls[2].s.keyState = KEY_NONE;
  f.realJoin = true;
  carePass();
  CHECK(askCalls == 1 && askSlot == 2 && ctrls[2].s.keyState == KEY_ASKED, "no key on it yet: a Join request as Tilt Hub");
  int calls = ctrlCalls;
  ctrlAnswer = "{\"ok\":1}";
  carePass();
  CHECK(ctrlCalls == calls + 1 && ctrlGot == "/api/s" && ctrls[2].s.keyState == KEY_IN, "waiting to be let in: asked again with /api/s (let in)");
  ctrls[2].addrOk = false;
  calls = ctrlCalls;
  ctrls[2].s.keyState = KEY_NONE;
  carePass();
  CHECK(askCalls == 1, "no address for it: skipped");
}

static void testNewNearby() {
  firstStart();
  host::advanceMs(1000);
  const uint8_t a[6] = {1, 2, 3, 4, 5, 6};
  const uint8_t *tiltNew = (const uint8_t *)"Tilt new";
  bleHeard(a, -60, nullptr, 0);
  bleHeard(a, -60, (const uint8_t *)"Tilt ne", 7);
  bleHeard(a, -60, (const uint8_t *)"Tilt old", 8);
  CHECK(!newNearby(), "no name, another length, another name: nothing");
  bleHeard(a, -60, tiltNew, 8);
  CHECK(newNearby() && newOnes[0].rssi == -60 && !memcmp(newOnes[0].addr, a, 6) && newOnes[0].seen == ms(), "\"Tilt new\": a new controller nearby");
  CHECK(host::lastLog() == "I hub: new controller nearby (Bluetooth 06:05:04:03:02:01, -60 dBm)", "logged with its address");
  host::espLog('I', "t", "-");
  host::advanceMs(1000);
  bleHeard(a, -50, tiltNew, 8);
  CHECK(newOnes[0].rssi == -50 && newOnes[0].seen == ms() && !newOnes[1].seen && host::lastLog() == "I t: -", "heard again: the same place, its signal and time, not logged again");
  for (uint8_t i = 1; i <= 6; i++) {
    uint8_t b[6] = {9, 9, 9, 9, 9, i};
    host::advanceMs(1000);
    bleHeard(b, -70, tiltNew, 8);
  }
  bool gone = true;
  for (auto &n : newOnes) gone = gone && memcmp(n.addr, a, 6);
  CHECK(gone, "six more: the one heard longest ago makes room");
  host::advanceMs(299000);
  CHECK(newNearby() && !newNearby(1000), "within 5 minutes: nearby; not within a second");
  host::advanceMs(6000);
  CHECK(!newNearby(), "none heard in the last 5 minutes: none nearby");
  firstStart();
  bleHeard(a, -60, tiltNew, 8);
  CHECK(newOnes[0].seen == 1, "heard at the start: time 1, not 0 (0 is none)");
}

// The care task's start (careFirst): no Wi-Fi 20 s after the start, the networks in range on the USB log.
static void testCareFirst() {
  firstStart();
  careFirst();
  CHECK(ms() == 20000 && hubhost::hubBoard().wifiDisconnects == 0 && hubhost::hubBoard().wifiConnects == 0, "Wi-Fi up after 20 s: nothing");
  firstStart();
  hubhost::setIp("0.0.0.0");
  for (int i = 0; i < 21; i++) hubhost::hubBoard().aps.push_back(hubhost::WifiAp{"net" + std::to_string(i), 1 + i % 11, -40 - i});
  careFirst();
  CHECK(hubhost::hubBoard().wifiDisconnects == 1 && hubhost::hubBoard().wifiConnects == 1 && hubhost::hubBoard().scanHidden, "no Wi-Fi: let go, a scan with hidden networks, joined again");
  CHECK(host::lastLog() == "W hub:   'net19' channel 9 -59 dBm", "each network logged, the first 20");
  firstStart();
  hubhost::setIp("0.0.0.0");
  hubhost::hubBoard().scanFails = true;
  careFirst();
  CHECK(host::lastLog() == "W hub: no Wi-Fi, and the scan did not start" && hubhost::hubBoard().wifiConnects == 1, "a scan that does not start: logged, joined again");
}

// ---- what the app asks the hub (hub_api.h)
// A request as the web server hands it to a handler: its method, URL and body.
static httpd_req_t reqOf(int method, const std::string &uri, const std::string &body = "") {
  httpd_req_t r = requestOf(body);
  r.method = method;
  strlcpy(r.uri, uri.c_str(), sizeof r.uri);
  return r;
}
static std::string wireFile(const std::string &dir, const char *name) {
  std::ifstream f(dir + "/" + name);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
// What the fixture x says is in y: every key of an object with the same value (more keys in y are fine: what the
// hub adds), every item of a list in order, any other value the same. Where it is not, or "" if it is.
static std::string notIn(const cJSON *x, const cJSON *y, const std::string &at) {
  if (!y) return at + ": missing";
  if (cJSON_IsObject(x)) {
    if (!cJSON_IsObject(y)) return at + ": not an object";
    for (const cJSON *k = x->child; k; k = k->next) {
      std::string bad = notIn(k, cJSON_GetObjectItemCaseSensitive(y, k->string), at + "." + k->string);
      if (!bad.empty()) return bad;
    }
    return "";
  }
  if (cJSON_IsArray(x)) {
    if (!cJSON_IsArray(y) || cJSON_GetArraySize(x) != cJSON_GetArraySize(y)) return at + ": not a list of the same length";
    for (int i = 0; i < cJSON_GetArraySize(x); i++) {
      std::string bad = notIn(cJSON_GetArrayItem(x, i), cJSON_GetArrayItem(y, i), at + "[" + std::to_string(i) + "]");
      if (!bad.empty()) return bad;
    }
    return "";
  }
  char *px = cJSON_PrintUnformatted(x), *py = cJSON_PrintUnformatted(y);
  std::string bad = strcmp(px, py) ? at + ": " + px + " / " + py : "";
  free(px);
  free(py);
  return bad;
}
// The fixture `fix` is all in `got` (both JSON; notIn): where it is not, or "" if it is.
static std::string firstDiffering(const std::string &fix, const std::string &got) {
  cJSON *a = cJSON_Parse(fix.c_str()), *b = cJSON_Parse(got.c_str());
  std::string bad = !a ? "(the fixture is not JSON)" : !b ? "(the answer is not JSON)" : notIn(a, b, "");
  if (a) cJSON_Delete(a);
  if (b) cJSON_Delete(b);
  return bad;
}
// A sealed command from phone p, the way the app sends it (secDo): the answer opened, or the refusal as it came.
static std::string cmdOf(SimPhone &p, const std::string &cmd, int *status = nullptr) {
  std::string frame = p.seal(cmd, hboot), resp;
  int st = sec(frame, resp, "secDo (a command): the lock is free");
  if (status) *status = st;
  return st == 200 ? p.open(frame, resp) : resp;
}
// A hub with alerts running (as app_main starts it), an Owner (o) and a Guest (g) let in to every controller.
static void ownerAndGuest(SimPhone &o, SimPhone &g) {
  cloudFirstStart();
  host::advanceMs(5000);
  std::string out, resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  CHECK(pair(g.body("Guest"), out, true, "pairDo (a Guest asks): the lock is free") == 200 && g.finish(out, ""), "a phone asks to join");
  xSemaphoreTake(keyMx, portMAX_DELAY);
  PeopleResult r = people.apply(PO_APPROVE, slotOf(o), g.cid);
  xSemaphoreGive(keyMx);
  CHECK(r.err == nullptr && people.role(slotOf(g)) == HUB_GUEST, "the Owner lets it in: a Guest");
}

// The relay to a controller: which paths go through, the hello from memory, the status passed back.
static void testRelay() {
  firstStart();
  FakeCtl &f = onLink(0, "a0b1c2d3e4f5");
  httpd_req_t r = reqOf(HTTP_GET, "/c/ffffffffffff/x/hello");
  CHECK(hRelay(&r) == ESP_OK && r.status == "410 Gone" && field(r.sent, "err") == "not on this hub", "an id the hub does not know: 410");
  ctrls[1].used = true;
  strlcpy(ctrls[1].s.id, "001122334455", sizeof ctrls[1].s.id);
  r = reqOf(HTTP_GET, "/c/001122334455/x/hello");
  hRelay(&r);
  CHECK(r.status == "504 Gateway Timeout" && field(r.sent, "err") == "the controller has not checked in yet", "known, not heard since the start: 504");
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x/pair", "{}");
  hRelay(&r);
  CHECK(r.status == "404 Not Found" && field(r.sent, "err") == "not through the hub", "/x/pair: not through the hub (Bluetooth only), 404");
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x");
  hRelay(&r);
  CHECK(r.status == "404 Not Found", "/x by GET: 404");
  size_t sentBefore = hubhost::sent().size();
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x", std::string(2201, 'x'));
  hRelay(&r);
  CHECK(r.status == "400 Bad Request" && field(r.sent, "err") == "too big", "a body over 2200 bytes: 400");
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x", "short");
  r.content_len = 100;
  CHECK(hRelay(&r) == ESP_FAIL && r.sends == 0, "the connection closes before the body is in: the request fails");
  CHECK(hubhost::sent().size() == sentBefore, "none of those reached the controller");
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/api/update", "");
  hRelay(&r);
  CHECK(r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos, "POST /api/update: the firmware upload (hUpload)");

  SimPhone p;
  memcpy(p.key, f.key, 32);
  memcpy(p.cid, f.cid, 8);
  std::string frame = p.seal("/api/state", f.boot);
  ctrlAnswer = "{\"ok\":1,\"pct\":80}";
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x?t=1", frame);
  r.timeouts = 1;
  r.piece = 10;
  CHECK(hRelay(&r) == ESP_OK && r.status == "200 OK" && r.type == "application/octet-stream" && r.headers["Cache-Control"] == "no-store",
        "a sealed command: passed on, its sealed answer back as it came (a slow body, a query on the URL)");
  CHECK(!f.got.empty() && f.got.back() == "X/api/state" && p.open(frame, r.sent) == ctrlAnswer, "the controller opens it; the phone opens the answer");
  f.status = 401;
  f.text = "{\"err\":\"not paired\"}";
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x", p.seal("/api/state", f.boot));
  hRelay(&r);
  CHECK(r.status == "401 Unauthorized" && r.type == "application/json" && r.sent == f.text, "the controller's refusal: its status and words passed back");
  f.status = 200;

  size_t asked = f.got.size();
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x/hello");
  hRelay(&r);
  CHECK(f.got.size() == asked + 1 && f.got.back() == "H" && r.status == "200 OK" && r.sent == helloOf(f) && r.type == "application/json",
        "a hello with none in memory: the controller's own");
  Ctrl &k = ctrls[0];
  k.hello = "{\"id\":\"a0b1c2d3e4f5\",\"mem\":1}";
  strlcpy(k.pushBoot, "b0000000", sizeof k.pushBoot);
  strlcpy(k.helloBoot, "b0000000", sizeof k.helloBoot);
  k.seen = ms();
  asked = f.got.size();
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x/hello?again=1");
  hRelay(&r);
  CHECK(f.got.size() == asked && r.sent == k.hello && r.type == "application/json" && r.headers["Cache-Control"] == "no-store", "a hello in memory, the same start of the controller: from memory");
  strlcpy(k.pushBoot, "b0000001", sizeof k.pushBoot);
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x/hello");
  hRelay(&r);
  CHECK(f.got.size() == asked + 1 && r.sent == helloOf(f), "the controller started again since: asked");
  strlcpy(k.pushBoot, "b0000000", sizeof k.pushBoot);
  k.seen = ms();
  host::advanceMs(1200000);
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x/hello");
  hRelay(&r);
  CHECK(f.got.size() == asked + 2, "not heard for 20 minutes: asked");

  askAnswer = "{\"ok\":1,\"wait\":1}";
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x/ask", "{\"pub\":\"x\"}");
  hRelay(&r);
  CHECK(askGot == "A{\"pub\":\"x\"}" && r.status == "200 OK" && r.sent == askAnswer && r.type == "application/json", "/x/ask: a Join request passed on");
  f.answers['R'] = {403, "{\"err\":\"not now\"}"};
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x/recover", "{}");
  hRelay(&r);
  CHECK(f.got.back() == "R{}" && r.status == "403 Forbidden" && r.sent == "{\"err\":\"not now\"}", "/x/recover: passed on, its status back");
  f.answers['Q'] = {200, "{\"turn\":1}"};
  r = reqOf(HTTP_GET, "/c/a0b1c2d3e4f5/x/recstate");
  hRelay(&r);
  CHECK(f.got.back() == "Q" && r.sent == "{\"turn\":1}", "/x/recstate: passed on");

  f.quiet = 2;
  uint32_t t0 = ms();
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x/ask", "{}");
  hRelay(&r);
  CHECK(r.status == "504 Gateway Timeout" && field(r.sent, "err") == "the controller did not answer through the hub", "no answer: 504");
  CHECK(ms() - t0 >= 8000, "a Join request waits 4 seconds for each of two tries");
  f.quiet = 2;
  t0 = ms();
  r = reqOf(HTTP_POST, "/c/a0b1c2d3e4f5/x", p.seal("/api/state", f.boot));
  hRelay(&r);
  CHECK(r.status == "504 Gateway Timeout" && ms() - t0 >= 5000 && ms() - t0 < 8000, "a command waits 2.5 seconds for each try");
}

// What the hub tells its people: /api/info, as the app reads it (firmware/blinds_matter/test/wire/hub_info.json).
static void testInfo(const std::string &wireDir) {
  std::string fix = wireFile(wireDir, "hub_info.json");
  CHECK(!fix.empty(), "wire/hub_info.json reads");
  SimPhone o, g;
  ownerAndGuest(o, g);
  std::string keepVersion = hubhost::appVersion();
  hubhost::appVersion() = "0.3.5";
  hubhost::setIp("192.168.1.40");
  hubhost::hubBoard().apRssi = -52;
  matterUp = true;
  inHome = true;
  fm().hs = {{1, 4937, 0x12345678, "Home"}};
  host::advanceMs(5321400 - ms());
  FakeCtl &f = onLink(0, "a1b2c3d4e5f6");
  (void)f;
  Ctrl &a = ctrls[0];
  strlcpy(a.name, "Den \"Caf\xc3\xa9\"", sizeof a.name);
  strlcpy(a.fw, "2.2.1", sizeof a.fw);
  unhex("0011223344556677", a.s.cid, 8);
  a.seen = ms() - 4000;
  a.pct = 82; a.low = 0; a.otaSt = OTA_NONE; a.otaPct = 0; a.chg = 1; a.src = 2; a.own = 1;
  a.s.ep[0] = 2; a.s.ep[1] = 3; a.s.ep[2] = 4;
  ThreadChild kid = {};
  memcpy(kid.ext, (const uint8_t *)&a.addr.sin6_addr + 8, 8);
  kid.ext[0] ^= 0x02;
  kid.avgRssi = -61; kid.lqiIn = 3;
  ThreadChild other = kid;
  other.ext[7] ^= 1; other.avgRssi = -90; other.lqiIn = 1;
  fakeThread.now.channel = 15;
  fakeThread.now.kids = {other, kid};
  Ctrl &b = ctrls[1];
  b.used = true;
  strlcpy(b.s.id, "0a0b0c0d0e0f", sizeof b.s.id);
  strlcpy(b.name, "Den", sizeof b.name);
  strlcpy(b.fw, "2.2.0", sizeof b.fw);
  b.s.keyState = KEY_NONE; b.seen = 0; b.pct = 0; b.low = 0; b.addrOk = false;
  b.otaSt = OTA_FAILED; b.otaPct = 37;
  strlcpy(b.otaErr, "the controller stopped answering", sizeof b.otaErr);
  b.chg = -1; b.src = -1; b.own = 0;
  const uint8_t ble[6] = {0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa};
  memcpy(newOnes[0].addr, ble, 6);
  newOnes[0].rssi = -70; newOnes[0].seen = ms() - 12000;
  memcpy(newOnes[1].addr, ble, 6);
  newOnes[1].addr[0] = 0x11; newOnes[1].rssi = -60; newOnes[1].seen = ms() - 300001;   // heard over 5 minutes ago
  std::string info = cmdOf(o, "/api/info");
  std::string diff = firstDiffering(fix, info);
  CHECK(diff.empty(), ("/api/info as an Owner: every field of wire/hub_info.json, the same " + diff).c_str());
  CHECK(field(info, "topic") == hexOf(htopic, 16) && numField(info, "heap") == 180000 && numField(info, "heapMin") == 150000,
        "an Owner also gets the hub's alert topic, and the free memory");
  CHECK(!fakeThread.now.kids.empty() && !fm().locked, "the Matter lock free again");

  std::string guest = cmdOf(g, "/api/info");
  CHECK(guest.find("\"c\":[{\"id\":\"a1b2c3d4e5f6\"") != std::string::npos && guest.find("0a0b0c0d0e0f") != std::string::npos &&
        guest.find("\"new\":[]") != std::string::npos && field(guest, "topic").empty(), "a Guest let in to every controller: all of them; no new ones nearby, no alert topic");
  Rooms one;
  one.all = false; one.n = 1;
  strlcpy(one.ids[0], "a1b2c3d4e5f6", sizeof one.ids[0]);
  people.setRooms(slotOf(g), one);
  guest = cmdOf(g, "/api/info");
  CHECK(guest.find("a1b2c3d4e5f6") != std::string::npos && guest.find("0a0b0c0d0e0f") == std::string::npos, "a Guest with one controller: only that one");
  hubhost::hubBoard().joined = false;
  hubhost::setIp("0.0.0.0");
  info = cmdOf(o, "/api/info");
  CHECK(numField(info, "wifi") == 0 && field(info, "ip") == "0.0.0.0", "off Wi-Fi: no signal, no address");
  hubhost::hubBoard().noStation = true;
  CHECK(field(cmdOf(o, "/api/info"), "ip") == "0.0.0.0", "no Wi-Fi interface at all: no address");
  hubhost::appVersion() = keepVersion;
}

// The people list, as the app reads it (firmware/blinds_matter/test/wire/keys.json): an Owner, a Guest and a phone
// that waits, asked by the Owner.
static void testPeopleList(const std::string &wireDir) {
  std::string fix = wireFile(wireDir, "keys.json");
  CHECK(!fix.empty(), "wire/keys.json reads");
  HubKey keys[HUB_KEYS] = {};
  const char *ids[3] = {"0102030405060708", "a1b2c3d4e5f60718", "ffeeddccbbaa9988"};
  const char *names[3] = {"Mom\xe2\x80\x99s \"caf\xc3\xa9\"", "Den\\Kid", "Guest"};
  for (int i = 0; i < 3; i++) {
    keys[i].used = i == 2 ? HK_ASKED : HK_IN;
    keys[i].role = i == 0;
    unhex(ids[i], keys[i].id, 8);
    strlcpy(keys[i].name, names[i], sizeof keys[i].name);
    for (int b = 0; b < 32; b++) keys[i].key[b] = (uint8_t)(i * 50 + b);
  }
  for (uint32_t n = 0; askCode(keys[2].key) != "0427" && n < 1000000; n++) memcpy(keys[2].key, &n, 4);   // the waiting phone's code
  CHECK(askCode(keys[2].key) == "0427", "a key whose 4-digit code is the fixture's");
  host::wipeFlash();
  host::putFlashBlob("hub", "hkeys", keys, sizeof keys);
  start();
  SimPhone mom;
  memcpy(mom.cid, keys[0].id, 8);
  memcpy(mom.key, keys[0].key, 32);
  std::string list = cmdOf(mom, "/api/keys");
  CHECK(firstDiffering(fix, list).empty(), ("/api/keys: the same as wire/keys.json " + firstDiffering(fix, list)).c_str());
}

// Long uptime (issue #311): an allowance nobody used stays closed 2^31 ms and 2^32 ms after it ran out, and keeps
// cloudBusy false. The old 32-bit end with a signed compare read it as open again (the owner gate passed).
static void testAllowanceLongUptime() {
  const int64_t B31 = 1LL << 31, B32 = 1LL << 32;
  SimPhone o, g;
  ownerAndGuest(o, g);
  updatable(1);
  hubhost::wipeSpare();
  testKeyOwn();
  std::string hub = ownFile("tilt_hub", "0.3.9", 120000);
  std::string file = fileOf("tilt-2.3.0.bin.signed");
  httpd_req_t r;
  CHECK(cmdOf(o, "/api/hubupdate") == "{\"ok\":1}", "an Owner allows a hub update");
  host::advanceMs(300000 + B31);
  r = requestOf(hub);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos && hubhost::spare().writes == 0 && !cloudBusy(),
        "nobody uploads, 5 minutes + 2^31 ms later: 403, nothing written, not busy");
  host::advanceMs(B32 - B31);
  r = requestOf(hub);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden" && hubhost::spare().writes == 0 && !cloudBusy(), "and 2^32 ms after it: the same");

  CHECK(cmdOf(o, "/api/upload?id=a0b1c2d3e4f5") == "{\"ok\":1}", "an Owner allows an upload for a controller");
  host::advanceMs(300000 + B31);
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos && hubhost::spare().writes == 0 && otaFor == -1 && !cloudBusy(),
        "nobody uploads, 5 minutes + 2^31 ms later: 403, nothing written or sent, not busy");
  host::advanceMs(B32 - B31);
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden" && hubhost::spare().writes == 0 && otaFor == -1 && !cloudBusy(), "and 2^32 ms after it: the same");

  // Never allowed, on a hub up 2^31 ms and then 2^32 ms.
  updateStart();
  updatable(1);
  for (int64_t at : {B31, B32}) {
    host::advanceMs(at - host::nowUs() / 1000);
    r = requestOf(hub);
    hHubUpdate(&r);
    httpd_req_t u = requestOf(file);
    hUpload(&u, 1);
    CHECK(r.status == "403 Forbidden" && u.status == "403 Forbidden" && !cloudBusy(), "never allowed, long up: both 403, not busy");
  }

  // Still opens: for 5 minutes, one upload each.
  ownerAndGuest(o, g);
  updatable(1);
  hubhost::wipeSpare();
  testKeyOwn();
  CHECK(cmdOf(o, "/api/hubupdate") == "{\"ok\":1}" && hubUpdate.left(uptimeMs()) == 300000, "/api/hubupdate: open for 5 minutes");
  host::advanceMs(299999);
  r = requestOf(hub);
  CHECK(hHubUpdate(&r) == ESP_OK && r.status == "200 OK", "a good file 299999 ms later: taken");
  r = requestOf(hub);
  hHubUpdate(&r);
  CHECK(r.status == "403 Forbidden", "one more right after: 403 (one per allowance)");
  testKeyFiles();
  CHECK(cmdOf(o, "/api/upload?id=a0b1c2d3e4f5") == "{\"ok\":1}" && ctrls[1].upload.left(uptimeMs()) == 300000, "/api/upload: open for 5 minutes");
  host::advanceMs(299999);
  r = requestOf(file);
  CHECK(hUpload(&r, 1) == ESP_OK && r.status == "200 OK", "a good file 299999 ms later: taken");
  otaFor = -1;
  r = requestOf(file);
  hUpload(&r, 1);
  CHECK(r.status == "403 Forbidden", "one more right after: 403 (one per allowance)");
}

// Every command in hubCommand, as an Owner and as a Guest.
static void testHubCommands() {
  SimPhone o, g;
  ownerAndGuest(o, g);
  onLink(1, "a0b1c2d3e4f5");
  const char *ownerOnly[] = {"/api/light?l=15&v=1", "/api/net", "/api/mem", "/api/testalert", "/api/hubupdate", "/api/upload?id=a0b1c2d3e4f5",
                             "/api/homecode", "/api/sharecode", "/api/backups", "/api/backup?id=a0b1c2d3e4f5", "/api/replace?old=a&new=b",
                             "/api/resetpeople", "/api/nosuch"};
  int waiting = alertsWaiting();
  for (const char *c : ownerOnly) {
    int st = 0;
    std::string a = cmdOf(g, c, &st);
    CHECK(st == 200 && field(a, "err") == "only the hub's owner can do that", (std::string("a Guest: ") + c + " refused").c_str());
  }
  CHECK(!lightTest.open(uptimeMs()) && !hubUpdate.open(uptimeMs()) && !ctrls[1].upload.open(uptimeMs()) && alertsWaiting() == waiting && hubOwned(), "a Guest's refused commands: nothing done");
  CHECK(cmdOf(g, "/api/keys").find("\"keys\":[") != std::string::npos, "a Guest may list the hub's people (hub_people.h)");
  const char *OK = "{\"ok\":1}";

  // the lights, by hand for a minute
  CHECK(cmdOf(o, "/api/light?l=15&v=1") == OK && host::board().level[15] == 1 && lightTest.left(uptimeMs()) == 60000, "/api/light l=15 v=1: the one-color LED on, the light test for a minute");
  CHECK(cmdOf(o, "/api/light?l=15&v=0") == OK && host::board().level[15] == 0, "l=15 v=0: off");
  CHECK(cmdOf(o, "/api/light?l=8&r=255&g=16&b=1") == OK && !colors.empty() && colors.back() == 0xFF1001, "l=8: the color light set");
  CHECK(field(cmdOf(o, "/api/light?l=3"), "err") == "l=15&v=0|1 or l=8&r=&g=&b=", "another light: how to ask");
  // the Thread network
  CHECK(field(cmdOf(o, "/api/net"), "err") == "no Thread network", "/api/net with no Thread network: said so");
  fakeThread.ds = {0x0e, 0x08, 0x00, 0x01};
  CHECK(field(cmdOf(o, "/api/net"), "ds") == "0e080001", "/api/net: the active dataset, in hex");
  // the memory
  hubhost::hubBoard().heap = hubhost::HeapInfo{111, 22, 333, 44, 5};
  std::string mem = cmdOf(o, "/api/mem");
  CHECK(numField(mem, "free") == 111 && numField(mem, "big") == 22 && numField(mem, "used") == 333 && numField(mem, "min") == 44 && numField(mem, "blocks") == 5,
        "/api/mem: free, the biggest block, used, the low point, blocks");
  CHECK(mem.find("\"tasks\":{\"cloud\":4096}") != std::string::npos, "and each task's stack low point");
  // a test alert, the hub's own update, a controller's
  CHECK(cmdOf(o, "/api/testalert") == OK && alertsWaiting() == waiting + 1, "/api/testalert: an alert to the hub's owners, queued");
  CHECK(cmdOf(o, "/api/hubupdate") == OK && hubUpdate.left(uptimeMs()) == 300000, "/api/hubupdate: one hub update, for 5 minutes");
  CHECK(cmdOf(o, "/api/upload?id=a0b1c2d3e4f5") == OK && ctrls[1].upload.left(uptimeMs()) == 300000, "/api/upload: one upload for that controller, for 5 minutes");
  CHECK(field(cmdOf(o, "/api/upload?id=ffffffffffff"), "err") == "no such controller", "/api/upload for an unknown id: said so");
  // the codes for the home apps (hub_matter.h)
  homeManual = "1234-567-8901";
  CHECK(field(cmdOf(o, "/api/homecode"), "code") == "1234-567-8901", "/api/homecode: the hub's own code (hub_matter.h homeCodeJson)");
  CHECK(field(cmdOf(o, "/api/sharecode"), "err") == "the hub's Matter is not running yet: try again in a minute", "/api/sharecode: a one-time code (hub_matter.h shareCodeJson)");
  // backups
  CHECK(cmdOf(o, "/api/backups") == "{\"ok\":1,\"b\":[]}", "/api/backups: none yet");
  BackupMeta m = {};
  strlcpy(m.id, "a0b1c2d3e4f5", sizeof m.id);
  strlcpy(m.name, "Den \"1\"", sizeof m.name);
  m.when = 1795319000;
  nvs_set_blob(nv, "bm0", &m, sizeof m);
  const uint8_t blob[3] = {1, 2, 0xab};
  nvs_set_blob(nv, "bk0", blob, sizeof blob);
  BackupMeta m2 = m;
  strlcpy(m2.id, "0011223344ff", sizeof m2.id);
  memset(m2.name, 'x', sizeof m2.name);          // not ended in flash: cut at 32
  nvs_set_blob(nv, "bm2", &m2, sizeof m2);
  nvs_set_blob(nv, "bm3", &m, 5);                // another size: not a backup
  std::string bl = cmdOf(o, "/api/backups");
  CHECK(bl == "{\"ok\":1,\"b\":[{\"id\":\"a0b1c2d3e4f5\",\"name\":\"Den \\\"1\\\"\",\"when\":1795319000},{\"id\":\"0011223344ff\",\"name\":\"" + std::string(32, 'x') + "\",\"when\":1795319000}]}",
        "/api/backups: each one's id, name and time");
  CHECK(cmdOf(o, "/api/backup?id=a0b1c2d3e4f5") == "{\"ok\":1,\"d\":\"0102ab\"}", "/api/backup: its blob, in hex");
  CHECK(field(cmdOf(o, "/api/backup?id=0011223344ff"), "err") == "no backup", "a backup with no blob: said so");
  CHECK(field(cmdOf(o, "/api/backup?id=ffffffffffff"), "err") == "no backup of that controller", "no backup of that controller: said so");
  CHECK(field(cmdOf(o, "/api/nosuch"), "err") == "unknown command", "anything else: unknown command");

  // the people: a Guest leaves, then every phone is forgotten (the hub says on Bonjour it has no owner)
  announceHub();
  const hubhost::Service *s = hubhost::service("Tilt Hub._tilthub._tcp");
  int sets = s ? s->sets : -1;
  CHECK(cmdOf(g, "/api/leave") == OK && slotOf(g) < 0, "/api/leave: the Guest is gone (hub_people.h)");
  s = hubhost::service("Tilt Hub._tilthub._tcp");
  CHECK(s && s->sets == sets + 1 && s->txt.at("owned") == "1", "a leave: the hub announced again, still owned");
  CHECK(cmdOf(o, "/api/resetpeople") == OK && !hubOwned(), "/api/resetpeople: no one left");
  s = hubhost::service("Tilt Hub._tilthub._tcp");
  CHECK(s && s->sets == sets + 2 && s->txt.at("owned") == "0", "announced again: no owner");
}

// A new controller takes an old one's place: the old one's Home tiles move over.
static void testReplace() {
  homeStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  plugIn(0, "a0b1c2d3e4f5", 0, 1);
  show(0);
  uint16_t oldTile = ctrls[0].s.ep[0];
  plugIn(1, "0011223344ff", 0, 1);
  show(1);
  uint16_t newTile = ctrls[1].s.ep[0];
  CHECK(oldTile && newTile && oldTile != newTile, "each has its own tile");
  CHECK(field(cmdOf(o, "/api/replace?old=ffffffffffff&new=0011223344ff"), "err") == "unknown controller", "an unknown old one: refused");
  CHECK(field(cmdOf(o, "/api/replace?old=0011223344ff&new=0011223344ff"), "err") == "unknown controller", "the same one twice: refused");
  CHECK(field(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344ff"), "err") == "only just after setup", "the new one never heard since the start: refused");
  ctrls[1].justMet.openFor(uptimeMs(), 900000);
  host::advanceMs(900001);
  CHECK(field(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344ff"), "err") == "only just after setup", "first heard over 15 minutes ago: refused");
  CHECK(ctrls[0].used && ctrls[1].s.ep[0] == newTile && fm().dropped.empty() && !fm().locked, "refused: nothing changed, the Matter lock free");
  ctrls[1].justMet.openFor(uptimeMs(), 900000);
  int lifts = fm().tiles[oldTile].lifts;
  CHECK(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344ff") == "{\"ok\":1}", "the new one met in the last 15 minutes: done");
  CHECK(fm().dropped == std::vector<uint16_t>{newTile} && ctrls[1].s.ep[0] == oldTile && ctrls[1].s.sep == 0 && ctrls[1].tileLift[0] == -1 && !ctrls[1].tileLabel[0][0],
        "the new one's own tile gone; it has the old one's tile and tile setting, shown afresh");
  CHECK(!ctrls[0].used && !ctrls[0].addrOk && findCtrl("a0b1c2d3e4f5") < 0 && !fm().locked, "the old one's place freed; the Matter lock free");
  CHECK(flashSaved(1).ep[0] == oldTile, "saved");
  CHECK(host::lastLog() == "I hub: 0011223344ff replaces a0b1c2d3e4f5 (Home tiles moved)", "logged");
  runMatter();
  CHECK(fm().tiles.count(oldTile) && fm().tiles[oldTile].lifts == lifts + 1 && fm().tiles[oldTile].label == "Den", "Home shows the new one on the old tile");

  matterUp = false;                              // Matter not running: no tiles to drop, no lock to take
  plugIn(0, "a0b1c2d3e4f6", 0, 1).s.ep[0] = 9;
  ctrls[0].justMet.openFor(uptimeMs(), 900000);
  CHECK(cmdOf(o, "/api/replace?old=0011223344ff&new=a0b1c2d3e4f6") == "{\"ok\":1}" && fm().dropped.size() == 1 && ctrls[0].s.ep[0] == oldTile,
        "Matter not running: the tiles move, none dropped");

  plugIn(1, "0011223344fe", 0, 1);               // a long uptime: the 15 minutes that ran out stay out
  ctrls[1].justMet.openFor(uptimeMs(), 900000);
  host::advanceMs((1LL << 32) + 1000);
  CHECK(field(cmdOf(o, "/api/replace?old=a0b1c2d3e4f6&new=0011223344fe"), "err") == "only just after setup" && ctrls[0].used,
        "first heard 2^32 ms + 1 s ago: refused, nothing moved");

  // The window opens on the first push since the start, for 15 minutes, and later pushes do not open it again.
  sockaddr_in6 at = addrAt(0x0d01);
  take(at, pushOf("0011223344fd", "a1b2c3d4", ",\"own\":0,\"b\":[]"));
  int n = findCtrl("0011223344fd");
  CHECK(n >= 0 && ctrls[n].met, "a new controller pushes: met");
  host::advanceMs(600000);
  take(at, pushOf("0011223344fd", "a1b2c3d4", ",\"own\":0,\"b\":[]"));
  host::advanceMs(299000);
  CHECK(ctrls[n].justMet.open(uptimeMs()), "pushed again 10 minutes in; 14 min 59 s after the first push: still open");
  host::advanceMs(1001);
  CHECK(field(cmdOf(o, "/api/replace?old=0011223344fe&new=0011223344fd"), "err") == "only just after setup", "15 minutes after the first push, not the last: refused");
  take(at, pushOf("0011223344fd", "a1b2c3d4", ",\"own\":0,\"b\":[]"));
  CHECK(field(cmdOf(o, "/api/replace?old=0011223344fe&new=0011223344fd"), "err") == "only just after setup" && ctrls[1].used, "one more push: still refused");
}

// Just before its 15 minutes, a controller met through a push may take an old one's place.
static void testReplaceJustInTime() {
  homeStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  plugIn(0, "a0b1c2d3e4f5", 0, 1);
  sockaddr_in6 at = addrAt(0x0d02);
  take(at, pushOf("0011223344fc", "a1b2c3d4", ",\"own\":0,\"b\":[]"));
  host::advanceMs(899000);
  CHECK(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344fc") == "{\"ok\":1}", "14 min 59 s after its first push: replaced");
}

// ---- a place on the hub (hub_store.h newPlace, cleanPlace): whichever way a controller gets one, nothing of the
// controller before it is left, and a freed place keeps nothing of the old one (#337).
static PushProof proofInFlash(int c) {
  PushProof p = {};
  std::vector<uint8_t> b = host::flashBlob("hub", "proof");
  if (b.size() == sizeof proofs) memcpy(&p, b.data() + c * sizeof(PushProof), sizeof p);
  return p;
}
// The first thing in place c that a clean place does not hold ("" none), its request lock `mx` kept. byHello: a hello
// answer filled in its address, short address, when it was heard and its name, so those are not looked at.
static std::string notClean(int c, SemaphoreHandle_t mx, bool byHello) {
  const Ctrl &k = ctrls[c];
  Saved none = {};
  if (byHello) strlcpy(none.id, k.s.id, sizeof none.id);
  if (memcmp(&k.s, &none, sizeof none)) return "its saved part (key, tiles)";
  if (!byHello && (k.used || k.addrOk || k.seen || k.name[0] || k.rloc)) return "used, its address or name";
  if (k.fw[0] || k.low || k.closeUp || k.cv) return "its firmware, under the cut-off, close up or settings checksum";
  if (k.pct != -1 || k.chg != -1 || k.src != -1 || k.sep != -1 || k.own != -1) return "battery, charging, source, tile setting or owner (not said)";
  for (int p = 0; p < PORTS; p++) {
    const Ctrl::B &b = k.b[p];
    if (b.name[0] || b.hid || b.ok || b.mov || b.tilt != INT32_MIN || b.tgt != INT32_MIN) return "a blind";
    if (k.tileLift[p] != -1 || k.tileOp[p] != -1 || k.tileLabel[p][0]) return "a tile shown in Home";
  }
  if (k.pushBoot[0] || !k.hello.empty() || k.helloBoot[0] || k.announced) return "its boot id, hello or announced";
  if (k.met || k.justMet.open(0) || k.pushN) return "when it was met, or its push count";   // open(0): ever opened
  if (k.otaSt || k.otaPct || k.otaErr[0]) return "its update state";
  if (k.upload.open(0) || k.topicAsk.open(0)) return "an upload allowance or a topic ask";
  if (k.mx != mx || !k.mx) return "its request lock";
  uint8_t b[4];
  if (links[c].boot(b)) return "the link's boot id";
  PushProof f = proofInFlash(c);
  if (proofs[c].on || proofs[c].bn || f.on || f.bn) return "its push proofs (in memory or flash)";
  return "";
}
// Everything a controller can leave in place c: what it said, Home, its link, its proofs, an allowance, a topic ask.
static void fillPlace(int c, const char *id) {
  FakeCtl &f = onLink(c, id);
  Ctrl &k = ctrls[c];
  strlcpy(k.name, "Old", sizeof k.name); strlcpy(k.fw, "2.2.0", sizeof k.fw);
  k.pct = 50; k.low = 1; k.chg = 1; k.src = 2; k.closeUp = 1; k.sep = 1; k.own = 1; k.cv = 77;
  for (int p = 0; p < PORTS; p++) {
    strlcpy(k.b[p].name, "Left", sizeof k.b[p].name);
    k.b[p].hid = 1; k.b[p].ok = 1; k.b[p].tilt = 10; k.b[p].tgt = 20; k.b[p].mov = 1;
    k.tileLift[p] = 30; k.tileOp[p] = 1; strlcpy(k.tileLabel[p], "Left", sizeof k.tileLabel[p]);
  }
  k.s.ep[0] = 7; k.s.sep = 1;
  strlcpy(k.pushBoot, "01020304", sizeof k.pushBoot); k.hello = "{}"; strlcpy(k.helloBoot, "01020304", sizeof k.helloBoot);
  k.announced = true; k.met = true; k.justMet.openFor(uptimeMs(), 900000); k.pushN = 9; k.seen = ms(); k.rloc = 5;
  k.otaSt = OTA_DONE; k.otaPct = 100; strlcpy(k.otaErr, "x", sizeof k.otaErr);
  allowUpload(c);
  ctrls[c].topicAsk.openFor(uptimeMs(), 600000);
  links[c].setBoot(f.boot);
  proofs[c] = {1, 42};
  proofsSave();
}

// A hello answer into a freed place: a clean place, and a replace waits for its own first push.
static void testHelloPlace() {
  firstStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  host::advanceMs(1000);
  onLink(1, "0011223344ff");
  fillPlace(0, "a0b1c2d3e4f5");
  SemaphoreHandle_t mx = ctrls[0].mx;
  ctrls[0].used = false;                         // freed, as an older hub left it
  sockaddr_in6 a = addrAt(0x1c00);
  take(a, dgEncode('h', 0, "200{\"id\":\"a0b1c2d3e4f6\",\"name\":\"New\"}"));
  CHECK(findCtrl("a0b1c2d3e4f6") == 0 && sameAddr(ctrls[0].addr, a) && !strcmp(ctrls[0].name, "New"), "a hello answer from a new controller: the freed place, its address and name");
  std::string why = notClean(0, mx, true);
  CHECK(why.empty(), ("a hello answer into a freed place: nothing of the old one (" + why + ")").c_str());
  CHECK(flashSaved(0).ep[0] == 0 && !strcmp(flashSaved(0).id, "a0b1c2d3e4f6"), "saved: its id, no tiles");
  CHECK(field(cmdOf(o, "/api/replace?old=0011223344ff&new=a0b1c2d3e4f6"), "err") == "only just after setup", "a replace before its first push: refused");
  take(a, pushOf("a0b1c2d3e4f6"));
  CHECK(cmdOf(o, "/api/replace?old=0011223344ff&new=a0b1c2d3e4f6") == "{\"ok\":1}", "after its first push: done");
}

// A replace empties the old one's place: off Bonjour, its proofs gone from flash, the place as a never-used one.
static void testReplaceEmpties() {
  firstStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  host::advanceMs(1000);
  fillPlace(0, "a0b1c2d3e4f5");
  announce(0);
  CHECK(hubhost::service(viaHub("a0b1c2d3e4f5")) && ctrls[0].announced, "the old one announced");
  SemaphoreHandle_t mx = ctrls[0].mx;
  onLink(1, "0011223344ff");
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  CHECK(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344ff") == "{\"ok\":1}", "replaced");
  CHECK(!hubhost::service(viaHub("a0b1c2d3e4f5")), "the old one's record off Bonjour");
  std::string why = notClean(0, mx, false);
  CHECK(why.empty(), ("the old one's place: as a never-used one (" + why + ")").c_str());
  CHECK(ctrls[1].s.ep[0] == 7 && ctrls[1].used, "the new one has its tile");
}

// A Guest the Owner let in (cmdOf, as the app does it), with the rooms in `rooms` ("ids=..." or "all=1").
static void guestIn(SimPhone &o, SimPhone &g, const std::string &rooms) {
  std::string out;
  host::advanceMs(11000);                        // a new ask waits 10 s after the last
  CHECK(pair(g.body("Guest"), out, true, "pairDo (a Guest asks): the lock is free") == 200 && g.finish(out, ""), "a phone asks to join");
  CHECK(cmdOf(o, "/api/approve?cid=" + hexOf(g.cid, 8) + "&ok=1&" + rooms) == "{\"ok\":1}", "the Owner lets it in");
}
// The rooms the person in `slot` has in the "hacc" blob in flash (what a restart reads).
static std::string roomsInFlash(int slot) {
  HubAccessFile f = {};
  std::vector<uint8_t> b = host::flashBlob("hub", "hacc");
  if (b.size() == sizeof f) memcpy(&f, b.data(), sizeof f);
  std::string s;
  for (auto &id : f.acc[slot].ids) if (id[0]) s += std::string(s.empty() ? "" : ",") + id;
  return s;
}
// A new controller replaces an old one: a Guest that had the old one ticked has the new one instead (#353).
static void testReplaceAccess() {
  firstStart();
  SimPhone o, g, h;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  const char *OLD = "a0b1c2d3e4f5", *NEW = "0011223344ff", *OTHER = "0a0b0c0d0e0f";
  plugIn(0, OLD, 0, 1);
  plugIn(1, NEW, 0, 1);
  plugIn(2, OTHER, 0, 1);
  guestIn(o, g, std::string("ids=") + OLD);
  guestIn(o, h, std::string("ids=") + OTHER);
  for (int c = 0; c < 3; c++) ctrls[c].seen = ms();
  CHECK(field(cmdOf(g, std::string("/api/join?id=") + NEW + "&pub=P"), "err") == "you cannot use that room", "before: the new one is not its room");
  std::string other = cmdOf(h, "/api/info");
  CHECK(field(cmdOf(o, std::string("/api/replace?old=") + OLD + "&new=" + NEW), "err") == "only just after setup", "a refused replace");
  CHECK(roomsInFlash(slotOf(g)) == OLD && people.mayUse(slotOf(g), OLD), "refused: its access still names the old one");
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  CHECK(cmdOf(o, std::string("/api/replace?old=") + OLD + "&new=" + NEW) == "{\"ok\":1}" && !host::held(keyMx), "replaced; keyMx given back");
  std::string info = cmdOf(g, "/api/info");
  CHECK(info.find(NEW) != std::string::npos && info.find(OLD) == std::string::npos, "the Guest's /api/info: the new one, not the old one");
  CHECK(cmdOf(o, "/api/keys").find(std::string("\"ids\":[\"") + NEW + "\"]") != std::string::npos, "the Owner's /api/keys: the new id for that Guest");
  CHECK(roomsInFlash(slotOf(g)) == NEW, "saved in hacc: it survives a restart");
  std::string after = cmdOf(h, "/api/info");
  CHECK(after.find(NEW) == std::string::npos && after.find(OTHER) != std::string::npos && after.size() == other.size(), "the other Guest: unchanged, not given the new one");
  askAnswer = "{\"pub\":\"P\",\"cid\":\"00000000000000aa\",\"check\":\"0011\",\"owner\":0,\"wait\":1}";
  ctrlAnswer = "{\"ok\":1}";
  ctrls[1].seen = ms();
  std::string join = cmdOf(g, std::string("/api/join?id=") + NEW + "&pub=P");
  CHECK(field(join, "cid") == "00000000000000aa" && field(join, "err").empty() && askSlot == 1 && ctrlGot == "/api/approve?cid=00000000000000aa&ok=1",
        "the Guest joins the new one: let in");
}

// A full hub, a new controller takes a quiet one's place (newPlace): the people's rooms, grants and jobs as they were.
static void testFullHubKeepsAccess() {
  firstStart();
  SimPhone o, g;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  hubhost::setIp("0.0.0.0");
  host::advanceMs(1000);
  const char *ids[MAX_CTRL] = {"000000000001", "000000000002", "000000000003", "000000000004"};
  for (int i = 0; i < MAX_CTRL; i++) take(addrAt(0x10 + i), pushOf(ids[i], "0a0b0c0d"));
  guestIn(o, g, std::string("ids=") + ids[3] + "," + ids[0]);
  uint8_t cid[8] = {0x51}, gone[8] = {9};
  xSemaphoreTake(keyMx, portMAX_DELAY);
  people.grantAdd(g.cid, ids[3], cid, 0, GP_NONE);
  people.grantAdd(gone, ids[3], cid, 0, GP_REVOKE);
  xSemaphoreGive(keyMx);
  std::vector<uint8_t> before = host::flashBlob("hub", "hacc");
  for (int i = 0; i < 3; i++) ctrls[i].s.keyState = KEY_IN;
  host::advanceMs(600001);
  take(addrAt(0x20), dgEncode('h', 0, "200{\"id\":\"aaaaaaaaaaaa\"}"));
  CHECK(findCtrl("aaaaaaaaaaaa") == 3, "the new one took the quiet place");
  CHECK(!before.empty() && host::flashBlob("hub", "hacc") == before && people.mayUse(slotOf(g), ids[3]) && people.jobs(ids[3]).size() == 1,
        "hacc byte for byte as before: rooms, grants, the waiting removal");
}

// A proven push from a new controller in a place whose proofs said boot count 42: taken.
static void testProvenInReusedPlace() {
  firstStart();
  host::setWallClock(1795319000);
  host::advanceMs(1000);
  fillPlace(0, "a0b1c2d3e4f5");
  onLink(1, "0011223344ff");
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  CHECK(replaceJson("a0b1c2d3e4f5", "0011223344ff") == "{\"ok\":1}", "the old one replaced: its place freed");
  sockaddr_in6 a = addrAt(3);
  take(a, pushOf("a0b1c2d3e4f6"));
  CHECK(findCtrl("a0b1c2d3e4f6") == 0, "a new controller: the freed place");
  FakeCtl &f = onLink(0, "a0b1c2d3e4f6");        // it lets the hub in
  f.at = a; ctrls[0].addr = a;
  uint8_t link[32], boot[4] = {0xa1, 0xb2, 0xc3, 0xd4};
  linkKey(f.key, link);
  std::string json = "{\"id\":\"a0b1c2d3e4f6\",\"boot\":\"a1b2c3d4\",\"bn\":1,\"pct\":33}";
  take(a, "S" + std::string(2, '\0') + pushPayload(json, 1, proof(link, Proof::CtlPush, boot, json + "1")));
  CHECK(ctrls[0].pct == 33 && proofs[0].on && proofs[0].bn == 1, "its proven push with boot count 1: taken");
}

// An Owner's upload allowance for the old controller does not count for the next one in its place.
static void testAllowanceNotCarried() {
  updateStart();
  host::advanceMs(1000);
  updatable(0);
  onLink(1, "0011223344ff");
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  allowUpload(0);
  CHECK(replaceJson("a0b1c2d3e4f5", "0011223344ff") == "{\"ok\":1}", "the old one replaced");
  take(addrAt(3), pushOf("a0b1c2d3e4f6", "a1b2c3d4", ",\"fw\":\"2.2.0\""));
  CHECK(findCtrl("a0b1c2d3e4f6") == 0, "a new controller in its place");
  httpd_req_t r = requestOf(fileOf("tilt-2.3.0.bin.signed"));
  hUpload(&r, 0);
  CHECK(r.status == "403 Forbidden" && r.sent.find("has to allow this update first") != std::string::npos && otaFor == -1, "a file for the new one: 403, the Owner has to allow it first");
}

// The new controller's alert topic is asked for in the next care round, not 10 minutes after the old one's.
static void testTopicAskNotCarried() {
  cloudFirstStart();
  ctrlAt(0, "a0b1c2d3e4f5", "Den");
  host::advanceMs(100000);
  ctrls[0].seen = ms();
  ctrlAnswer = "{}";
  care();
  CHECK(ctrlCalls == 1 && ctrlSlot == 0, "the old one's topic asked");
  host::advanceMs(60000);
  onLink(1, "0011223344ff");
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  CHECK(replaceJson("a0b1c2d3e4f5", "0011223344ff") == "{\"ok\":1}", "the old one replaced");
  take(addrAt(3), pushOf("a0b1c2d3e4f6"));
  CHECK(findCtrl("a0b1c2d3e4f6") == 0, "a new controller in its place");
  ctrlAt(0, "a0b1c2d3e4f6", "Hall");             // let in
  ctrls[0].seen = ms();
  care();
  CHECK(ctrlCalls == 2 && ctrlSlot == 0 && ctrlGot == "/api/s", "the next care round asks for its topic");
}

// A full hub and a hello answer: the push path's take-over rule, and a clean place.
static void testHelloFullHub() {
  firstStart();
  hubhost::setIp("0.0.0.0");                     // off Wi-Fi: none is announced on its own
  host::advanceMs(1000);
  const char *ids[MAX_CTRL] = {"000000000001", "000000000002", "000000000003", "000000000004"};
  for (int i = 0; i < MAX_CTRL; i++) take(addrAt(0x10 + i), pushOf(ids[i], "0a0b0c0d", ",\"pct\":60,\"fw\":\"2.2.0\""));
  SemaphoreHandle_t mx = ctrls[3].mx;
  take(addrAt(0x20), dgEncode('h', 0, "200{\"id\":\"aaaaaaaaaaaa\"}"));
  CHECK(findCtrl("aaaaaaaaaaaa") < 0, "full, every one heard in the last 10 minutes: no place");
  ctrls[0].s.keyState = KEY_IN;
  ctrls[1].s.ep[0] = 4;
  ctrls[2].announced = true;
  host::advanceMs(600001);
  uint8_t old[4] = {1, 2, 3, 4};
  links[3].setBoot(old);
  proofs[3] = {1, 42};
  proofsSave();
  take(addrAt(0x20), dgEncode('h', 0, "200{\"id\":\"aaaaaaaaaaaa\"}"));
  CHECK(findCtrl("aaaaaaaaaaaa") == 3 && findCtrl(ids[3]) < 0, "full, one never let in and quiet for 10 minutes: a hello answer takes its place");
  std::string why = notClean(3, mx, true);
  CHECK(why.empty(), ("and the place is clean (" + why + ")").c_str());
}

// A full hub where the only place that may be taken over is the one being updated: no place for a new controller,
// by a hello answer or a push, until the update ends.
static void testNoPlaceWhileUpdating() {
  firstStart();
  hubhost::setIp("0.0.0.0");                     // off Wi-Fi: none is announced on its own
  host::advanceMs(1000);
  const char *ids[MAX_CTRL] = {"000000000001", "000000000002", "000000000003", "000000000004"};
  for (int i = 0; i < MAX_CTRL; i++) take(addrAt(0x10 + i), pushOf(ids[i], "0a0b0c0d"));
  ctrls[0].s.keyState = KEY_IN;
  ctrls[1].s.ep[0] = 4;
  ctrls[2].announced = true;
  host::advanceMs(600001);
  otaFor = 3;
  take(addrAt(0x20), dgEncode('h', 0, "200{\"id\":\"aaaaaaaaaaaa\"}"));
  take(addrAt(0x21), pushOf("bbbbbbbbbbbb"));
  CHECK(findCtrl("aaaaaaaaaaaa") < 0 && findCtrl("bbbbbbbbbbbb") < 0 && findCtrl(ids[3]) == 3, "the only stale place is being updated: no place, by a hello answer or a push; the old one stays");
  otaFor = -1;
  take(addrAt(0x20), dgEncode('h', 0, "200{\"id\":\"aaaaaaaaaaaa\"}"));
  CHECK(findCtrl("aaaaaaaaaaaa") == 3 && findCtrl(ids[3]) < 0, "the update over: the hello answer takes it");
}

// No replace while the hub updates the old or the new one: the update task never runs on an emptied place.
static void testReplaceDuringUpdate() {
  homeStart();
  SimPhone o;
  std::string resp;
  CHECK(claim(o, "24681357", resp) == 200, "an Owner is in");
  plugIn(0, "a0b1c2d3e4f5", 0, 1);
  show(0);
  plugIn(1, "0011223344ff", 0, 1);
  show(1);
  uint16_t newTile = ctrls[1].s.ep[0];
  ctrls[1].met = true; ctrls[1].justMet.openFor(uptimeMs(), 900000);
  for (int c = 0; c < 2; c++) {
    otaFor = c;
    CHECK(field(cmdOf(o, "/api/replace?old=a0b1c2d3e4f5&new=0011223344ff"), "err") == "the hub is updating a controller", "one of the two being updated: refused");
    CHECK(ctrls[0].used && findCtrl("a0b1c2d3e4f5") == 0 && ctrls[1].s.ep[0] == newTile && fm().dropped.empty() && !fm().locked, "nothing changed, the Matter lock free");
  }
  otaFor = -1;
}

// ---- a place that changes hands during a wait (hub_store.h Held, #355): what the hub started for one controller
// never lands on another that took the same place. "Meanwhile" is a replace that empties place 0 (OLD's), and when
// `taken`, a third controller's push that takes it. It runs when the hub sends a request of the given type.
static const char *const OLD = "a0b1c2d3e4f5", *const NEW = "0011223344ff", *const THIRD = "0a0b0c0d0e0f";
static const int THIRD_FAKE = 2;                 // the third controller's fake (its place is 0, its fake is fakes[2])
static void handOn(bool taken) {
  ctrls[1].justMet.openFor(uptimeMs(), 900000);
  CHECK(replaceJson(OLD, NEW) == "{\"ok\":1}" && !ctrls[0].used, "meanwhile: a replace empties place 0");
  if (!taken) return;
  FakeCtl &t = fakes[THIRD_FAKE];
  t = FakeCtl();
  t.on = true; t.at = addrAt(0x0d10); t.id = THIRD;
  for (int i = 0; i < 32; i++) t.key[i] = (uint8_t)(0x90 + i);
  for (int i = 0; i < 8; i++) t.cid[i] = (uint8_t)(0xe0 + i);
  take(t.at, pushOf(THIRD));
  CHECK(findCtrl(THIRD) == 0, "and a third controller's push takes it");
}
static void meanwhile(char type, bool taken) {
  hubhost::onSend([type, taken](const hubhost::Dgram &d) {
    Datagram g;
    if (dgParse(d.bytes.data(), d.bytes.size(), g) && g.type == type) { hubhost::onSend(fakeHears); handOn(taken); }
    fakeHears(d);
  });
}
static bool zeros(const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) if (b[i]) return false; return true; }

// The hub's Join request: an answer for a place that changed hands is dropped, in memory and in flash.
static void testJoinPlaceChanged() {
  for (int taken = 0; taken < 2; taken++) {
    firstStart();
    FakeCtl &f = onLink(0, OLD);
    ctrls[0].s.keyState = KEY_NONE;
    memset(ctrls[0].s.key, 0, 32);
    memset(ctrls[0].s.cid, 0, 8);
    f.realJoin = true;
    onLink(1, NEW);
    SemaphoreHandle_t mx = ctrls[0].mx;
    meanwhile(DG_ASK, taken);
    askToJoin(0);
    CHECK(askGot.size() > 1 && !host::held(stateMx), "the Join request went out; the state lock free");
    if (taken) {
      Saved s = flashSaved(0);
      CHECK(findCtrl(THIRD) == 0 && ctrls[0].s.keyState == KEY_NONE && zeros(ctrls[0].s.key, 32) && zeros(ctrls[0].s.cid, 8),
            "taken meanwhile: the new controller's place has no key, no client id, nothing asked");
      CHECK(!strcmp(s.id, THIRD) && s.keyState == KEY_NONE && zeros(s.key, 32) && zeros(s.cid, 8), "and none in flash");
      CHECK(host::lastLog() == std::string("W hub: ") + OLD + ": its place changed hands, the key is dropped", "logged with the old id");
    } else {
      std::string why = notClean(0, mx, false);
      CHECK(why.empty() && !ctrls[0].used, ("only emptied meanwhile: the place still clean (" + why + ")").c_str());
    }
  }
}

// A backup asked for before the place changed hands: saved under the old controller's id and name, never another's.
static void testBackupPlaceChanged() {
  for (int taken = 0; taken < 2; taken++) {
    firstStart();
    host::setWallClock(1795319000);
    onLink(0, OLD);
    strlcpy(ctrls[0].name, "Den", sizeof ctrls[0].name);
    ctrls[0].cv = 77;
    onLink(1, NEW);
    ctrlAnswer = "{\"d\":\"0102ab\",\"cv\":77}";
    meanwhile(DG_COMMAND, taken);
    takeBackup(0);
    BackupMeta m = {};
    std::vector<uint8_t> meta = host::flashBlob("hub", "bm0");
    if (meta.size() == sizeof m) memcpy(&m, meta.data(), sizeof m);
    CHECK(ctrlGot == "/api/backup" && !strcmp(m.id, OLD) && !strcmp(m.name, "Den") && m.cv == 77 && backupCv(OLD) == 77,
          taken ? "taken meanwhile: the backup saved under the old controller's id and name" : "emptied meanwhile: saved under the old id and name");
    bool noId = false;
    for (int i = 0; i < MAX_BACKUPS; i++) {
      char key[16]; snprintf(key, sizeof key, "bm%d", i);
      std::vector<uint8_t> b = host::flashBlob("hub", key);
      noId = noId || (b.size() == sizeof m && !b[0]);
    }
    CHECK(!noId && backupSlot(THIRD, false) < 0, "no backup with no id, none under the new controller's id");
  }
}

// The alert topic asked before the place changed hands: kept for no other controller.
static void testTopicPlaceChanged() {
  cloudFirstStart();
  ctrlAt(0, OLD, "Den");
  onLink(1, NEW);
  host::advanceMs(100000);
  ctrls[0].seen = ms();
  ctrls[1].seen = 0;
  ctrlAnswer = "{\"topic\":\"0102030405060708090a0b0c0d0e0f10\"}";
  meanwhile(DG_COMMAND, true);
  care();
  CHECK(ctrlGot == "/api/s" && findCtrl(THIRD) == 0, "the topic asked; the place taken meanwhile");
  bool kept = false;
  for (auto &m : memos) if ((!strcmp(m.id, THIRD) || !m.id[0]) && topicKnown(m)) kept = true;
  CHECK(!kept, "no topic in the new controller's memo, nor in a memo with no id");
  CHECK(host::lastLog().find("alert topic known") == std::string::npos, "no \"alert topic known\" line");
}

// A command whose place changed hands before it was sent: not sent, the new controller's key and proofs untouched.
static void testCommandPlaceChanged() {
  firstStart();
  onLink(0, OLD);
  onLink(1, NEW);
  ctrlAnswer = "{\"ok\":1}";
  hubhost::onSend([](const hubhost::Dgram &d) {   // the hello first: the place changes hands before the command
    Datagram g;
    if (dgParse(d.bytes.data(), d.bytes.size(), g) && g.type == DG_HELLO) {
      hubhost::onSend(fakeHears);
      handOn(true);
      FakeCtl &t = fakes[THIRD_FAKE];
      xSemaphoreTake(stateMx, portMAX_DELAY);
      ctrls[0].s.keyState = KEY_ASKED;
      memcpy(ctrls[0].s.key, t.key, 32); memcpy(ctrls[0].s.cid, t.cid, 8);
      proofs[0] = {1, 5};
      xSemaphoreGive(stateMx);
    }
    fakeHears(d);
  });
  std::string r = ctrlCommand(0, "/api/s");
  FakeCtl &t = fakes[THIRD_FAKE];
  CHECK(r.empty() && t.got.empty(), "the place changed hands before the command went out: the new controller hears nothing, the call answers \"\"");
  CHECK(ctrls[0].s.keyState == KEY_ASKED && !memcmp(ctrls[0].s.key, t.key, 32) && proofs[0].on == 1 && proofs[0].bn == 5,
        "its waiting key and its proofs untouched");
  const uint8_t thirdBoot[4] = {0xa1, 0xb2, 0xc3, 0xd4};   // from its push (pushOf)
  CHECK(bootIs(0, thirdBoot), "the link keeps the new controller's own boot id, not the old one's from the hello");
}

// The relay: a place that changed hands while the phone's body was read is gone, as an unknown id is.
static void testRelayPlaceChanged() {
  firstStart();
  onLink(0, OLD);
  onLink(1, NEW);
  httpd_req_t r = reqOf(HTTP_POST, std::string("/c/") + OLD + "/x/ask", "{\"pub\":\"x\"}");
  r.duringRead = [] { handOn(true); };
  CHECK(hRelay(&r) == ESP_OK && r.status == "410 Gone" && field(r.sent, "err") == "not on this hub", "taken while the body was read: 410");
  CHECK(fakes[THIRD_FAKE].got.empty(), "the new controller hears nothing");
}

// A move from Home waits in the queue: it goes to whoever has the tile when it runs.
static void testHomeMovePlaceChanged() {
  homeStart();
  plugIn(0, OLD, 1, 2);
  show(0);
  plugIn(1, NEW, 1, 2);
  show(1);
  uint16_t ep = ctrls[0].s.ep[1];
  homeAsked(ep, 3000);
  handOn(false);
  CHECK(ctrls[1].s.ep[1] == ep, "a replace moved the tile to the new controller");
  ctrlCalls = 0;
  CHECK(movePass(0) && ctrlCalls == 1 && ctrlSlot == 1 && ctrlGot == "/api/home?b=1&lift=3000", "the move goes to the new controller, for the same blind");

  homeStart();
  plugIn(0, OLD, 1, 2);
  show(0);
  ep = ctrls[0].s.ep[1];
  homeAsked(ep, 3000);
  matterChip().lock();                           // the tile setting changed (applyStatus): Matter's lock, then stateMx
  xSemaphoreTake(stateMx, portMAX_DELAY);
  dropTile(ctrls[0], 1);
  xSemaphoreGive(stateMx);
  matterChip().unlock();
  ctrlCalls = 0;
  size_t sent = hubhost::sent().size();
  CHECK(movePass(0) && ctrlCalls == 0 && hubhost::sent().size() == sent, "the tile gone before the move runs: no command");
}

// The web server: its settings and routes, and every route sent a request.
static void testRoutes() {
  firstStart();
  httpBegin();
  const hubhost::Server &s = hubhost::hubBoard().server;
  CHECK(s.started && s.stack == 6144 && s.wildcard && s.lru && s.sockets == 5 && s.maxRoutes == 12 && s.recvWait == 30, "the web server: started with its settings");
  std::string routes;
  for (const hubhost::Route &x : s.routes) routes += std::string(x.method == HTTP_GET ? "GET " : "POST ") + x.uri + ";";
  CHECK(routes == "GET /c/*;POST /c/*;GET /hub;GET /hub/x/hello;POST /hub/x/pair;POST /hub/x/ask;POST /hub/x;POST /hub/api/update;", "its routes, in order");

  httpd_req_t r = reqOf(HTTP_GET, "/hub");
  CHECK(hubhost::serve(&r) && r.status == "200 OK" && r.type == "application/json" && r.headers["Cache-Control"] == "no-store" &&
        r.sent == "{\"hub\":\"tilt\",\"id\":\"" + hubId() + "\",\"owned\":0}", "GET /hub: a Tilt Hub, its id, no owner yet");
  r = reqOf(HTTP_GET, "/hub/x/hello");
  CHECK(hubhost::serve(&r) && field(r.sent, "id") == hubId() && field(r.sent, "name") == "Tilt Hub" && field(r.sent, "fw") == hubhost::appVersion() &&
        field(r.sent, "boot") == hexOf(hboot, 4) && numField(r.sent, "owned") == 0 && field(r.sent, "kind") == "hub" && numField(r.sent, "proto") == LINK_PROTO,
        "GET /hub/x/hello: its id, firmware, boot id, no owner, a hub, the link's version");
  SimPhone o;
  r = reqOf(HTTP_POST, "/hub/x/pair", o.body());
  CHECK(hubhost::serve(&r) && r.status == "200 OK" && o.finish(r.sent, "24681357"), "POST /hub/x/pair: the first phone pairs");
  std::string frame = o.seal("/api/info", hboot);
  r = reqOf(HTTP_POST, "/hub/x", frame);
  CHECK(hubhost::serve(&r) && r.status == "200 OK" && r.type == "application/octet-stream" && field(o.open(frame, r.sent), "hub") == "tilt", "POST /hub/x: a sealed command, its sealed answer");
  r = reqOf(HTTP_GET, "/hub");
  CHECK(hubhost::serve(&r) && numField(r.sent, "owned") == 1, "GET /hub: owned now");
  r = reqOf(HTTP_POST, "/hub/x", "abc");
  CHECK(hubhost::serve(&r) && r.status == "400 Bad Request" && r.type == "application/json" && field(r.sent, "err") == "short", "a short frame: 400, in plain JSON");
  r = reqOf(HTTP_POST, "/hub/x", std::string(2201, 'x'));
  CHECK(hubhost::serve(&r) && r.status == "400 Bad Request" && field(r.sent, "err") == "bad request", "POST /hub/x over 2200 bytes: 400");
  host::advanceMs(10000);
  SimPhone w;
  r = reqOf(HTTP_POST, "/hub/x/ask", w.body("Kid"));
  r.timeouts = 2;
  CHECK(hubhost::serve(&r) && r.status == "200 OK" && numField(r.sent, "wait") == 1, "POST /hub/x/ask: a Join request (a slow body)");
  r = reqOf(HTTP_POST, "/hub/x/ask", std::string(601, 'x'));
  CHECK(hubhost::serve(&r) && r.status == "400 Bad Request", "POST /hub/x/ask over 600 bytes: 400");
  r = reqOf(HTTP_POST, "/hub/x/pair", "{}");
  r.content_len = 50;
  CHECK(hubhost::serve(&r) && r.status == "400 Bad Request", "POST /hub/x/pair, the connection closed before the body is in: 400");
  r = reqOf(HTTP_POST, "/hub/api/update", "");
  CHECK(hubhost::serve(&r) && r.status == "403 Forbidden", "POST /hub/api/update: the hub's own update (hHubUpdate)");
  r = reqOf(HTTP_GET, "/c/ffffffffffff/x/hello");
  CHECK(hubhost::serve(&r) && r.status == "410 Gone", "GET /c/...: the relay");
  r = reqOf(HTTP_POST, "/c/ffffffffffff/x", "x");
  CHECK(hubhost::serve(&r) && r.status == "410 Gone", "POST /c/...: the relay");
  r = reqOf(HTTP_GET, "/other");
  CHECK(!hubhost::serve(&r), "any other path: no route");

  firstStart();
  hubhost::hubBoard().server.startFails = true;
  httpBegin();
  CHECK(hubhost::hubBoard().server.routes.empty() && host::lastLog() == "E hub: web server did not start", "a web server that does not start: logged, no routes");
}


// ---- the status light and the BOOT button (hub_status.h)
// n tenths of a second of the status light: the colors sent meanwhile.
static std::vector<uint32_t> lightFor(int n) {
  colors.clear();
  for (int i = 0; i < n; i++) { statusPass(); host::advanceMs(100); }
  return colors;
}
// A hub that is all well: up 2 minutes, Matter running, on Wi-Fi in a home, leading its Thread network.
static void lightStart() {
  firstStart();
  matterUp = true;
  inHome = true;
  fakeThread.now.role = 4;
  host::advanceMs(120000);
}
// The light shows `on` for the first onT ticks of every onT + offT, and is dark for the rest (two rounds).
static bool blinks(uint32_t on, int onT, int offT) {
  bool ok = true;
  for (int t = 0; t < 2 * (onT + offT); t++) ok = ok && statusWant(t) == (t % (onT + offT) < onT ? on : 0u);
  return ok;
}
static void testStatusLight() {
  const uint32_t RED = 0xFF0000, BLUE = 0x0000FF, WHITE = 0xFFFFFF;
  lightStart();
  CHECK(lightFor(1) == std::vector<uint32_t>{0}, "all well: dark");
  CHECK(lightFor(30).empty(), "only changes are sent");
  CHECK(fakeThread.looks == 4 && fm().work.size() == 4 && statusSeen.role == 4 && statusSeen.wifi, "Thread, Wi-Fi and the Commissioning window looked at once a second");
  fm().open = true;
  runMatter();
  CHECK(windowSeen && !addingSeen, "the window looked at on the Matter thread");
  CHECK(lightFor(1) == std::vector<uint32_t>{BLUE}, "the Commissioning window open: solid blue");
  addingSeen = true;
  CHECK(blinks(BLUE, 2, 2), "a home app adding the hub: blinking blue, 2 on and 2 off");
  matterUp = false;
  CHECK(blinks(BLUE, 2, 2), "being added beats a problem");
  addingSeen = false;
  CHECK(blinks(RED, 5, 5), "Matter not running: flashing red, 5 on and 5 off");
  matterUp = true;
  CHECK(statusWant(0) == BLUE, "Matter running again, the window open: blue");
  windowSeen = false;
  statusSeen.wifi = false;
  CHECK(blinks(RED, 5, 5), "in a home and off Wi-Fi: flashing red");
  inHome = false;
  CHECK(statusWant(0) == 0, "off Wi-Fi before any home: all well (a new hub gets its Wi-Fi as it is added)");
  inHome = true;
  statusSeen.wifi = true;
  statusSeen.role = 1;
  CHECK(blinks(RED, 5, 5), "Thread detached: flashing red");
  statusSeen.role = 2;
  CHECK(statusWant(0) == 0, "a Thread child: all well");

  host::advanceMs(1800000);
  onLink(0, "a0b1c2d3e4f5");
  ctrls[0].seen = ms() - 1800000;
  ctrls[1].used = true;                          // not set up with the hub: never missed
  CHECK(statusWant(0) == 0, "a controller quiet for 30 minutes exactly: dark");
  host::advanceMs(1);
  CHECK(blinks(RED, 5, 5), "quiet for longer: flashing red");
  ctrls[0].seen = 0;
  CHECK(statusWant(0) == RED, "never heard since the start: red");
  ctrls[0].seen = ms();
  ctrls[0].low = 1;
  CHECK(blinks(0xFFA000, 10, 20), "a controller's battery too low: slow yellow, 1 second on and 2 off");
  newOnes[0].seen = ms() - 299999;
  CHECK(statusWant(10) == 0x00FF00, "a new controller nearby: solid green, over the yellow");
  newOnes[0].seen = ms() - 300000;
  CHECK(statusWant(10) == 0, "heard 5 minutes ago: not new any more");
  windowSeen = true;
  CHECK(statusWant(10) == BLUE, "the window open: blue, over the green and yellow");
  otaFor = 0;
  CHECK(blinks(0xA000FF, 2, 2), "an update going out: blinking purple, over the open window");
  ctrls[0].seen = 0;
  CHECK(blinks(RED, 5, 5), "a problem beats an update");
  addingSeen = true;
  CHECK(blinks(BLUE, 2, 2), "being added beats a problem");
  resetHeld = 5;
  CHECK(blinks(WHITE, 3, 3), "BOOT held: blinking white, over everything");
  resetHeld = 1000;
  CHECK(blinks(WHITE, 1, 1), "resetting: fast white");

  firstStart();
  host::advanceMs(90000);
  CHECK(statusWant(0) == 0, "Matter not running 90 seconds after the start: not shown yet (all that is still coming up)");
  host::advanceMs(1);
  CHECK(statusWant(0) == RED, "after 90 seconds: red");

  lightStart();
  lightFor(1);
  lightTest.openFor(uptimeMs(), 1000);
  CHECK(lightFor(10).empty(), "the owner's light test: the light left as set for its second");
  CHECK(lightFor(2) == std::vector<uint32_t>{0}, "the test over: the color sent again");
  // Long uptime (issue #311): 2^31 ms and 2^32 ms after a light test, and on a hub that never had one, the light is
  // not held: a change of status shows.
  for (int64_t later : {1LL << 31, 1LL << 32}) {
    host::advanceMs(later);
    addingSeen = true;
    std::vector<uint32_t> sent = lightFor(5);
    CHECK(std::find(sent.begin(), sent.end(), BLUE) != sent.end(), "2^31 ms or 2^32 ms after the light test: being added shows");
    addingSeen = false;
    lightFor(5);
  }
  lightStart();
  host::advanceMs((1LL << 31) - host::nowUs() / 1000);
  addingSeen = true;
  std::vector<uint32_t> sent = lightFor(5);
  CHECK(std::find(sent.begin(), sent.end(), BLUE) != sent.end(), "no light test ever, 2^31 ms up: being added shows");
  addingSeen = false;
  matterUp = false;
  int work = (int)fm().work.size();
  lightFor(20);
  CHECK((int)fm().work.size() == work && fakeThread.looks > 0, "Matter not running: the window not looked at, Thread still is");
}

static void testBootButton() {
  firstStart();
  for (int i = 0; i < 4; i++) CHECK(!bootPass(true), "BOOT held under half a second: nothing");
  CHECK(resetHeld == 4 && statusWant(0) == 0, "under half a second: not shown");
  CHECK(!bootPass(false) && resetHeld == 0 && bootHeld == 0, "let go: the count starts again");
  bool early = false, logged = false;
  for (int i = 1; i < 100; i++) {
    early = early || bootPass(true);
    if (i == 30) logged = host::lastLog() == "W hub: BOOT held: keep holding for a factory reset";
    if (i == 31) host::espLog('I', "t", "-");
  }
  CHECK(!early && logged && resetHeld == 99, "held 9.9 seconds: no reset; at 3 seconds, logged once");
  CHECK(host::lastLog() == "I t: -", "logged only at 3 seconds");
  CHECK(bootPass(true) && resetHeld == 1000, "10 seconds: reset (fast white)");
}

int main(int argc, char **argv) {
  if (argc < 2) { printf("usage: hub_board_test <link.json>\n"); return 2; }
  host::onRestart(hubStartValues);
  testEmptyFlash();
  testControllersKept();
  testFirstLayout();
  testControllersOfAnotherSize();
  testProofs();
  testFindCtrl();
  testHelpers();
  testPeopleFromFlash();
  testAccessFromFlash();
  testHubReach();
  testSetupCode();
  testHubId();
  testHubOwned();
  testCleanName();
  testJsonStr();
  testBadKey();
  testFirstPhone();
  testWrongSetupCode();
  testClaimBusy();
  testPairOrAskRefused();
  testJoinRequest();
  testNoRoom();
  testSealedRefused();
  testLinkVector(argv[1]);
  testWaitingPhone();
  testAlertQueue();
  testCloudKey();
  testRequest();
  testAnswer();
  testLookFirst();
  testEnvironments();
  testEnvironmentsLongUptime();
  testNothingSent();
  testCloudJson();
  testMemos();
  testFromPush();
  testCare();
  testUpdates();
  testEveryKind();
  testTileMade();
  testTileKeptAndGone();
  testNoTileYet();
  testOnePerBlind();
  testTilesForPortsThere();
  testRenamed();
  testTilesBack();
  testHomeAsks();
  testHomeCode();
  testHomesJson();
  testMatterEvents();
  testWindowCare();
  testWindowCareLongUptime();
  testHomeCodeAsk();
  testShareCode();
  std::string wire = argv[1];
  wire = wire.substr(0, wire.find_last_of('/') == std::string::npos ? 0 : wire.find_last_of('/'));
  testAsk();
  testAskToJoin();
  testCommands();
  testBye();
  testLogLines();
  testHellos();
  testPieceAnswers();
  testPushFields(wire.empty() ? "." : wire);
  testProvenPushes(argv[1]);
  testNewPlaces();
  testUploadAllowed();
  testUploadRefused();
  testOtaRun();
  testOtaFailures();
  testHubUpdate();
  testCloudBusy();
  testAllowanceLongUptime();
  testBackups();
  testTrial();
  testThreadAndScan();
  testCareControllers();
  testNewNearby();
  testCareFirst();
  testRelay();
  testInfo(wire.empty() ? "." : wire);
  testPeopleList(wire.empty() ? "." : wire);
  testHubCommands();
  testReplace();
  testReplaceJustInTime();
  testHelloPlace();
  testReplaceEmpties();
  testReplaceAccess();
  testFullHubKeepsAccess();
  testProvenInReusedPlace();
  testAllowanceNotCarried();
  testTopicAskNotCarried();
  testHelloFullHub();
  testNoPlaceWhileUpdating();
  testReplaceDuringUpdate();
  testJoinPlaceChanged();
  testBackupPlaceChanged();
  testTopicPlaceChanged();
  testCommandPlaceChanged();
  testRelayPlaceChanged();
  testHomeMovePlaceChanged();
  testRoutes();
  testStatusLight();
  testBootButton();
  failed += host::takeFaults();
  printf("%d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
