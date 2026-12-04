// Tests for the controller's own code on the host board (test/host_esp/host_board.h): main/store.h, main/power.h,
// main/lock.h, main/motion.h (with main/pwmin.h, main/request.h, main/handwatch.h and main/tilter.h), main/web.h with
// every command in main/routes.h and the once-a-second work (webTick, main/schedules.h, main/scenes.h), the secured
// channel and people rules (main/sec.h, main/api.h, main/people.h, main/update.h, main/fwkey.h), the link to the Tilt
// Hub (main/hub_link.h, on a fake of its chip side, with a test hub that speaks to it as the Tilt Hub does), the
// request letters (main/letters.h), one pass of the blinds task and what Matter is told (main/blinds_pass.h, on a fake
// HomeChip), and with them main/ardu.h and main/config.h, run on the Mac with real mbedtls: tools/firmware_tests.sh. The real files run
// unchanged; the include path picks the stand-in SDK headers in test/host_esp, and a stand-in tilter sits on each port
// behind the pins (test/host_esp/host_tilter.h). A test phone (test/sim_phone.h) pairs, seals commands and opens the
// answers. Built with TILT_DEVLOG, so the dev build's power log and light log are tested too.
//   controller_test [wire folder]   (default: test/wire next to this file: link.json, keys.json, fw_sig.json)
#include "../main/store.h"
#include "../main/power.h"
#include "../main/lock.h"
#include "../main/motion.h"
#include "../main/web.h"
#include "../main/hub_link.h"
#include "../main/letters.h"
#include "../main/blinds_pass.h"
#include "host_tilter.h"
#include "sim_phone.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <new>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static int passed = 0, failed = 0;
#define CHECK(cond, what) do { if (cond) passed++; else { failed++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)
static bool near(double a, double b, double tol) { return fabs(a - b) <= tol; }

// app_main.cpp's and home_code.h's chip calls, as stand-ins: the blinds task woken (counted), the Matter homes, the
// home window and its code.
static int pokes = 0, homeOpens = 0, homes = 0;     // homes: the Matter homes a test says this controller is in
void pokeBlinds() { pokes++; }
int homesPaired() { return homes; }
void openHomeWindow() { homeOpens++; }
std::string homeCodeJson() { return "{\"ok\":1,\"code\":\"34970112332\"}"; }
// ---- blinds_pass.h's chip side (HomeChip), as a fake: it notes every call in order, and whether the controller lock
// was held for it.
struct HomeCall { char what; int e, a, b; bool locked; uint32_t at; };   // 't' tilt, 'g' target, 'm' moving, 'b' battery
struct FakeHome : HomeChip {
  std::vector<HomeCall> calls;
  void note(char w, int e, int a, int b = 0) { calls.push_back({w, e, a, b, host::held(mx), millis()}); }
  void tilt(int e, int lift) override { note('t', e, lift); }
  void target(int e, int lift) override { note('g', e, lift); }
  void moving(int e, uint8_t opBits) override { note('m', e, opBits); }
  void battery(int e, uint8_t half, uint8_t level) override { note('b', e, half, level); }
};
HomeChip &homeChip() { static FakeHome h; return h; }
static FakeHome &home() { return (FakeHome &)homeChip(); }
// ---- hub_link.h's chip side (HubChip), as a fake: it notes every call, keeps what was sent and to whom, and has the
// Thread facts a test sets. A send a test can make fail; the firmware file goes to flash in memory (MemSink), whose
// hash a test sets.
struct MemSink : HubOtaSink {
  std::string written;                           // the image bytes, as they came
  uint8_t sha[32] = {0};                         // what hash() gives: the hash of the image a test says it wrote
  bool open() override { written.clear(); return true; }
  bool openPatch() override { return true; }
  bool write(const uint8_t *b, size_t n) override { written.append((const char *)b, n); return true; }
  bool finishPatch() override { return true; }
  void closePatch() override {}
  void hash(uint8_t o[32]) override { memcpy(o, sha, 32); }
  bool finalize() override { return true; }
  bool newVersion(std::string &v) override { v = FW_VERSION; return true; }
  bool setBoot() override { return esp_ota_set_boot_partition(esp_ota_get_next_update_partition(nullptr)) == ESP_OK; }
  void abort() override { written.clear(); }
  bool runningSha(uint8_t o[32]) override { memcpy(o, host::slots().sha, 32); return true; }
};
struct Sent { sockaddr_in6 to; std::string dg; };
struct FakeChip : HubChip {
  std::map<std::string, int> n;                  // calls by name
  int calls = 0;                                 // every call
  std::vector<Sent> sent;
  HubThread th = {HUB_ROLE_CHILD, 15, -61, 0x2c01};   // the Thread facts a test sets
  int sendErr = 0;                               // not 0: every send fails with this errno
  std::string joinedDs;                          // the last network joined
  bool radioOn = false;
  MemSink sink;
  void note(const char *what) { n[what]++; calls++; }
  void listen() override { note("listen"); }
  int send(const sockaddr_in6 &to, const std::string &dg) override {
    note("send");
    if (sendErr) { errno = sendErr; return -1; }
    sent.push_back({to, dg});
    return (int)dg.size();
  }
  sockaddr_in6 everyone() override {
    note("everyone");
    sockaddr_in6 d = {};
    d.sin6_family = AF_INET6;
    d.sin6_port = htons(HUB_PORT);
    d.sin6_addr.s6_addr[0] = 0xff; d.sin6_addr.s6_addr[1] = 0x02; d.sin6_addr.s6_addr[15] = 0x01;
    return d;
  }
  HubThread thread() override { note("thread"); return th; }
  void join(const uint8_t *ds, size_t len) override { note("join"); joinedDs.assign((const char *)ds, len); }
  // Thread on or off (the search): its role goes to detached or off as OpenThread's does, unless a test made it joined.
  std::vector<uint32_t> onAt, offAt;             // millis of each threadOn(true) and threadOn(false)
  void threadOn(bool on) override {
    note(on ? "threadOn(true)" : "threadOn(false)");
    (on ? onAt : offAt).push_back(millis());
    if (th.role < HUB_ROLE_CHILD) th.role = on ? 1 : 0;
  }
  void checkInFast() override { note("checkInFast"); }
  void listenAlways(bool on) override { note("listenAlways"); radioOn = on; }
  void leaveHomes() override { note("leaveHomes"); }
  void openCommissioning() override { note("openCommissioning"); }
  void closeCommissioning() override { note("closeCommissioning"); }
  void eraseAndRestart() override { note("eraseAndRestart"); }
  HubOtaSink &otaSink() override { return sink; }
};
HubChip &hubChip() { static FakeChip c; return c; }
static FakeChip &chip() { return (FakeChip &)hubChip(); }

// motion.h and pwmin.h: every global back to its start value.
static void motionStartValues() {
  for (auto &b : bs) b = BlindState();
  for (auto &m : mvs) m = Move();
  cur = &mvs[0];
  for (bool &m : motOn) m = false;
  motorsHeld = false;
  for (int p = 0; p < PORTS; p++) { capLast[p] = 0; capLastMs[p] = 0; }
  pwmSaved = 0;
  hand = HandWatch();
  handSeen = HandSeen();
  sensorPort = -1;
  traceN = 0;
  traceT0 = traceLast = 0;
  traceTgt = NAN;
  tracePort = -1;
  for (auto &r : ramp) r = Ramp{};
  tickTimes = TickTimes();
  capTimer = nullptr;
  capRunning = false;
  capRes = 80000000;
  capMux.held = 0;
  for (int k = 0; k < CAP_N; k++) {
    capChan[k] = nullptr;
    capRise[k] = capFall[k] = capHigh[k] = capPeriod[k] = capFrames[k] = capNom[k] = capBad[k] = 0;
    capHaveRise[k] = capHaveFall[k] = false;
    capAt[k] = 0;
  }
}

// sec.h, api.h, people.h and update.h: every global back to its start value.
static void secStartValues() {
  memset(keys, 0, sizeof keys);
  memset(lastCtr, 0, sizeof lastCtr);
  memset(askAt, 0, sizeof askAt);
  lastAsk = 0;
  memset(bootId, 0, sizeof bootId);
  memset(cloudTopic, 0, sizeof cloudTopic);
  memset(hubKeyId, 0, sizeof hubKeyId);
  hubKeySet = false;
  memset(hubLink, 0, sizeof hubLink);
  hubLinkOk = false;
  secClient = -1;
  secQuery = nullptr;
  secOut = nullptr;
  secMx = nullptr;
  recover = Recover();
  lastWeb = 0;
  restartSoon = false;
  otaWindow = Deadline();
  otaPending = false;
  appSize = 0;
  pokes = homeOpens = homes = 0;
}

// hub_link.h: every global back to its start value, and the chip as it was.
static void hubStartValues() {
  hubSeen = 0;
  hubLinkSeen = 0;
  hubWantsStatus = false;
  bootN = 0;
  hubOtaStallReq = false;
  memset(&hubAddr, 0, sizeof hubAddr);
  memset(&hubHelloAddr, 0, sizeof hubHelloAddr);
  hubAddrOk = hubHelloOk = false;
  hubMem = HubMem();
  hubOtaRx.~OtaReceiver();
  new (&hubOtaRx) OtaReceiver(hubChip().otaSink(), FW_VERSION);
  chip() = FakeChip();
}

// A restart puts every global of the firmware back to its start value, as the chip does; flash stays.
static void firmwareStartValues() {
  motionStartValues();
  secStartValues();
  hubStartValues();
  memset(&cfg, 0, sizeof cfg);
  memset(&stats, 0, sizeof stats);
  memset(movesStalled, 0, sizeof movesStalled);
  tune = {TUNE_MAGIC, 8000, 2500, 10, 180};
  leadMax10 = 80;
  syncMode = 1;
  parMode = 1;
  hkSeparate = 0;
  memset(battHist, 0, sizeof battHist);
  nvs = Preferences();
  memset(plog, 0, sizeof plog);
  plogAcc = {0, 0, 0, 1, 0, 0, 0};
  memset(llog, 0, sizeof llog);
  memset(&llCur, 0, sizeof llCur);
  for (auto &l : logLines) l.clear();
  logSeq = 0;
  logMx = nullptr;
  eventHook = nullptr;
  vbat = vbatRest = vin = 0;
  powered = motorOn = false;
  keepAwake = Deadline();
  vdd = 3.3f;
  lastVddProbe = 0;
  mx = nullptr;
  adcUnit() = nullptr;
  adcCali() = nullptr;
  ledcCount() = 0;
  memset(ledcPins(), 0, 8 * sizeof(int));
  // schedules.h, scenes.h, web.h
  memset(&sx, 0, sizeof sx);
  memset(&lite, 0, sizeof lite);
  lastSched = 0;
  lightMean = MinuteMean();
  lastLight = 0;
  memset(&scn, 0, sizeof scn);
  tsens = nullptr;
  webTicks = WebTicks();
  // blinds_pass.h
  pass = BlindsPass();
  awakeLock = nullptr;
  home().calls.clear();
}
// A start of the controller in the order of app_main.cpp, as far as these files go. rnd: the random bytes the start
// takes (queued after the board's restart, which clears them). motion: with the motion code (the ADC, the controller
// lock, motionBegin), the battery at 3.9 V; without it, only what storage, the secured channel and the web part need.
static void start(esp_reset_reason_t why = ESP_RST_POWERON, const std::vector<uint8_t> &rnd = {}, bool motion = false) {
  host::setResetReason(why);
  host::restart();
  host::queueRandom(rnd);
  logBegin();
  esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "blinds", &awakeLock);
  esp_pm_lock_acquire(awakeLock);
  if (motion) adcBegin();
  storeBegin();
  if (motion) {
    lockBegin();
    vbatRest = vbat = 3.9f;
    motionBegin();
  }
  schedBegin();
  scenesBegin();
  updateBegin();
  secBegin();
  passBegin();
  webBegin();
}
static void firstStart() { host::wipeFlash(); start(); }

// ---- storage (store.h)
static void testFirstStart() {
  firstStart();
  CHECK(!strcmp(cfg.name, "Blinds") && cfg.magic == CFG_MAGIC, "first start: the controller is called Blinds");
  CHECK(!strcmp(cfg.b[0].name, "Blind 1") && !strcmp(cfg.b[1].name, "Blind 2") && !strcmp(cfg.b[2].name, "Blind 3"),
        "first start: Blind 1 to Blind 3");
  bool noMarks = true, plain = true, unused = true;
  for (int i = 0; i < PORTS; i++) {
    noMarks = noMarks && isnan(cfg.b[i].up) && isnan(cfg.b[i].open) && isnan(cfg.b[i].down);
    plain = plain && cfg.b[i].speed == 100 && cfg.b[i].fav == 50;
  }
  for (int i = 0; i < SCHEDS; i++) unused = unused && cfg.sched[i].mask == 0;
  CHECK(noMarks, "first start: no Marks");
  CHECK(plain, "first start: speed 100, favorite 50");
  CHECK(unused, "first start: eight unused Schedule slots");
  CHECK(host::flashBlob("blinds", "cfg").size() == sizeof cfg, "first start: the defaults are saved");
  CHECK(stats.boots == 1 && stats.magic == STAT_MAGIC, "first start: the start counter is at 1");
  CHECK(syncMode == 1 && parMode == 1 && hkSeparate == 0 && leadMax10 == 80,
        "first start: follow, together, one covering for all, lead limit 80");
  CHECK(tune.graceMs == 8000 && tune.stallMs == 2500 && tune.stallDeg10 == 10 && tune.moveMaxS == 180,
        "first start: the stall tune is 8000 / 2500 / 10 / 180");
}

static void testSettingsKept() {
  firstStart();
  strlcpy(cfg.name, "Den", sizeof cfg.name);
  cfg.b[1].speed = 70;
  cfgSave();
  start();
  CHECK(!strcmp(cfg.name, "Den") && cfg.b[1].speed == 70, "a saved setting is kept across a restart");
  CHECK(stats.boots == 2, "the start counter is at 2 after a restart");
}

static void testSettingsOfAnotherKind() {
  Settings other;
  cfgDefaultsOf(other);
  strlcpy(other.name, "Old", sizeof other.name);
  other.magic = CFG_MAGIC - 1;
  host::wipeFlash();
  host::putFlashBlob("blinds", "cfg", &other, sizeof other);
  start();
  CHECK(!strcmp(cfg.name, "Blinds"), "settings with another magic: the defaults");
  other.magic = CFG_MAGIC;
  host::wipeFlash();
  host::putFlashBlob("blinds", "cfg", &other, sizeof other - 4);
  start();
  CHECK(!strcmp(cfg.name, "Blinds"), "settings of a smaller size: the defaults");
  std::string bigger((const char *)&other, sizeof other);
  bigger += "more";
  host::wipeFlash();
  host::putFlashBlob("blinds", "cfg", bigger.data(), bigger.size());
  start();
  CHECK(!strcmp(cfg.name, "Blinds"), "settings of a larger size: the defaults");
  CHECK(host::flashBlob("blinds", "cfg").size() == sizeof cfg, "the defaults are saved over them");
}

static void testCountersOfAnotherKind() {
  Stats other = {};
  other.magic = STAT_MAGIC + 1;
  other.boots = 40;
  other.crashes = 3;
  other.motorMs = 99999;
  host::wipeFlash();
  host::putFlashBlob("blinds", "stat", &other, sizeof other);
  start();
  CHECK(stats.magic == STAT_MAGIC && stats.boots == 1 && stats.crashes == 0 && stats.motorMs == 0,
        "counters with another magic: all zero with the right magic (this start counted)");
}

static void testResetReasons() {
  firstStart();
  struct { esp_reset_reason_t why; const char *name; int which; } cases[] = {
      {ESP_RST_BROWNOUT, "a brownout", 0}, {ESP_RST_PANIC, "a crash", 1}, {ESP_RST_INT_WDT, "an interrupt watchdog", 2},
      {ESP_RST_TASK_WDT, "a task watchdog", 2}, {ESP_RST_WDT, "another watchdog", 2}, {ESP_RST_POWERON, "a power-on", -1}};
  for (auto &c : cases) {
    uint32_t before[3] = {stats.brownouts, stats.crashes, stats.wdt}, boots = stats.boots;
    start(c.why);
    uint32_t after[3] = {stats.brownouts, stats.crashes, stats.wdt};
    bool ok = stats.boots == boots + 1;
    for (int k = 0; k < 3; k++) ok = ok && after[k] == before[k] + (k == c.which ? 1 : 0);
    char what[80];
    snprintf(what, sizeof what, "restart after %s: only its counter goes up", c.name);
    CHECK(ok, what);
  }
}

static void testMarksRescale() {
  Settings old;
  cfgDefaultsOf(old);
  old.b[0].up = 100;
  old.b[0].open = 200;
  old.b[0].down = 350;
  old.b[2].open = 0;
  host::wipeFlash();
  host::putFlashBlob("blinds", "cfg", &old, sizeof old);   // and no "angv": Marks of the first angle scale
  start();
  CHECK(near(cfg.b[0].up, 105.7, 0.01) && near(cfg.b[0].open, 211.4, 0.01) && near(cfg.b[0].down, 9.95, 0.01),
        "Marks of the first angle scale: times 1.057, wrapped to 360");
  CHECK(isnan(cfg.b[1].up) && isnan(cfg.b[1].open) && isnan(cfg.b[1].down), "a blind with no Marks is left alone");
  CHECK(isnan(cfg.b[2].up) && cfg.b[2].open == 0, "a blind with one Mark: only that one");
  start();
  CHECK(near(cfg.b[0].up, 105.7, 0.01) && near(cfg.b[0].down, 9.95, 0.01), "no second rescale on the next start");
}

static void testTune() {
  host::wipeFlash();
  Tune t = {TUNE_MAGIC, 3000, 1500, 20, 90};
  host::putFlashBlob("blinds", "tune", &t, sizeof t);
  start();
  CHECK(tune.graceMs == 3000 && tune.stallMs == 1500 && tune.stallDeg10 == 20 && tune.moveMaxS == 90, "a saved stall tune wins");
  t.magic = TUNE_MAGIC + 1;
  host::wipeFlash();
  host::putFlashBlob("blinds", "tune", &t, sizeof t);
  start();
  CHECK(tune.graceMs == 8000 && tune.stallMs == 2500 && tune.stallDeg10 == 10 && tune.moveMaxS == 180,
        "a stall tune with the wrong magic: 8000 / 2500 / 10 / 180");
  tune.graceMs = 4000;
  tuneSave();
  start();
  CHECK(tune.graceMs == 4000, "tuneSave: the tune comes back after a restart");
}

static void testFollowModes() {
  firstStart();
  syncMode = 0;
  parMode = 0;
  syncSave();
  start();
  CHECK(syncMode == 0 && parMode == 0, "syncSave: follow and together come back after a restart");
  host::putFlashU8("blinds", "hksep", 1);
  host::putFlashU8("blinds", "lmax", 40);
  start();
  CHECK(hkSeparate == 1 && leadMax10 == 40, "separate coverings and the lead limit come from flash");
}

static void testBatteryHistory() {
  firstStart();
  bool zeros = true;
  for (int i = 0; i < BATT_HIST; i++) zeros = zeros && battHist[i] == 0;
  CHECK(zeros, "empty flash: the battery history is all zeros");
  histPush(3.70f);
  CHECK(battHist[BATT_HIST - 1] == 120, "3.70 V is stored as 120");
  histPush(2.0f);
  CHECK(battHist[BATT_HIST - 1] == 1 && battHist[BATT_HIST - 2] == 120, "2.0 V is stored as 1, the hour before moves up");
  histPush(6.0f);
  CHECK(battHist[BATT_HIST - 1] == 255, "6 V is stored as 255");
  for (int i = 0; i < BATT_HIST - 3; i++) histPush(3.0f);
  CHECK(battHist[0] == 120, "a week later the first hour is the oldest");
  histPush(3.0f);
  CHECK(battHist[0] == 1, "one more hour: the oldest drops off");
  start();
  CHECK(battHist[0] == 1 && battHist[1] == 255 && battHist[BATT_HIST - 1] == 50, "the week comes back after a restart");
}

static void testCleanText() {
  char out[40];
  cleanText(out, sizeof out, "America/New_York !@$%  ");
  CHECK(!strcmp(out, "America/New_York"), "cleanText: drops what is not allowed, trims spaces at the end");
  cleanText(out, sizeof out, "Etc/GMT+5 (a-b), c.d'e:f#g&h");
  CHECK(!strcmp(out, "Etc/GMT+5 (a-b), c.d'e:f#g&h"), "cleanText: keeps letters, digits and the allowed signs");
  char small[6];
  memset(small, 'X', sizeof small);
  cleanText(small, 5, "abcdefgh");
  CHECK(!strcmp(small, "abcd") && small[5] == 'X', "cleanText: never writes past the buffer");
  cleanText(out, sizeof out, "   ");
  CHECK(out[0] == 0, "cleanText: only spaces gives an empty text");
}

static const std::string &lastLine() { return logLines[(logSeq + LOG_N - 1) % LOG_N]; }
static int hookCalls = 0;
static std::string hookLine;
static void hook(const char *line) { hookCalls++; hookLine = line; }

static void testEventLog() {
  host::restart();
  event("before logBegin %d", 1);                    // only one task yet: no lock, no crash
  CHECK(logSeq == 1, "an event before logBegin is kept");
  firstStart();
  host::advanceMs(12500);
  event("moved %s", "Blind 1");
  CHECK(lastLine() == "+12s  moved Blind 1", "before the clock is set: seconds since the start");
  CHECK(host::lastLog() == "I blinds: +12s  moved Blind 1", "the line also goes to the chip's log");
  host::setWallClock(1800000000);                    // 2027-01-15 08:00:00 UTC: 02:00:00 in Chicago (CST)
  host::advanceMs(3000);
  event("stall");
  CHECK(lastLine() == "02:00:03  stall", "after the clock is set: the time of day in the time zone");
  event("a\"b\\c\td");
  CHECK(lastLine() == "02:00:03  a'b'c'd", "a quote, a backslash and a control character each become '");
  firstStart();
  hookCalls = 0;
  eventHook = hook;
  for (int i = 1; i <= 61; i++) event("e%d", i);
  CHECK(logSeq == 61, "61 events: logSeq is 61");
  CHECK(lastLine() == "+0s  e61" && logLines[1] == "+0s  e2", "the log holds the last 60");
  CHECK(hookCalls == 61 && hookLine == "+0s  e61", "the hook gets every line");
  CHECK(!host::held(logMx), "the log's lock is free after an event");
}

// ---- the dev build's power log and light log (TILT_DEVLOG, store.h)
static void testPowerLog() {
  firstStart();
  CHECK(plog[0].at == 0 && plog[PLOG_N - 1].at == 0, "empty flash: an empty power log");
  for (int m = 0; m < 30; m++) plogTick(4.3f, true, 60000);
  for (int m = 0; m < 30; m++) plogTick(0.5f, false, 60000);
  stats.motorMs += 12000;
  plogPush(1800003600, 3.9f, 25.4f);
  const PowerHour &h = plog[PLOG_N - 1];
  CHECK(h.at == 1800003600 && h.rest == 140, "resting volts: (3.9 - 2.5) * 100");
  CHECK(h.vinMax == 172 && h.vinAvg == 96, "highest input 4.3 V and average 2.4 V, times 40");
  CHECK(h.poweredMin == 30 && h.litMin == 30, "30 minutes on input power, 30 minutes of light");
  CHECK(h.motorS == 12 && h.tempC == 25, "motor seconds and the chip temperature");
  CHECK(h.flags == 1, "the first hour after a start is flagged");
  CHECK(host::flashBlob("blinds", "plog").size() == sizeof plog, "each hour is saved");
  plogTick(0, false, 60000);
  plogPush(1800007200, 3.9f, 25);
  CHECK(plog[PLOG_N - 1].flags == 0 && plog[PLOG_N - 2].at == 1800003600, "the next hour: no flag, the hour before moves up");
  plogPush(1800010800, 2.0f, -150);
  CHECK(plog[PLOG_N - 1].rest == 1 && plog[PLOG_N - 1].tempC == -100 && plog[PLOG_N - 1].vinAvg == 0,
        "the low ends: resting 1, -100 degrees, no ticks gives average 0");
  for (int m = 0; m < 300; m++) plogTick(10, true, 60000);
  stats.motorMs += 70000000;
  plogPush(1800014400, 6, 150);
  const PowerHour &hi = plog[PLOG_N - 1];
  CHECK(hi.rest == 255 && hi.vinMax == 255 && hi.vinAvg == 255 && hi.tempC == 100, "the high ends: 255 and 100 degrees");
  CHECK(hi.poweredMin == 255 && hi.litMin == 255 && hi.motorS == 65535, "minutes stop at 255, motor seconds at 65535");
  for (int i = 1; i <= 169; i++) plogPush(i, 3.7f, 20);
  CHECK(plog[0].at == 2 && plog[PLOG_N - 1].at == 169, "169 hours keep the newest 168");
  start();
  CHECK(plog[0].at == 2 && plog[PLOG_N - 1].at == 169 && plog[PLOG_N - 1].rest == 120, "the power log comes back after a restart");
}

static void testLightLog() {
  const uint32_t RISE = 1800000000, SET = 1800036000;
  firstStart();
  llogMinute(RISE - 7300, 2, RISE, SET);
  llogMinute(RISE, 2, 0, 0);
  CHECK(llCur.start == 0 && !host::flashHas("blinds", "llog"), "outside both windows, or no sun times: nothing stored");
  for (int k = 0; k < LLOG_MIN; k++) llogMinute(RISE - 7200 + 60 * k, k * 0.01f, RISE, SET);
  CHECK(llCur.start == RISE - 7200 && llog[LLOG_N - 1].start == 0, "inside the sunrise window: it fills, not stored yet");
  llogMinute(RISE + 7260, 3, RISE, SET);
  const LightWin &w = llog[LLOG_N - 1];
  CHECK(w.start == RISE - 7200 && w.rise == 1, "the first minute after it stores the sunrise window");
  CHECK(w.v[0] == 1 && w.v[100] == 40 && w.v[240] == 96, "the input by the minute, volts times 40; 0 V is stored as 1");
  CHECK(host::flashBlob("blinds", "llog").size() == sizeof llog && llCur.start == 0, "and saves it");
  for (int k = 0; k < LLOG_MIN; k++) llogMinute(SET - 7200 + 60 * k, 1, RISE, SET);
  llogMinute(SET + 7300, 1, RISE, SET);
  CHECK(llog[LLOG_N - 1].start == SET - 7200 && llog[LLOG_N - 1].rise == 0 && llog[LLOG_N - 2].start == RISE - 7200,
        "the same for sunset");
  for (uint32_t d = 1; d <= 6; d++) {
    uint32_t r = RISE + d * 86400;
    llogMinute(r, 1, r, 0);
    llogMinute(r + 7300, 1, r, 0);
  }
  CHECK(llog[0].start == RISE + 86400 - 7200 && llog[LLOG_N - 1].start == RISE + 6 * 86400 - 7200, "seven windows keep the newest six");
  start();
  CHECK(llog[LLOG_N - 1].start == RISE + 6 * 86400 - 7200 && llCur.start == 0, "the light log comes back after a restart");
}

// ---- power (power.h)
static void setVolts(float battery, float input) {           // at the board's pins, behind the 1 M / 1 M dividers
  host::setMilliVolts(PIN_VBAT, (int)lroundf(battery * 500));
  host::setMilliVolts(PIN_VIN, (int)lroundf(input * 500));
}
static void powerStart() {
  firstStart();
  adcBegin();
}

static void testPowerSamples() {
  powerStart();
  setVolts(3.7f, 4.3f);
  powerBegin();
  CHECK(near(vbat, 3.7, 0.001) && near(vbatRest, 3.7, 0.001) && near(vin, 4.3, 0.001), "first sample: the pin millivolts times 2");
  CHECK(powered, "4.3 V input: input power");
  setVolts(3.2f, 4.3f);
  powerSample();
  CHECK(near(vbat, 3.55, 0.001) && near(vbatRest, 3.685, 0.001), "later samples: smoothing 0.3, resting moves by 0.1");
  motorOn = true;
  powerSample();
  CHECK(near(vbat, 3.445, 0.001) && near(vbatRest, 3.685, 0.001), "while a motor runs the resting value is held");
  motorOn = false;
}

static void testInputPower() {
  powerStart();
  setVolts(3.7f, 3.79f);
  powerBegin();
  CHECK(!powered, "input at 3.79 V: no input power");
  setVolts(3.7f, 3.8f);
  powerSample(true);
  CHECK(powered, "input rising to 3.8 V: input power on");
  setVolts(3.7f, 3.5f);
  powerSample(true);
  CHECK(powered, "input at 3.5 V: stays on");
  setVolts(3.7f, 3.3f);
  powerSample(true);
  CHECK(powered, "input at 3.3 V: still on");
  setVolts(3.7f, 3.28f);
  powerSample(true);
  CHECK(!powered, "input under 3.3 V: off");
}

static void testProbeVdd() {
  powerStart();
  setVolts(3.7f, 0);
  powerBegin();
  host::clearTrace();
  host::setMilliVolts(PIN_VIN, 3100);               // the capacitor charged to the rail
  float v = probeVdd();
  CHECK(near(v, 3.1, 0.001), "probeVdd: the rail in volts");
  CHECK(host::pinTrace(PIN_VIN) == "O1I" && host::pinModeOf(PIN_VIN) == 0, "probeVdd: the input pin driven high, then let go");
  CHECK(lastVddProbe == 1, "a probe at 0 ms counts as 1 ms (0 means never)");
  host::advanceMs(1000);
  probeVdd();
  CHECK(lastVddProbe == 1000, "a probe at 1 s");
  host::setMilliVolts(PIN_VIN, 2000);               // 4 V input
  host::advanceMs(400);
  powerSample();
  CHECK(near(vin, 0, 0.001), "no input sample for 400 ms after a probe");
  host::advanceMs(1);
  powerSample();
  CHECK(near(vin, 1.2, 0.001), "after that, input samples again");
}

static void testChargeAndLimits() {
  powerStart();
  setVolts(4.2f, 0);
  powerBegin();
  CHECK(!strcmp(chargeState(), "battery"), "no input power: battery");
  setVolts(4.11f, 4.3f);
  powerSample(true);
  CHECK(!strcmp(chargeState(), "charging"), "input power, under 4.12 V resting: charging");
  setVolts(4.12f, 4.3f);
  powerSample(true);
  CHECK(!strcmp(chargeState(), "full"), "input power, at 4.12 V resting: full");
  vbatRest = 3.349f;
  powered = true;
  CHECK(!battOkToMove(), "Motor cut-off: no moves just under 3.35 V, even with input power");
  powered = false;
  CHECK(!battOkToMove(), "Motor cut-off: no moves just under 3.35 V on battery");
  vbatRest = 3.35f;
  CHECK(battOkToMove(), "at 3.35 V resting: moves");
  powered = true;
  CHECK(battOkToMove(), "at 3.35 V resting with input power: moves");
  vbatRest = 3.52f;                                  // 9% Battery level
  CHECK(battCritical(), "Critical battery under 10%");
  vbatRest = 3.53f;                                  // 10%
  CHECK(!battCritical(), "not Critical battery at 10%");
}

// ---- the board layer (ardu.h, lock.h)
static void testClock() {
  host::restart();
  CHECK(millis() == 0 && uptimeMs() == 0, "a start: the clock at 0");
  host::advanceMs(5000);
  CHECK(millis() == 5000 && uptimeMs() == 5000, "millis and uptimeMs follow the board's clock");
  delay(250);
  CHECK(millis() == 5250, "delay moves it forward");
  delay(0);
  CHECK(millis() == 5251, "delay(0) still waits one tick");
  delayMicroseconds(2000);
  CHECK(millis() == 5253, "delayMicroseconds moves it forward");
}

static void testPins() {
  host::restart();
  pinMode(P_IN1[0], OUTPUT);
  digitalWrite(P_IN1[0], HIGH);
  CHECK(host::pinModeOf(P_IN1[0]) == 1 && host::pinLevel(P_IN1[0]) == 1, "pinMode and digitalWrite reach the pin");
  digitalWrite(P_IN1[0], LOW);
  pinMode(P_IN1[0], INPUT);
  CHECK(host::pinModeOf(P_IN1[0]) == 0 && host::pinLevel(P_IN1[0]) == 0, "low, then let go");
  host::setMilliVolts(P_ANG[0], 1234);
  CHECK(analogReadMilliVolts(P_ANG[0]) == 0, "no ADC unit yet: the read gives 0");
  adcBegin();
  analogSetPinAttenuation(P_ANG[0], ADC_11db);
  analogSetPinAttenuation(P_IN1[0], ADC_11db);       // no ADC channel: nothing to set up
  CHECK(analogReadMilliVolts(P_ANG[0]) == 1234, "an ADC read in millivolts");
  host::setMilliVolts(P_IN1[0], 1000);
  CHECK(analogReadMilliVolts(P_IN1[0]) == 0, "a pin with no ADC channel reads 0");
  host::setMilliVolts(P_ANG[1], -20);
  CHECK(analogReadMilliVolts(P_ANG[1]) == 0, "a negative calibrated reading gives 0");
}

static void testPwm() {
  host::restart();
  int pins[9] = {7, 5, 1, 14, 18, 19, 20, 16, 17};
  bool ok = true;
  for (int i = 0; i < 8; i++) ok = ok && ledcAttach(pins[i], PWM_HZ, PWM_BITS);
  CHECK(ok, "eight pins: each gets its own channel");
  CHECK(!ledcAttach(pins[8], PWM_HZ, PWM_BITS), "the ninth is refused");
  CHECK(host::dutyOf(7) == 255 && host::dutyOf(17) == -1, "an attached pin starts at 255, a refused one has none");
  ledcWrite(5, 100);
  CHECK(host::dutyOf(5) == 100 && host::dutyOf(7) == 255 && host::dutyOf(1) == 255, "ledcWrite sets only that pin's duty");
  ledcWrite(17, 30);
  CHECK(host::dutyOf(17) == -1 && host::dutyOf(16) == 255, "a pin never attached is ignored");
}

static void testPreferences() {
  host::wipeFlash();
  host::restart();
  Preferences p;
  CHECK(p.begin("test", false), "Preferences open");
  CHECK(p.getUChar("x", 7) == 7, "a missing key gives the default");
  uint8_t buf[4] = {1, 2, 3, 4}, back[4] = {};
  CHECK(p.getBytes("b", back, sizeof back) == 0, "missing bytes: 0");
  CHECK(p.putBytes("b", buf, sizeof buf) == 4 && p.getBytes("b", back, sizeof back) == 4 && !memcmp(buf, back, 4),
        "bytes come back as written");
  p.putUChar("x", 9);
  CHECK(p.getUChar("x", 7) == 9, "a byte value comes back as written");
  CHECK(p.getUChar("b", 7) == 7 && p.getBytes("x", back, sizeof back) == 0, "a key of the other kind is not read");
  CHECK(!Serial, "no computer listens on Serial");
  Serial.println("x");
  Serial.print("x");
  Serial.printf("%d", 1);
  Serial.flush();
}

static void testUnlocked() {
  host::restart();
  lockBegin();
  xSemaphoreTake(mx, portMAX_DELAY);
  {
    Unlocked u;
    CHECK(!host::held(mx), "Unlocked: the controller lock is free inside the scope");
  }
  CHECK(host::held(mx), "and held again after it");
  xSemaphoreGive(mx);
  CHECK(host::takeFaults() == 0, "no fault so far");
  xSemaphoreGive(mx);
  CHECK(host::takeFaults() == 1, "the board: a give with no take is a fault");
  xSemaphoreTake(mx, portMAX_DELAY);
  xSemaphoreTake(mx, portMAX_DELAY);
  CHECK(host::takeFaults() == 1, "the board: a second take is a fault");
}

// ---- motion (motion.h, with pwmin.h, tilter.h, handwatch.h, request.h), on the stand-in tilters (host_tilter.h)
// "Blind 1" is port 0 with a tilter plugged in and Marks set: up 200, open 290, down 20 (so tilt 50 is 245 degrees).
static void lockedDo(const std::function<void()> &fn) { xSemaphoreTake(mx, portMAX_DELAY); fn(); xSemaphoreGive(mx); }
// What the motors did while the tests ran (run): per port, the first direction and duty, when the motor first ran and
// first stopped after that, the most motors on at once.
struct Seen {
  int firstDir[PORTS], firstDuty[PORTS], maxDuty[PORTS];
  uint32_t onAt[PORTS], offAt[PORTS];
  bool on[PORTS];
  int maxOn;
};
static Seen seen;
static void seenReset() {
  seen = Seen();
  for (int p = 0; p < PORTS; p++) seen.onAt[p] = seen.offAt[p] = 0;
}
static void look() {
  int n = 0;
  for (int p = 0; p < PORTS; p++) {
    int duty, d = host::motorDir(p, &duty);
    if (d && host::enHigh(p)) {
      n++;
      if (!seen.on[p]) { seen.on[p] = true; seen.firstDir[p] = d; seen.firstDuty[p] = duty; seen.onAt[p] = millis(); }
      seen.maxDuty[p] = std::max(seen.maxDuty[p], duty);
    } else if (seen.on[p] && !seen.offAt[p]) seen.offAt[p] = millis();
  }
  seen.maxOn = std::max(seen.maxOn, n);
}
// The blinds task's pass, for ms milliseconds of the board's clock: the lock held, motionTick once a millisecond, the
// clock moved 1 ms each time (and more while a pass waits: a sensor read takes tens of milliseconds).
static void run(uint32_t ms) {
  uint32_t end = millis() + ms;
  while ((int32_t)(millis() - end) < 0) { lockedDo(motionTick); look(); host::advanceMs(1); }
}
static bool runUntil(const std::function<bool()> &done, uint32_t maxMs) {
  for (uint32_t i = 0; i < maxMs; i++) { if (done()) return true; run(1); }
  return done();
}
static bool settled() { return !moving() && !bs[0].queued && !bs[1].queued && !bs[2].queued; }
static void unplugAll() { for (int p = 0; p < PORTS; p++) host::unplug(p); }
// A start of the controller with the motion code, and every port empty.
static void motionStart() {
  unplugAll();
  host::wipeFlash();
  host::setMilliVolts(PIN_VIN, 3300);            // the rail, as probeVdd measures it
  start(ESP_RST_POWERON, {}, true);
  syncMode = 0;
}
static void setMarks(int p, float up = 200, float open = 290, float down = 20) {
  cfg.b[p].up = up; cfg.b[p].open = open; cfg.b[p].down = down;
}
// Blind p: a tilter plugged in with its rod at deg, a quick motor, Marks set, and read once.
static host::HostTilter &blind(int p, float deg, bool pwm = false) {
  host::HostTilter &t = pwm ? host::plugPwm(p, deg) : host::plugAnalog(p, deg);
  t.degPerS = 15;
  setMarks(p);
  pulseRead(p);
  return t;
}
static std::string logFrom(uint32_t seq) {          // the event log's lines since logSeq was seq
  std::string s;
  for (uint32_t i = seq; i < logSeq; i++) { s += logLines[i % LOG_N]; s += "\n"; }
  return s;
}
static bool has(const std::string &s, const char *what) { return s.find(what) != std::string::npos; }
static int count(const std::string &s, const char *what) {
  int n = 0;
  for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) n++;
  return n;
}

// The bug: a stop in the same millisecond a move started read a sensor only just switched on, never woken.
static void testStopAtStart() {
  motionStart();
  blind(0, 260);
  float before = bs[0].tilt;
  uint32_t seq = logSeq;
  lockedDo([] { startTilt(0, 50); });
  int reads = host::tilter(0).angleReads;
  lockedDo(moveStop);
  CHECK(host::tilter(0).angleReads == reads, "a stop as the move starts: the sensor is not read");  CHECK(!has(logFrom(seq), "gave no reading"), "a stop as the move starts: no \"gave no reading\" line");
  CHECK(bs[0].tilt == before, "a stop as the move starts: the Current tilt is as before");
  CHECK(!strcmp(bs[0].last, "stopped") && !moving(), "a stop as the move starts: it ends \"stopped\"");
}

// A restart with the motion code; the tilters stay plugged in, flash stays.
static void motionRestart(const std::vector<uint8_t> &rnd = {}) {
  start(ESP_RST_POWERON, rnd, true);
  syncMode = 0;
}
// The blinds task's once-a-second work: webTick with the controller lock held. A restart from inside it (host::Restarted:
// restartNow lets the lock go first) ends it as on the chip: the board restarts and the controller starts again, with
// the motion code. True when it restarted.
static bool webTickOnce() {
  xSemaphoreTake(mx, portMAX_DELAY);
  try {
    webTick();
  } catch (host::Restarted &) {
    CHECK(!host::held(mx), "a restart from webTick: the controller lock was let go first");
    start(ESP_RST_SW, {}, true);
    syncMode = 0;
    return true;
  }
  xSemaphoreGive(mx);
  return false;
}

// ---- start and sensors (motion.h)
static void testMotionBegin() {
  host::wipeFlash();
  host::putFlashU8("blinds", "pwm", 0x05);
  unplugAll();
  start();
  motionBegin();
  bool enLow = true, braked = true;
  for (int p = 0; p < PORTS; p++) {
    enLow = enLow && host::pinLevel(P_EN[p]) == 0 && host::pinModeOf(P_EN[p]) == 1;
    braked = braked && host::dutyOf(P_IN1[p]) == 255 && host::dutyOf(P_IN2[p]) == 255;
  }
  CHECK(enLow, "motionBegin: every EN pin an output, low (drivers and sensors asleep)");
  CHECK(braked, "motionBegin: both motor pins of every port at 255 (braked)");
  CHECK(pwmSaved == 0x05, "motionBegin: the PWM ports are read back from flash");
}

// ---- the v3 board (logic.h boardOf; store.h, motion.h, power.h)
static void asV2() { builtBoard = 0; board = BOARD_V2; portsThere = 7; host::setMilliVolts(P_EN[1], 0); host::setMilliVolts(P_EN[2], 0); host::setPinIn(PIN_CHG, 1); }
static void testBoardKind() {
  firstStart();
  CHECK(board == BOARD_V2 && host::flashBlob("blinds", "board") == std::vector<uint8_t>{2}, "a first start of a plain build: a v2.2 board, and that is stored");
  builtBoard = 3;
  start();
  CHECK(board == BOARD_V3 && host::flashBlob("blinds", "board") == std::vector<uint8_t>{3}, "a build for the v3 board: v3, stored");
  builtBoard = 0;
  start();
  CHECK(board == BOARD_V3, "a plain build after it (an update): still v3");
  bool restarted = false;
  try { factoryWipe(); } catch (host::Restarted &) { restarted = true; }
  CHECK(restarted && host::pinLevel(P_EN[0]) == 1 && host::pinLevel(P_EN[2]) == 1, "a factory reset on v3 leaves the sensors off: EN high");
  CHECK(host::board().flash.size() == 1 && host::board().flash["blinds"].size() == 1, "the reset erased everything but the board's kind");
  start();
  CHECK(board == BOARD_V3, "a factory reset, then a plain build: still v3");
  builtBoard = 2;
  start();
  CHECK(board == BOARD_V2 && host::flashBlob("blinds", "board") == std::vector<uint8_t>{2}, "a build for the v2.2 board puts it back");
  asV2();
}
// A start on a v3 board with the motion code. mv2, mv3: what the EN pins of ports 2 and 3 read with their pull-downs on.
static void v3Start(int mv2, int mv3) {
  unplugAll();
  host::wipeFlash();
  host::setMilliVolts(PIN_VIN, 3300);
  host::setMilliVolts(P_EN[1], mv2);
  host::setMilliVolts(P_EN[2], mv3);
  builtBoard = 3;
  start(ESP_RST_POWERON, {}, true);
  syncMode = 0;
}
static void testV3Ports() {
  uint32_t seq = logSeq;
  v3Start(960, 0);
  CHECK(board == BOARD_V3 && portsThere == 3 && portThere(0) && portThere(1) && !portThere(2) && !portThere(3) && !portThere(-1),
        "v3: port 2's marker at 0.96 V, port 3's at 0 V: ports 1 and 2 are there");
  CHECK(has(logFrom(seq), "v3 board: port 2 there (960 mV), port 3 not there (0 mV)"), "v3: the start says what it read");
  bool off = true;
  for (int p = 0; p < PORTS; p++) off = off && host::pinLevel(P_EN[p]) == 1 && host::pinModeOf(P_EN[p]) == 1;
  CHECK(off, "v3 motionBegin: every EN pin an output, high (sensors off)");
  CHECK(has(host::pinTrace(P_EN[1]), "D") && has(host::pinTrace(P_EN[2]), "D") && !has(host::pinTrace(P_EN[0]), "D"),
        "v3: the markers are read with the pull-down on, on ports 2 and 3 only");
  host::clearTrace();
  setMarks(2);
  pulseRead(2);
  CHECK(!bs[2].present && bs[2].seen && host::pinTrace(P_EN[2]).empty(), "v3: a port that is not there is never switched on");
  const char *e = startTilt(2, 50);
  CHECK(e && !strcmp(e, "no such blind"), "v3: a move on a port that is not there: no such blind");
  CHECK(!strcmp(startAngle(2, 10), "no such blind"), "v3: nor a move to an angle");
  v3Start(0, 0);
  CHECK(portsThere == 1, "v3 with the end section sawn off: port 1 only");
  v3Start(900, 1000);
  CHECK(portsThere == 7, "v3 with the end section: all three");
  asV2();
}
static void testV3Sensor() {
  v3Start(960, 960);
  host::plugAnalog(0, 120);
  setMarks(0, 30, 120, 210);
  host::clearTrace();
  pulseRead(0);
  CHECK(bs[0].present && near(bs[0].ang, 120, 1), "v3: an analog tilter at 120 degrees is read (the supply 0.04 V under the rail)");
  CHECK(host::pinTrace(P_EN[0]) == "01", "v3: a read pulls EN low, then lets it high again");
  host::HostTilter &t = blind(1, 290);
  CHECK(bs[1].present, "v3: port 2's tilter is read");
  float want = tiltOfMarks(marksOf(1), 250);
  const char *e = nullptr;
  lockedDo([&] { e = startTilt(1, want); });
  CHECK(!e && host::pinLevel(P_EN[1]) == 0, "v3: a move starts with EN low (sensor on)");
  CHECK(runUntil(settled, 20000) && near(t.rod, 250, 4), "v3: the move runs to its Target");
  CHECK(host::pinLevel(P_EN[1]) == 1, "v3: after the move EN is high again (sensor off)");
  host::clearTrace();
  watchSync(0);
  CHECK(host::pinLevel(P_EN[0]) == 0, "v3: the watch switches its sensor on: EN low");
  watchSync(-1);
  CHECK(host::pinLevel(P_EN[0]) == 1, "v3: and off again: EN high");
  asV2();
}
static void testV3Power() {
  v3Start(960, 960);
  host::setMilliVolts(PIN_VBAT, 2100);
  host::setMilliVolts(PIN_VIN, 1599);             // 5 V at the jack, behind 1 M / 470 k
  host::setPinIn(PIN_CHG, 0);
  powerBegin();
  CHECK(near(vin, 5.0, 0.01) && powered, "v3: 1.6 V at the pin is 5 V at the jack: input power");
  CHECK(host::pinTrace(PIN_CHG) == "R", "v3: the charge line is made a digital input");
  CHECK(near(vbatRest, 4.2, 0.001) && chgLow() && !strcmp(chargeState(), "charging"), "v3: the chip's line low: charging, even at 4.2 V");
  host::setPinIn(PIN_CHG, 1);
  CHECK(!chgLow() && !strcmp(chargeState(), "full"), "v3: the line high at 4.2 V: full");
  host::setMilliVolts(PIN_VIN, 0);
  powerSample(true);
  CHECK(!powered && !strcmp(chargeState(), "battery"), "v3: nothing in the jack: battery");
  asV2();
  host::clearTrace();
  host::setPinIn(PIN_CHG, 0);
  setVolts(4.2f, 4.3f);
  powerBegin();
  CHECK(!chgLow() && !strcmp(chargeState(), "full") && host::pinTrace(PIN_CHG).empty(), "v2.2: GPIO8 is left alone and never read");
  asV2();
}

static void testEmptyPort() {
  motionStart();
  setMarks(0);
  pulseRead(0);
  CHECK(!bs[0].present && bs[0].seen && isnan(bs[0].tilt), "an empty port is read: not present, seen, tilt unknown");
  const char *e = startTilt(0, 50);
  CHECK(e && !strcmp(e, "no tilter plugged in"), "an empty port: a move to a tilt is refused, no tilter plugged in");
}

static void testAnalogRead() {
  motionStart();
  host::plugAnalog(0, 120);
  setMarks(0, 30, 120, 210);
  pulseRead(0);
  CHECK(bs[0].present && !bs[0].pwm && near(bs[0].ang, 120, 1), "an analog tilter at 120 degrees: present, Angle 120");
  CHECK(near(bs[0].tilt, tiltOfMarks(marksOf(0), 120), 1), "an analog tilter: the tilt worked out from the Marks");
  CHECK(host::pinLevel(P_EN[0]) == 0, "after a read: EN low");
}

static void testPwmRead() {
  motionStart();
  uint32_t seq = logSeq;
  blind(0, 100, true);
  CHECK(bs[0].present && bs[0].pwm && (pwmSaved & 1), "a PWM tilter: found as PWM");
  CHECK(host::flashBlob("blinds", "pwm") == std::vector<uint8_t>{1}, "a PWM tilter: the bit saved in flash");
  CHECK(count(logFrom(seq), "sensor signal is PWM") == 1, "a PWM tilter: one \"sensor signal is PWM\" line");
  CHECK(near(bs[0].ang, 100, 1), "a PWM tilter: the Angle within 1 degree");
  CHECK(!host::capTimerRunning(), "after a read: the capture timer stopped");
  motionRestart();
  pulseRead(0);
  CHECK(bs[0].pwm && near(bs[0].ang, 100, 1), "after a restart: still PWM");
  CHECK(!has(logFrom(0), "sensor signal"), "after a restart: no second line");
}

static void testPwmResting() {
  motionStart();
  blind(0, 5, true);
  cfgSave();
  host::rest(0);
  pulseRead(0);
  CHECK(bs[0].present && bs[0].pwm, "a PWM tilter resting at its zero: still PWM");
  CHECK(near(bs[0].ang, 5, 1) && bs[0].blind && !bs[0].lost, "resting at its zero: the last good Angle kept, no reading, not a dropout");
  motionRestart();
  pulseRead(0);
  CHECK(bs[0].pwm && bs[0].seen && isnan(bs[0].tilt) && isnan(bs[0].ang), "resting at its zero just after a restart: the tilt unknown, not 0 (#135)");
  host::rest(0, true);
  pulseRead(0);
  CHECK(bs[0].present && bs[0].pwm, "resting at the rail: still the PWM sensor");
}

static void testPwmBackToAnalog() {
  motionStart();
  blind(0, 100, true);
  uint32_t seq = logSeq;
  host::plugAnalog(0, 150);
  pulseRead(0);
  CHECK(!bs[0].pwm && !(pwmSaved & 1) && host::flashBlob("blinds", "pwm") == std::vector<uint8_t>{0},
        "a port that was PWM gets an analog tilter in mid-range: back to analog, saved");
  CHECK(count(logFrom(seq), "sensor signal is analog") == 1 && near(bs[0].ang, 150, 1), "one \"sensor signal is analog\" line");
}

static void testOddResults() {
  motionStart();
  blind(0, 260);
  host::unplug(0);
  pulseRead(0);
  pulseRead(0);
  CHECK(bs[0].present, "two odd plugged-in results in a row: still present");
  pulseRead(0);
  CHECK(!bs[0].present && isnan(bs[0].ang) && isnan(bs[0].judge.good), "a third: gone, its Angle unknown, its last good reading forgotten");
}

static void testAnalogDropout() {
  motionStart();
  blind(0, 260);
  uint32_t seq = logSeq;
  host::dropout(0, 1000);
  pulseRead(0);
  CHECK(bs[0].present && near(bs[0].ang, 260, 1) && bs[0].lost, "an analog dropout away from zero: the last Angle kept, lost");
  CHECK(count(logFrom(seq), "gave no reading (1 time)") == 1, "a dropout: one log line");
  host::advanceMs(1000);
  pulseRead(0);
  CHECK(!bs[0].lost, "the sensor gives readings again");
  host::dropout(0, 1000);
  pulseRead(0);
  CHECK(count(logFrom(seq), "gave no reading") == 1, "a second dropout inside 10 minutes: no line");
  host::advanceMs(601000);
  pulseRead(0);
  host::dropout(0, 1000);
  pulseRead(0);
  CHECK(count(logFrom(seq), "gave no reading (2 times)") == 1, "one after 10 minutes: logged with the count");
}

static void testPwmFramesLost() {
  motionStart();
  blind(0, 100, true);
  digitalWrite(P_EN[0], HIGH);
  delay(20);
  senseWake(0);
  CHECK(near(readAngle(0), 100, 1), "a PWM sensor that is on: read");
  host::dropout(0, 1000);
  delay(150);
  float a = readAngle(0);
  CHECK(near(a, 100, 1) && !bs[0].blind, "frames lost for under 200 ms: the last good share is used");
  delay(100);
  readAngle(0);
  CHECK(bs[0].blind && bs[0].lost, "frames lost for longer: judged as at a rail (here a dropout)");
  sensorOff(0);
}

static void testRailDips() {
  motionStart();
  blind(0, 260);
  digitalWrite(P_EN[0], HIGH);
  delay(20);
  int reads = host::tilter(0).angleReads;
  host::queueMilliVolts(PIN_VIN, {3300, 3300, 3300, 3300, 3200, 3200, 3200, 3200});
  float a = readAngle(0);
  CHECK(host::tilter(0).angleReads - reads == 16 && near(a, 260, 1), "the rail differs between the two probes: read again");
  CHECK(near(vdd, 3.3, 0.001), "the rail from the probes that agree");
  reads = host::tilter(0).angleReads;
  for (int k = 0; k < 6; k++) host::queueMilliVolts(PIN_VIN, {3300, 3300, 3300, 3300, 3200, 3200, 3200, 3200});
  readAngle(0);
  CHECK(host::tilter(0).angleReads - reads == 32, "four tries at most");
  CHECK(near(vdd, 3.25, 0.001), "both probes in range: vdd is their middle");
  host::board().mvQueue.clear();
  host::queueMilliVolts(PIN_VIN, std::vector<int>(32, 3700));
  readAngle(0);
  CHECK(near(vdd, 3.25, 0.001), "probes over 3.6 V: vdd is not changed");
  host::board().mvQueue.clear();
  host::queueMilliVolts(PIN_VIN, {3300, 3300, 3300, 3300, 2400, 2400, 2400, 2400});
  host::queueMilliVolts(PIN_VIN, std::vector<int>(24, 2400));
  readAngle(0);
  CHECK(near(vdd, 3.25, 0.001), "a probe under 2.5 V: vdd is not changed");
  host::board().mvQueue.clear();
  sensorOff(0);
}

// ---- PWM frames (pwmin.h)
static void testCaptureTimer() {
  motionStart();
  capStop(1);
  CHECK(host::capTimers() == 0, "a stop of a port never started: nothing");
  CHECK(!capStart(-1, P_ANG[0]) && !capStart(3, P_ANG[0]) && host::capTimers() == 0, "a start of port -1 or 3: false, nothing made");
  bool ok = capStart(0, P_ANG[0]) && capStart(1, P_ANG[1]) && capStart(2, P_ANG[2]);
  CHECK(ok && host::capTimers() == 1 && host::capTimerStarts() == 1, "three ports started: one timer, started once");
  CHECK(host::pinModeOf(P_ANG[1]) == 0, "a started port's pin is an input");
  capStop(-1);
  capStop(3);
  capStop(0);
  capStop(1);
  CHECK(host::capTimerStops() == 0 && host::capTimerRunning(), "stopped one by one: the timer runs while one is left");
  capStop(2);
  CHECK(host::capTimerStops() == 1 && !host::capTimerRunning(), "the last port stopped: the timer too");
  capStop(2);
  CHECK(host::capTimerStops() == 1, "a second stop: nothing");
}

static void testCaptureFails() {
  motionStart();
  host::failNext("mcpwm_new_capture_timer");
  CHECK(!capStart(0, P_ANG[0]) && !capTimer, "the timer cannot be made: capStart false");
  host::failNext("mcpwm_new_capture_channel");
  CHECK(!capStart(0, P_ANG[0]) && !capChan[0] && !host::capTimerRunning(), "a channel cannot be made: capStart false");
  CHECK(capShare(0) < 0, "after: the port reads no pulses");
}

static void edge(bool rising, uint32_t ticks) { host::capEdge(P_ANG[0], rising, ticks); }
static void frame(uint32_t at, uint32_t high) { edge(true, at); edge(false, at + high); }   // its rise and fall
static void testCaptureFrames() {
  motionStart();
  const uint32_t P = 80000000 / 115;
  host::advanceMs(1);                               // a frame's stamp of 0 means none
  capStart(0, P_ANG[0]);
  edge(false, 10);
  edge(true, 100);
  edge(true, 100 + P);
  CHECK(capFrames[0] == 0, "a falling edge before any rising edge is ignored");
  uint32_t t = 1000000;
  frame(t, P / 4); frame(t + P, P / 4); edge(true, t + 2 * P);
  CHECK(capFrames[0] == 2 && capShare(0) == as5600Share(P / 4, P), "frames at 115 Hz, a quarter high: the share of that frame");
  host::advanceMs(41);
  CHECK(capShare(0) < 0, "41 ms after the last frame: no reading");
  capStart(0, P_ANG[0]);
  CHECK(capFrames[0] == 0 && capPeriod[0] == 0 && capShare(0) < 0, "capStart on a running port: its frames cleared");
  t = 5000000;
  uint32_t L = P + P / 10;
  frame(t, P / 4); edge(true, t + L);
  CHECK(capFrames[0] == 1 && capNom[0] == L, "before a frame length is learned: a frame a tenth longer is taken");
  edge(false, t + L + P / 4); uint32_t at = t + 2 * L + L / 20; edge(true, at);
  CHECK(capFrames[0] == 1 && capBad[0] == 1, "after: a frame 5% off is dropped");
  for (int k = 0; k < 3; k++) { edge(false, at + P / 4); at += L + L / 20; edge(true, at); }
  CHECK(capNom[0] == 0 && capBad[0] == 0 && capFrames[0] == 1, "four misfits in a row: the length is learned again");
  edge(false, at + P / 4); at += P; edge(true, at);
  CHECK(capFrames[0] == 2 && capNom[0] == P, "the next frame is taken and learned");
  edge(false, at + P + 10); at += P; edge(true, at);
  CHECK(capFrames[0] == 2 && capBad[0] == 1, "a frame with its high time not under its period is dropped");
  capStop(0);
}

// ---- moves
static const char *tiltTo(int p, float t) { const char *e = nullptr; lockedDo([&] { e = startTilt(p, t); }); return e; }
static bool is(const char *a, const char *b) { return a && b && !strcmp(a, b); }
static bool braked(int p) { return host::dutyOf(P_IN1[p]) == 255 && host::dutyOf(P_IN2[p]) == 255; }
static bool endsBy(uint32_t ms) { return runUntil(settled, ms); }

static void testWholeMove() {
  motionStart();
  blind(0, 290);
  powered = false;
  uint32_t moves = stats.moves[0], seq = logSeq;
  seenReset();
  CHECK(!tiltTo(0, 50) && host::pinLevel(P_EN[0]) == 1, "a move to tilt 50: accepted, EN high");
  CHECK(blindNow(0).busy && near(bs[0].target, 50, 0.01), "while it moves: busy, the Target set");
  CHECK(endsBy(60000), "the move ends");
  CHECK(seen.firstDir[0] == -1 && seen.firstDuty[0] < 60 && seen.maxDuty[0] >= 99, "a soft start, the right way (the angle falls toward up)");
  CHECK(is(bs[0].last, "reached") && near(bs[0].tilt, 50, 5), "it ends \"reached\" within 5 of tilt 50");
  CHECK(braked(0) && host::pinLevel(P_EN[0]) == 0, "after: motor braked, EN low");
  CHECK(stats.moves[0] == moves + 1 && stats.motorMs > 0 && stats.battMotorMs == stats.motorMs, "the moves counter up one, motor time added (on battery too)");
  CHECK(isnan(bs[0].target) && !blindNow(0).busy, "the Target cleared");
  CHECK(count(logFrom(seq), "reached at tilt") == 1, "one log line with the tilt");
  powered = true;
  uint32_t batt = stats.battMotorMs, all = stats.motorMs;
  tiltTo(0, -20);
  endsBy(60000);
  CHECK(stats.motorMs > all && stats.battMotorMs == batt, "with input power: motor time added, not to the battery's");
}

static void testAlreadyThere() {
  motionStart();
  blind(0, 245);
  seenReset();
  tiltTo(0, 50);
  endsBy(5000);
  CHECK(is(bs[0].last, "already there") && !seen.on[0], "a move to where it already is: \"already there\", the motor never driven");
}

// The stall rule as the code has it today (F-5 asks for 250 ms: a product question, filed apart): no check while the
// gear play is taken up (tune.graceMs), then the rod has to move within the stall time (tune.stallMs).
static void testStall() {
  motionStart();
  blind(0, 290);
  uint32_t stalls = stats.stalls[0], seq = logSeq;
  host::hold(0);                                   // held from the start, part-way between its Marks
  seenReset();
  tiltTo(0, 50);
  endsBy(60000);
  uint32_t ranFor = seen.offAt[0] - seen.onAt[0];
  CHECK(ranFor >= tune.graceMs && ranFor < tune.graceMs + 100,
        "rod held: the motor braked as the gear play time ends (it has stood still for longer than the stall time)");
  CHECK(count(logFrom(seq), "trying the other direction") == 1, "no progress at all: one try the other way");
  CHECK(is(bs[0].last, "blocked (stalled)") && stats.stalls[0] == stalls + 1 && movesStalled[0] == 1, "it ends \"blocked (stalled)\", the stalls counters up one");
  CHECK(near(blindNow(0).tilt, 0, 2) && cfg.b[0].motSign == 1, "the Current tilt is reported, not the Target; the direction put back");
  host::letGo(0);
  motionStart();
  blind(0, 290);
  seq = logSeq;
  seenReset();
  tiltTo(0, -100);
  run(2000);
  host::hold(0);                                   // held part-way through the move
  uint32_t heldAt = millis();
  endsBy(60000);
  uint32_t afterHold = seen.offAt[0] - heldAt;
  CHECK(afterHold >= tune.stallMs && afterHold <= 2 * tune.stallMs + 250,
        "rod held part-way: the motor braked one to two stall times after the hold (the rod had turned: no gear play wait)");
  CHECK(is(bs[0].last, "blocked (stalled)") && !has(logFrom(seq), "other direction"), "it ends \"blocked (stalled)\", no turn-round after progress");
  host::letGo(0);
}

static void testEndStop() {
  motionStart();
  host::HostTilter &t = blind(0, 230);
  t.lo = 205;
  tiltTo(0, 100);
  endsBy(60000);
  CHECK(is(bs[0].last, "reached (end stop)"), "against its end stop near the up Mark, Target 100: \"reached (end stop)\"");
}

static void testWiredRound() {
  motionStart();
  host::HostTilter &t = blind(0, 290);
  t.phys = -1;
  t.hi = 320;
  uint32_t seq = logSeq;
  tiltTo(0, 50);
  endsBy(60000);
  Settings saved;
  std::vector<uint8_t> b = host::flashBlob("blinds", "cfg");
  memcpy(&saved, b.data(), std::min(b.size(), sizeof saved));
  CHECK(count(logFrom(seq), "going the wrong way") == 1, "a motor wired the other way round: it turns round once");
  CHECK(is(bs[0].last, "reached") && cfg.b[0].motSign == -2 && saved.b[0].motSign == -2, "it reaches, the direction saved in flash as seen");
}

static void testNoReadingMidMove() {
  motionStart();
  blind(0, 290);
  tiltTo(0, -50);
  run(1500);
  host::dropout(0, 5000);
  endsBy(30000);
  CHECK(is(bs[0].last, "stopped: no reading from the sensor"), "the sensor gives nothing for over a second: it stops and says why");
}

static void testUnpluggedBeforeMove() {
  motionStart();
  blind(0, 290);
  host::unplug(0);
  pulseRead(0);
  pulseRead(0);                                  // two odd results: still present (testOddResults)
  seenReset();
  CHECK(!tiltTo(0, 50), "the move is accepted (the blind was there at its last reads)");
  endsBy(5000);
  CHECK(is(bs[0].last, "no tilter plugged in") && !seen.on[0], "unplugged before a move starts: \"no tilter plugged in\", the motor never driven");
}

static void testTimeLimit() {
  motionStart();
  host::HostTilter &t = blind(0, 290);
  t.degPerS = 2.5f;
  tune.moveMaxS = 2;
  tiltTo(0, 50);
  endsBy(30000);
  CHECK(is(bs[0].last, "stopped: time limit"), "a move past the time limit: \"stopped: time limit\"");
}

static void testOneAtATime() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  parMode = 0;
  seenReset();
  tiltTo(0, 50);
  tiltTo(1, 50);
  CHECK(bs[1].queued && blindNow(1).busy && near(bs[1].target, 50, 0.01) && !movingPort(1), "one at a time: blind 2 waits, busy, its Target set");
  endsBy(60000);
  CHECK(seen.maxOn == 1 && seen.onAt[1] > seen.offAt[0], "one at a time: only one motor on at any moment, blind 2 after blind 1");
  CHECK(is(bs[0].last, "reached") && is(bs[1].last, "reached"), "one at a time: both reach");
}

static void testTogether() {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  parMode = 1;
  seenReset();
  for (int p = 0; p < PORTS; p++) tiltTo(p, 50);
  endsBy(60000);
  CHECK(seen.maxOn == 3, "together: all three motors on at the same time");
  CHECK(is(bs[0].last, "reached") && is(bs[1].last, "reached") && is(bs[2].last, "reached"), "together: all three reach (F-2)");
}

static void testWaitingUnplugged() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  parMode = 0;
  tiltTo(0, 50);
  tiltTo(1, 50);
  run(500);
  host::unplug(1);
  for (int k = 0; k < 3; k++) pulseRead(1);       // its third odd result: gone
  endsBy(60000);
  CHECK(is(bs[1].last, "no tilter plugged in") && isnan(bs[1].target) && !bs[1].queued, "a waiting blind unplugged before its turn: the reason kept, its Target cleared");
}

static int traced(char c, int pin) { std::string s = host::pinTrace(pin); return (int)std::count(s.begin(), s.end(), c); }
static void testNewTarget() {
  motionStart();
  blind(0, 290);
  tiltTo(0, 50);
  run(1500);
  int wakes = traced('O', P_ANG[0]);
  CHECK(mvs[0].st == MS_RUN && !tiltTo(0, -50), "a new Target during a move: accepted");
  endsBy(60000);
  CHECK(is(bs[0].last, "reached") && near(bs[0].tilt, -50, 5), "it carries on to the new Target");
  CHECK(traced('O', P_ANG[0]) == wakes, "with no second wake");
}

static void testStartAngle() {
  motionStart();
  host::plugAnalog(0, 290).degPerS = 15;
  pulseRead(0);
  const char *e = nullptr;
  lockedDo([&] { e = startAngle(0, 250); });
  endsBy(60000);
  CHECK(!e && near(host::tilter(0).wrapped(), 250, 2), "startAngle with no Marks: the rod within 2 degrees of the Angle asked for");
}

static void testRefusals() {
  motionStart();
  blind(0, 290);
  const char *r[6];
  lockedDo([&] {
    r[0] = startTilt(-1, 0); r[1] = startTilt(3, 0); r[2] = startAngle(-1, 0); r[3] = startAngle(3, 0);
    r[4] = jog(-1, 1, 100, 100, false); r[5] = jog(3, 1, 100, 100, false);
  });
  bool ok = true;
  for (auto *x : r) ok = ok && is(x, "no such blind");
  CHECK(ok, "port -1 and 3: \"no such blind\" (startTilt, startAngle, jog)");
  motorsHeld = true;
  lockedDo([&] { r[0] = startTilt(0, 0); r[1] = startAngle(0, 0); r[2] = jog(0, 1, 100, 100, false); });
  CHECK(is(r[0], "restarting") && is(r[1], "restarting") && is(r[2], "restarting"), "motorsHeld: \"restarting\"");
  motorsHeld = false;
  vbatRest = 3.34f;
  lockedDo([&] { r[0] = startTilt(0, 0); r[1] = startAngle(0, 0); r[2] = jog(0, 1, 100, 100, false); });
  CHECK(is(r[0], "battery too low") && is(r[1], "battery too low") && is(r[2], "battery too low"), "resting cell under 3.35 V: \"battery too low\" (Motor cut-off)");
  vbatRest = 3.9f;
  cfg.b[0].open = NAN;
  CHECK(is(tiltTo(0, 0), "not set up yet"), "no Marks: startTilt \"not set up yet\"");
  CHECK(!moving(), "nothing started");
}

static const char *jogNow(int p, int d, uint32_t ms, bool seek = false) {
  const char *e = nullptr;
  lockedDo([&] { e = jog(p, d, 100, ms, seek); });
  return e;
}
static void testJog() {
  motionStart();
  blind(0, 290);
  seenReset();
  jogNow(0, 1, 500);
  run(300);
  CHECK(host::motorRunning(0), "a jog of 500 ms: the motor on");
  jogNow(0, 1, 500);
  run(400);
  CHECK(host::motorRunning(0), "a second call the same way before the end: the end pushed out");
  run(1000);
  CHECK(!moving() && is(bs[0].last, "jog"), "then it ends \"jog\"");
  jogNow(0, 1, 500);
  run(100);
  jogNow(0, -1, 500);
  CHECK(mvs[0].kind == MV_JOG && mvs[0].jogDir == -1 && mvs[0].st == MS_WAKE, "a call the other way starts a new jog");
  endsBy(5000);
  uint32_t at = millis();
  jogNow(0, 1, 5000);
  CHECK(mvs[0].deadline - at == 2030, "5000 ms asked: cut to 2000");
  endsBy(10000);
}

static void testJogLearns() {
  motionStart();
  blind(0, 290);
  uint32_t seq = logSeq;
  jogNow(0, 1, 1500);
  endsBy(10000);
  Settings saved;
  memcpy(&saved, host::flashBlob("blinds", "cfg").data(), sizeof saved);
  CHECK(cfg.b[0].motSign == 2 && saved.b[0].motSign == 2, "a jog of more than 4 degrees, no direction known: learned and saved");
  CHECK(count(logFrom(seq), "motor direction learned (+1)") == 1, "a log line");
}

static void testSeek() {
  motionStart();
  host::HostTilter &t = blind(0, 290);
  t.lo = 250;
  uint32_t at = millis();
  jogNow(0, -1, 30000, true);
  endsBy(40000);
  CHECK(is(bs[0].last, "jog: stalled") && millis() - at < 20000 && near(t.rod, 250, 0.01), "a seek toward an end stop stops by itself there, well inside 30 s");
}

static void testStopWithWaiting() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  parMode = 0;
  tiltTo(0, 50);
  tiltTo(1, 50);
  run(1500);
  lockedDo(moveStop);
  CHECK(braked(0) && !bs[1].queued && isnan(bs[1].target) && !blindNow(1).busy, "stop with another waiting: braked, the waiting one no longer busy");
  endsBy(5000);
  CHECK(is(bs[0].last, "stopped") && !movingPort(1), "it ends \"stopped\", the waiting one never starts");
}

static void testStopEndsGentle() {
  motionStart();
  blind(0, 290);
  ramp[0] = {true, 0, 50, millis(), 60000, 0};
  lockedDo(moveStop);
  CHECK(!rampAny(), "moveStop while a gentle move is set: it is ended too");
}

static void testRecording() {
  motionStart();
  host::HostTilter &a = blind(0, 290);
  blind(1, 290);
  a.degPerS = 1;
  tiltTo(0, -100);
  run(100);
  tiltTo(1, 50);
  bool apart = true, motor = false;
  endsBy(200000);
  for (int i = 1; i < traceN; i++) apart = apart && trace[i].t - trace[i - 1].t >= 4;
  for (int i = 0; i < traceN; i++) motor = motor || (trace[i].st & 16);
  CHECK(tracePort == 0, "the move recording: the first move that started");
  CHECK(apart && motor, "points 40 ms or more apart, the motor-on bit set while it ran");
  CHECK(traceN == TRACE_N, "never more than 1500 points");
}

static void testBlindNow() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  parMode = 0;
  tiltTo(0, 50);
  tiltTo(1, -50);
  run(3000);
  BlindReport r = blindNow(0);
  CHECK(r.busy && r.movable && near(r.target, 50, 0.01) && near(r.tilt, tiltOf(0, mvs[0].live), 0.01) && r.tilt > 5,
        "blindNow during a move: the live tilt, busy, the Target, movable");
  CHECK(blindNow(1).busy, "blindNow for a waiting blind: busy");
  CHECK(firstMoving() == 0 && msign(0) == 1 && near(arcX(0, 245), 45, 0.01) && near(xOfTilt(0, -50), -45, 0.01),
        "the developer page's helpers: the first blind moving, its motor direction, degrees from open");
  endsBy(60000);
  CHECK(firstMoving() == -1, "nothing moving: -1");
}

// ---- move requests through the controller's adapter (EspMoves)
static void testRequests() {
  motionStart();
  blind(0, 290);
  vbatRest = 3.45f;                                 // Critical battery, above the Motor cut-off
  MoveResult r = moveBlinds(moveAsk(FROM_SCHEDULE, -1, 30, 0, 0x01));
  CHECK(r.started == 0 && is(r.why, "battery critical: Schedules paused") && !moving(), "a Schedule at Critical battery: nothing started");
  r = moveBlinds(moveAsk(FROM_APP, 0, 30));
  CHECK(r.started == 1 && movingPort(0), "the same from the app: it starts");
  endsBy(60000);
  vbatRest = 3.9f;
  r = moveBlinds(moveAsk(FROM_APP, 0, -40, 600000));
  CHECK(r.started == 1 && ramp[0].on && near(ramp[0].from, bs[0].tilt, 0.01) && near(ramp[0].to, -40, 0.01) && ramp[0].durMs == 600000 && !moving(),
        "a gentle request from the app: a gentle move from the Current tilt, no motor yet");
  r = moveBlinds(moveAsk(FROM_APP, 0, 10));
  CHECK(!ramp[0].on && movingPort(0), "a plain app command after it ends it");
  endsBy(60000);
}

// ---- settings changes (cfgApply)
static Settings savedCfg() {
  Settings s;
  std::vector<uint8_t> b = host::flashBlob("blinds", "cfg");
  memcpy(&s, b.data(), std::min(b.size(), sizeof s));
  return s;
}
static void apply(const Settings &n) { lockedDo([&] { cfgApply(n); }); }
static void testNewMarksWhileMoving() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  tiltTo(0, 50);
  tiltTo(1, 50);
  run(1500);
  Settings n = cfg;
  n.b[0].open = 280;
  apply(n);
  CHECK(is(bs[0].last, "stopped: settings changed") && !movingPort(0), "new Marks for a moving blind: stopped, \"settings changed\"");
  CHECK(near(bs[0].tilt, tiltOfMarks(Marks{200, 280, 20}, bs[0].ang), 0.01), "its tilt worked out from the new Marks");
  CHECK(savedCfg().b[0].open == 280, "the settings saved in flash");
  CHECK(movingPort(1), "the other blind still moving");
  endsBy(60000);
}

static void testNewMarksWaitingAndGentle() {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  parMode = 0;
  tiltTo(0, 50);
  tiltTo(1, 50);
  moveBlinds(moveAsk(FROM_SCHEDULE, -1, 30, 600000, 0x04));
  CHECK(bs[1].queued && ramp[2].on, "blind 2 waits, blind 3 on a gentle move");
  Settings n = cfg;
  n.b[1].open = n.b[2].open = 280;
  apply(n);
  CHECK(!bs[1].queued && isnan(bs[1].target) && !blindNow(1).busy, "new Marks for a waiting blind: no longer busy, its Target cleared");
  CHECK(!ramp[2].on, "new Marks for a blind on a gentle move: the gentle move off");
  CHECK(movingPort(0), "the blind whose Marks stayed carries on");
  endsBy(60000);
}

static void testNameOnly() {
  motionStart();
  blind(0, 290);
  tiltTo(0, 50);
  run(1500);
  Settings n = cfg;
  strlcpy(n.b[0].name, "Den", sizeof n.b[0].name);
  apply(n);
  CHECK(movingPort(0) && !strcmp(cfg.b[0].name, "Den"), "only a name changes during a move: the move carries on");
  endsBy(60000);
  CHECK(is(bs[0].last, "reached"), "and reaches");
}

static void testDirectionChange() {
  motionStart();
  blind(0, 290);
  tiltTo(0, 50);
  run(1500);
  Settings n = cfg;
  n.b[0].motSign = -1;
  apply(n);
  CHECK(!movingPort(0) && is(bs[0].last, "stopped: settings changed") && cfg.b[0].motSign == -1, "the motor direction flipped: stopped, the asked direction kept");
  motionStart();
  blind(0, 290);
  tiltTo(0, 80);
  run(3000);
  n = cfg;                                         // asked before the move learned anything: +1
  n.b[0].open = 285;
  apply(n);
  CHECK(cfg.b[0].motSign == 2, "a change that does not touch the direction keeps what the stopped move learned");
}

static void testNewZone() {
  motionStart();
  Settings n = cfg;
  strlcpy(n.tz, "EST5EDT,M3.2.0,M11.1.0", sizeof n.tz);
  apply(n);
  CHECK(!strcmp(getenv("TZ"), "EST5EDT,M3.2.0,M11.1.0"), "a new time zone: the running zone changed at once");
  n = cfg;
  strlcpy(n.tz, "CST6CDT,M3.2.0,M11.1.0", sizeof n.tz);
  apply(n);
}

static void testMarksNeverRead() {
  motionStart();
  Settings n = cfg;
  n.b[2].up = 200; n.b[2].open = 290; n.b[2].down = 20;
  apply(n);
  CHECK(!bs[2].seen && isnan(bs[2].tilt), "new Marks for a blind never read: its tilt still unknown");
}

// ---- the watch and Follow (ADR 0004)
static int highs(int p) { return traced('1', P_EN[p]); }   // times EN went high since the last clearTrace
// Past the first 3.5 s of the minute, when uiActive is true for everyone (blinds_pass.h): nobody is looking from here.
static void nobodyLooking() { uint32_t m = millis() % 60000; if (m < 4000) run(4000 - m); }
static void testIdleQuiet() {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  nobodyLooking();
  host::clearTrace();
  run(10000);
  CHECK(highs(0) + highs(1) + highs(2) == 0, "idle, nobody looking, Follow off, every port seen: no sensor switched on in 10 s");
}

static void testIdleLooking() {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  lastWeb = millis() ? millis() : 1;               // someone has the app open (uiActive: for 8 s)
  run(1000);
  bool turn = true;
  for (int k = 0; k < 6; k++) {
    host::clearTrace();
    run(1000);
    int p = (int)(tickTimes.idlePort + PORTS - 1) % PORTS;   // the port read last
    turn = turn && highs(p) == 1 && highs(0) + highs(1) + highs(2) == 1;
  }
  CHECK(turn, "idle with someone looking: one port read each second, in turn");
}

static void testFollowPace() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  syncMode = 1;
  nobodyLooking();
  host::clearTrace();
  run(3500);
  int slow = highs(0) + highs(1) + highs(2);
  lastWeb = millis() ? millis() : 1;               // someone has the app open (uiActive: for 8 s)
  host::clearTrace();
  run(3500);
  int quick = highs(0) + highs(1) + highs(2);
  CHECK(slow == 3 || slow == 4, "Follow on, two movable blinds, nobody looking: a read each second");
  CHECK(quick == 10 || quick == 9, "someone looking: every 350 ms");
}

static void followSetUp(bool follow) {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  syncMode = follow;
  lastWeb = millis() ? millis() : 1;               // someone has the app open (uiActive: for 8 s)
  run(3500);                                       // each blind read once: where the controller left it
}
static void testFollowHand() {
  followSetUp(true);
  uint32_t seq = logSeq;
  seenReset();
  host::turnByHand(0, -27);                        // 30 tilt
  CHECK(runUntil([] { return sensorPort == 0; }, 5000), "Follow on, blind 1 turned by hand: its sensor kept on");
  host::clearTrace();
  run(1000);
  CHECK(host::pinLevel(P_EN[0]) == 1 && highs(0) == 0 && near(bs[0].tilt, 30, 2), "read every 100 ms with its sensor on");
  CHECK(runUntil([] { return movingPort(1); }, 3000), "1.5 s after it holds still: the others move");
  endsBy(60000);
  CHECK(near(bs[1].tilt, 30, 5) && near(bs[2].tilt, 30, 5) && !seen.on[0], "blinds 2 and 3 at its tilt, blind 1 not driven");
  CHECK(count(logFrom(seq), "turned by hand") == 1, "one \"turned by hand\" line");
}

static void testHandNoFollow() {
  followSetUp(false);
  seenReset();
  host::turnByHand(0, -27);
  run(8000);
  CHECK(seen.maxOn == 0, "Follow off, blind 1 turned by hand: no blind moves");
  CHECK(near(blindNow(0).tilt, 30, 2), "the app shows blind 1's new tilt at its next read (F-12)");
}

static void testAppMoveNoFollow() {
  followSetUp(true);
  seenReset();
  moveBlinds(moveAsk(FROM_APP, 0, 50));
  endsBy(60000);
  run(8000);
  CHECK(seen.on[0] && !seen.on[1] && !seen.on[2], "Follow on, blind 1 moved from the app: blinds 2 and 3 do not move");
}

static void testSetupQuiet() {
  followSetUp(true);
  seenReset();
  bool kept = true;
  for (int k = 0; k < 3; k++) {
    hand.setupOpen(1, millis());                   // the app asks every second
    run(1000);
    kept = kept && sensorPort == 1 && host::pinLevel(P_EN[1]) == 1;
  }
  host::turnByHand(0, -27);
  run(8000);
  CHECK(kept, "Setup open for blind 2: its sensor kept on");
  CHECK(seen.maxOn == 0, "blind 1 turned by hand within 15 s: nothing followed");
}

static void testWatchMoves() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  watchSync(0);
  CHECK(sensorPort == 0 && host::pinLevel(P_EN[0]) == 1, "the watch on blind 1: its sensor on");
  watchSync(1);
  CHECK(sensorPort == 1 && host::pinLevel(P_EN[0]) == 0 && host::pinLevel(P_EN[1]) == 1, "the watch moves to blind 2: the first sensor off");
  tiltTo(0, 50);
  CHECK(sensorPort == -1 && host::pinLevel(P_EN[1]) == 0, "a move that starts ends the watch");
  watchSync(1);
  watchSync(0);
  CHECK(sensorPort == 0 && host::pinLevel(P_EN[0]) == 1, "the watch leaves a blind that is moving: its sensor stays on");
  endsBy(60000);
}

// ---- Setup (the Marks)
static const char *mark(int p, const char *w) { const char *e = nullptr; lockedDo([&] { e = setMark(p, w); }); return e; }
static void testWholeSetup() {
  motionStart();
  host::HostTilter &t = host::plugAnalog(0, 250);
  t.degPerS = 15;
  t.lo = 195;
  t.hi = 385;
  pulseRead(0);
  uint32_t seq = logSeq;
  jogNow(0, -1, 30000, true);
  endsBy(30000);
  const char *up = mark(0, "up");
  while (t.wrapped() < 284 && t.wrapped() > 100) { jogNow(0, 1, 500); run(200); }
  endsBy(5000);
  const char *open = mark(0, "open");
  jogNow(0, 1, 30000, true);
  endsBy(30000);
  const char *down = mark(0, "down");
  CHECK(!up && !open && !down, "a whole Setup: each mark taken");
  Settings s = savedCfg();
  CHECK(near(s.b[0].up, 195, 2) && near(s.b[0].open, 290, 5) && near(s.b[0].down, 25, 2), "the three Marks saved in flash");
  CHECK(count(logFrom(seq), ": marked ") == 3, "a \"marked\" line each");
  CHECK(near(tiltOf(0, s.b[0].up), 100, 0.01) && near(tiltOf(0, s.b[0].open), 0, 0.01) && near(bs[0].tilt, -100, 1),
        "tilt 100, 0 and -100 at the three places");
  tiltTo(0, 50);
  endsBy(60000);
  CHECK(is(bs[0].last, "reached"), "then a move to tilt 50 ends \"reached\"");
}

static void testMarkUpResetsDirection() {
  motionStart();
  blind(0, 290);
  cfg.b[0].motSign = -2;
  CHECK(!mark(0, "up") && cfg.b[0].motSign == -1, "mark up on a blind whose direction was seen: back to assumed, same way");
}

static void testMarksClear() {
  motionStart();
  blind(0, 290);
  uint32_t seq = logSeq;
  CHECK(!mark(0, "clear"), "clear: accepted");
  Settings s = savedCfg();
  CHECK(isnan(cfg.b[0].up) && isnan(cfg.b[0].open) && isnan(cfg.b[0].down) && isnan(s.b[0].open), "the three Marks gone, saved");
  CHECK(isnan(bs[0].tilt) && count(logFrom(seq), "marks cleared") == 1, "the tilt unknown, a \"marks cleared\" line");
}

static void testMarkRefusals() {
  motionStart();
  blind(0, 290);
  CHECK(is(mark(3, "up"), "no such blind") && is(mark(-1, "up"), "no such blind"), "port 3: \"no such blind\"");
  tiltTo(0, 50);
  CHECK(is(mark(0, "up"), "wait until it stops"), "during a move: \"wait until it stops\"");
  endsBy(60000);
  CHECK(is(mark(1, "up"), "no tilter plugged in"), "an empty port: \"no tilter plugged in\"");
  Marks before = marksOf(0);
  CHECK(is(mark(0, "sideways"), "unknown mark"), "a word that is not a mark: \"unknown mark\"");
  Marks after = marksOf(0);
  CHECK(after.up == before.up && after.open == before.open && after.down == before.down, "the Marks unchanged");
}

static void testMarkUnsteady() {
  motionStart();
  blind(0, 290);
  host::turnByHand(0, -20, 3000);
  CHECK(is(mark(0, "up"), "the slats are still moving: let them settle, then tap again"), "turned by hand during the steady reading");
  run(3000);
  host::dropout(0, 3000);
  CHECK(is(mark(0, "up"), "the sensor gave no reading: check the tilter's cable, then tap again"), "the sensor gives nothing during it");
}

// fn runs in the first wait of the steady reading (the lock let go), as another task would.
static void inFirstWait(std::function<void()> fn) {
  host::duringDelay([fn] {
    if (host::held(mx)) { inFirstWait(fn); return; }
    lockedDo(fn);
  });
}
static void testMarkInterrupted() {
  motionStart();
  blind(0, 290);
  blind(1, 290);
  inFirstWait([] { startTilt(1, 50); });
  CHECK(is(mark(0, "up"), "wait until it stops"), "a move starts during a wait: \"wait until it stops\"");
  endsBy(60000);
  inFirstWait([] { watchSync(1); });
  CHECK(is(mark(0, "up"), "interrupted: tap again"), "the watch goes to another blind during a wait: \"interrupted: tap again\"");
  host::board().delayHook = nullptr;
}

static int freeWaits = 0;
static void countWaits() {
  host::duringDelay([] { if (!host::held(mx)) freeWaits++; countWaits(); });
}
static void testMarkLock() {
  motionStart();
  blind(0, 290);
  freeWaits = 0;
  bool heldAfter = false;
  countWaits();
  lockedDo([&] { setMark(0, "up"); heldAfter = host::held(mx); });
  host::board().delayHook = nullptr;
  CHECK(freeWaits == 12, "the steady reading: the lock free inside each 50 ms wait");
  CHECK(heldAfter && host::takeFaults() == 0, "and held when setMark returns, with no board fault");
}

// ---- the secured channel (sec.h): keys, Pairing, Join requests, sealed commands, the proofs with the Tilt Hub
static std::string wireDir;                         // test/wire (link.json, keys.json, fw_sig.json)
static std::string readFile(const std::string &path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
static std::vector<uint8_t> bytesOf(const std::string &hex) {
  std::vector<uint8_t> b(hex.size() / 2);
  unhex(hex, b.data(), b.size());
  return b;
}
static std::string strOf(const std::string &hex) { std::vector<uint8_t> b = bytesOf(hex); return std::string(b.begin(), b.end()); }
static std::string b64Of(const std::vector<uint8_t> &b) {
  uint8_t out[200];
  size_t n = 0;
  mbedtls_base64_encode(out, sizeof out, &n, b.data(), b.size());
  return std::string((char *)out, n);
}
static int num(const std::string &j, const char *key) {     // a number field of a flat JSON answer (-999: none)
  std::string k = std::string("\"") + key + "\":";
  size_t i = j.find(k);
  return i == std::string::npos ? -999 : atoi(j.c_str() + i + k.size());
}
static std::string errOf(const std::string &j) { return jsonStr(j, "err"); }
static std::string refused(const char *why) { return std::string("{\"ok\":0,\"err\":\"") + why + "\"}"; }
static const std::string OK = "{\"ok\":1}";

static httpd_req_t req;
static bool locksFree() { return !host::held(mx) && !host::held(secMx); }
// pairDo, recoverDo and secDo, each followed by the check that the controller lock and secMx are free again and the
// board saw no fault.
static int pair(const std::string &b, std::string &out, bool ask = false) {
  int st = atoi(pairDo(b, out, ask));
  CHECK(locksFree() && host::takeFaults() == 0, "pairDo: the locks are free, no board fault");
  return st;
}
static int recoverStart(const std::string &b, std::string &out) {
  int st = atoi(recoverDo(b, out));
  CHECK(locksFree() && host::takeFaults() == 0, "recoverDo: the locks are free, no board fault");
  return st;
}
struct Answer { int st; std::string out; };          // the status, and the answer: opened when 200, else as it came
static Answer sendFrame(const SimPhone &p, const std::string &frame, bool *fromHub = nullptr) {
  std::string resp;
  int st = atoi(secDo(frame, resp, &req, fromHub));
  CHECK(locksFree() && host::takeFaults() == 0, "secDo: the locks are free, no board fault");
  return {st, st == 200 ? p.open(frame, resp) : resp};
}
// The routes a test sent to their handler (a paired phone that may send it), for the check at the end that every
// route in routes[] has a test.
static std::set<std::string> reached;
static Answer send(SimPhone &p, const std::string &cmd) {
  size_t q = cmd.find('?');
  std::string path = cmd.substr(0, q), query = q == std::string::npos ? "" : cmd.substr(q + 1);
  int slot = -1;
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used == 1 && !memcmp(keys[i].id, p.cid, 8)) slot = i;
  const RouteRule *rule = routeRule(path);
  bool may = slot >= 0 && rule && !permitQuery(rule->who, keys[slot].role, slot == hubSlot(), query, p.cidHex());
  Answer a = sendFrame(p, p.seal(cmd, bootId));
  if (may && a.st == 200 && a.out != "{\"ok\":0,\"err\":\"not paired\"}") reached.insert(path);
  return a;
}
static int slotOf(const SimPhone &p) {
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used && !memcmp(keys[i].id, p.cid, 8)) return i;
  return -1;
}
static bool keysInFlash() {
  std::vector<uint8_t> f = host::flashBlob("blinds", "keys");
  return f.size() == sizeof keys && !memcmp(f.data(), keys, sizeof keys);
}
// A controller with the motion code, every port empty, up for a second.
static void secStart() { motionStart(); host::advanceMs(1000); }
static bool pairFirst(SimPhone &p, const char *name = "Ann's iPhone") {
  std::string out;
  return pair(p.body(name), out) == 200 && p.finish(out);
}
static bool askJoin(SimPhone &p, const char *name) {          // 10 s after the last ask
  host::advanceMs(10001);
  std::string out;
  return pair(p.body(name), out, true) == 200 && p.finish(out);
}
static bool approve(SimPhone &owner, SimPhone &p, bool asOwner = false) {
  return send(owner, "/api/approve?cid=" + p.cidHex() + "&ok=1" + (asOwner ? "&owner=1" : "")).out == OK;
}
static bool addGuest(SimPhone &owner, SimPhone &p, const char *name) { return askJoin(p, name) && approve(owner, p); }
static void lockedPut(int slot, uint8_t used, uint8_t role, uint8_t idByte, const char *name) {
  lockedDo([&] {
    ClientKey &k = keys[slot];
    memset(&k, 0, sizeof k);
    k.used = used; k.role = role;
    memset(k.id, idByte, 8);
    memset(k.key, idByte + 1, 32);
    strlcpy(k.name, name, sizeof k.name);
  });
}

// ---- the Tilt Hub as the controller meets it on Thread (hub_link.h): its own key, paired as a Guest and marked by
// the owner through the real /api/hubkey; it builds each datagram with tilt_link.h as the hub does, hands it to
// hubHeard from its address, and reads the answers (pieces joined with PieceJoin).
static sockaddr_in6 addr6(uint8_t last) {            // fd00::last, port 49100
  sockaddr_in6 a = {};
  a.sin6_family = AF_INET6;
  a.sin6_port = htons(HUB_PORT);
  a.sin6_addr.s6_addr[0] = 0xfd;
  a.sin6_addr.s6_addr[15] = last;
  return a;
}
static bool sameAddr(const sockaddr_in6 &a, const sockaddr_in6 &b) { return !memcmp(&a.sin6_addr, &b.sin6_addr, 16); }
static bool everyoneAddr(const sockaddr_in6 &a) { return a.sin6_addr.s6_addr[0] == 0xff && a.sin6_addr.s6_addr[1] == 0x02 && a.sin6_addr.s6_addr[15] == 1; }
// The answer in the datagrams hubHeard gave back: the status and the rest, pieces joined (st 0: none, or not one answer).
static Answer answerOf(const std::vector<std::string> &dgs, char type) {
  if (dgs.empty()) return {0, ""};
  std::string body;
  if (dgs[0][0] == DG_PIECES) {
    PieceJoin pj;
    PieceJoin::Got g = PieceJoin::BAD;
    for (const std::string &d : dgs) g = pj.add(d.substr(3), body);
    if (g != PieceJoin::DONE) return {0, ""};
  } else {
    if (dgs.size() != 1 || dgs[0][0] != dgReply(type)) return {0, ""};
    body = dgs[0].substr(3);
  }
  std::string ans;
  int st = dgStatus(body, ans);
  return {st, ans};
}
struct SimHub {
  SimPhone key;                                      // its own key, as a phone's
  sockaddr_in6 at = addr6(1);                        // its address on Thread
  uint8_t link[32] = {0};                            // the link key, once its key is marked
  uint16_t seq = 0x0100;
  PushState ps;                                      // the hub's own rule for pushes (tilt_link.h pushAccept)
  std::vector<std::string> raw(char type, const std::string &payload, const sockaddr_in6 *from = nullptr) {
    std::string dg = dgEncode(type, ++seq, payload);
    std::vector<std::string> out = hubHeard(dg.data(), (int)dg.size(), from ? *from : at);
    CHECK(locksFree() && host::takeFaults() == 0, "hubHeard: the locks are free, no board fault");
    return out;
  }
  Answer ask(char type, const std::string &payload, const sockaddr_in6 *from = nullptr) { return answerOf(raw(type, payload, from), type); }
  Answer hello(const sockaddr_in6 *from = nullptr) { return ask(DG_HELLO, "", from); }
  std::string proofOf(Proof p, const std::string &msg) const { return proof(link, p, bootId, msg); }
  // The hub's answer to a push: the time, with its proof (mac "" for a good one).
  bool timeAnswer(long epoch, const std::string &mac = "") {
    std::string ts = std::to_string(epoch);
    return raw(DG_TIME, "200" + ts + "." + (mac.empty() ? proofOf(Proof::HubTime, ts) : mac)).empty();
  }
  // A command sealed with the hub's key: the answer opened.
  Answer command(const std::string &cmd) {
    std::string frame = key.seal(cmd, bootId);
    Answer a = ask(DG_COMMAND, frame);
    if (a.st == 200) a.out = key.open(frame, a.out);
    return a;
  }
  Answer begin(const std::string &spec, const std::string &mac = "") { return ask(DG_BEGIN, spec + "." + (mac.empty() ? proofOf(Proof::HubOta, spec) : mac)); }
  Answer piece(uint32_t off, const std::string &bytes, const sockaddr_in6 *from = nullptr) {
    std::string p(4, 0);
    for (int i = 0; i < 4; i++) p[i] = (char)(off >> (24 - 8 * i));
    return ask(DG_PIECE, p + bytes, from);
  }
  Answer end(const sockaddr_in6 *from = nullptr) { return ask(DG_END, "", from); }
  // A push as the hub takes it: proven with the link key, and new by its boot count, boot id and count.
  PushVerdict take(const std::string &dg) {
    PushIn p = pushParse(dg.substr(3));
    std::string boot = linkJsonStr(p.json, "boot");
    uint8_t b[4] = {0};
    bool proven = p.n && unhex(boot, b, 4) && proofOk(link, Proof::CtlPush, b, p.json + std::to_string(p.n), p.mac);
    size_t at = p.json.find("\"bn\":");
    uint32_t bn = at == std::string::npos ? 0 : (uint32_t)strtoul(p.json.c_str() + at + 5, nullptr, 10);
    PushResult r = pushAccept(ps, proven, bn, boot, p.n);
    ps = r.state;
    return r.verdict;
  }
};
// The hub let in: it asks to join, the owner approves it and marks its key (/api/hubkey). Its link key from then on.
static bool hubIn(SimPhone &owner, SimHub &hub) {
  bool ok = askJoin(hub.key, "Tilt Hub") && approve(owner, hub.key) && send(owner, "/api/hubkey?cid=" + hub.key.cidHex()).out == OK;
  linkKey(hub.key.key, hub.link);
  return ok && hubSlot() >= 0;
}
// What the fake chip sent of one type ('S' pushes, 'L' log lines, 'G' the goodbye), and the chip's calls of one name.
static std::vector<Sent> sentOf(char type) {
  std::vector<Sent> o;
  for (const Sent &x : chip().sent) if (!x.dg.empty() && x.dg[0] == type) o.push_back(x);
  return o;
}
static int calls(const char *what) { return chip().n[what]; }
static void tick() { lockedDo(hubTick); }
static void ticks(int seconds) { for (int i = 0; i < seconds; i++) { host::advanceMs(1000); tick(); } }
static const char *const NET = "0e080000000000010000000300000f35060004001fffe00208dead00beef00cafe0708fddead00beef00000510f366cec7a446bab978d90d27abe38f23";
static void saveNet() { std::vector<uint8_t> b = bytesOf(NET); host::putFlashBlob("blinds", "hubds", b.data(), b.size()); }

static void testKeysEmptyFlash() {
  std::vector<uint8_t> rnd;
  for (int i = 0; i < 20; i++) rnd.push_back((uint8_t)(0x40 + i));
  host::wipeFlash();
  start(ESP_RST_POWERON, rnd);
  bool none = true;
  for (auto &k : keys) none = none && !k.used;
  CHECK(none && !owned() && asksWaiting() == 0, "empty flash: no keys, no owner");
  CHECK(!memcmp(bootId, rnd.data(), 4), "empty flash: the boot id comes from the random source");
  CHECK(!memcmp(cloudTopic, rnd.data() + 4, 16), "empty flash: a new 16-byte topic");
  CHECK(host::flashBlob("blinds", "topic") == std::vector<uint8_t>(rnd.begin() + 4, rnd.end()), "the topic is saved");
  CHECK(hubSlot() < 0 && !hubKeySet, "empty flash: no hub key");
}

static void testKeysKept() {
  secStart();
  SimPhone p;
  CHECK(pairFirst(p) && send(p, "/api/keys").st == 200, "a first phone is paired and has sent a command");
  uint8_t topic[16], boot[4];
  memcpy(topic, cloudTopic, 16);
  memcpy(boot, bootId, 4);
  motionRestart();
  int s = slotOf(p);
  CHECK(s >= 0 && keys[s].used == 1 && keys[s].role == 1 && !memcmp(keys[s].key, p.key, 32), "a restart: the keys are kept");
  CHECK(!memcmp(cloudTopic, topic, 16), "a restart: the same topic");
  CHECK(memcmp(bootId, boot, 4) != 0, "a restart: a new boot id");
  bool zero = true;
  for (uint64_t c : lastCtr) zero = zero && c == 0;
  CHECK(zero, "a restart: every counter at 0");
  CHECK(send(p, "/api/keys").st == 200, "the phone's next command, for the new boot id: 200");

  ClientKey other[MAX_KEYS] = {};
  other[0].used = 1; other[0].role = 1;
  host::wipeFlash();
  host::putFlashBlob("blinds", "keys", other, sizeof other - 1);
  motionRestart();
  CHECK(!owned() && !keys[0].used, "a keys blob of another size in flash: no keys");
}

static void testJsonStr() {
  CHECK(jsonStr("{\"a\":\"x\",\"name\":\"Bo\"}", "name") == "Bo", "jsonStr: the value for a key");
  CHECK(jsonStr("{\"name\" : \"say \\\"hi\\\" a\\\\b\"}", "name") == "say \"hi\" a\\b", "jsonStr: \\\" and \\\\ undone");
  CHECK(jsonStr("{\"a\":\"x\"}", "name") == "", "jsonStr: a missing key");
  CHECK(jsonStr("{\"name\"", "name") == "", "jsonStr: a missing colon");
  CHECK(jsonStr("{\"name\":12}", "name") == "", "jsonStr: a missing quote");
  CHECK(jsonStr("{\"name\":\"open", "name") == "", "jsonStr: an unclosed string");
}

static void testFirstPairing() {
  secStart();
  SimPhone p;
  std::string out;
  uint32_t seq = logSeq;
  CHECK(pair(p.body(), out) == 200 && num(out, "owner") == 1 && num(out, "wait") == 0, "a first phone in the first 15 minutes: 200, an owner");
  CHECK(p.finish(out) && jsonStr(out, "check") == p.check, "the phone works out the same key and check");
  int s = slotOf(p);
  CHECK(s >= 0 && keys[s].used == 1 && keys[s].role == 1 && !memcmp(keys[s].key, p.key, 32), "its key is kept, as an owner");
  CHECK(!strcmp(keys[s].name, "Ann's iPhone"), "the name as typed");
  CHECK(jsonStr(out, "topic") == hexOf(cloudTopic, 16), "the answer carries the topic");
  CHECK(keysInFlash(), "the key is in flash");
  CHECK(has(logFrom(seq), "Ann's iPhone paired (owner)"), "the log line");
  CHECK(owned(), "owned() once the first phone is in");
  CHECK(send(p, "/api/keys").st == 200, "its first command: 200");

  secStart();
  SimPhone q;
  CHECK(pair(q.body(nullptr), out) == 200 && q.finish(out) && !strcmp(keys[slotOf(q)].name, "iPhone"), "no name: iPhone");

  secStart();
  CHECK(pair("{\"pub\":\"AAAA\"}", out) == 400 && errOf(out) == "bad key", "a pub that is not 65 bytes: 400 bad key");
  std::string v = readFile(wireDir + "/link.json");
  std::string cpub = "{\"pub\":\"" + b64Of(bytesOf(linkJsonStr(v, "cpub"))) + "\"}";
  CHECK(pair(cpub, out) == 400 && errOf(out) == "key exchange failed", "link.json's cpub (not on the curve): 400 key exchange failed");
  CHECK(!owned(), "and nothing kept");

  secStart();
  host::advanceMs(FIRST_PAIR_MS);
  CHECK(pair(p.body(), out) == 403 && errOf(out).rfind("setup is closed", 0) == 0, "a first phone after 15 minutes: 403 setup is closed");
  secStart();
  CHECK(pairFirst(p), "a first phone");
  CHECK(pair(q.body(), out) == 403 && errOf(out) == "this controller has an owner. Ask to join from the app.",
        "a second first-pairing on an owned controller: 403, ask to join");
}

static void testJoinRequests() {
  secStart();
  SimPhone o, a, b, c, d;
  std::string out;
  CHECK(pair(a.body("Kid"), out, true) == 403 && errOf(out) == "this controller has no owner yet", "a Join request with no owner: 403");
  CHECK(pairFirst(o), "an owner pairs");
  host::advanceMs(10001);
  uint32_t seq = logSeq;
  CHECK(pair(a.body("Kid"), out, true) == 200 && num(out, "wait") == 1 && num(out, "owner") == 0 && a.finish(out), "a Join request: 200, waiting");
  int s = slotOf(a);
  CHECK(s >= 0 && keys[s].used == 2 && keys[s].role == 0 && asksWaiting() == 1, "its key is kept as waiting");
  CHECK(has(logFrom(seq), "Kid asked to join"), "the log line");
  host::advanceMs(5000);
  CHECK(pair(b.body("Bea"), out, true) == 429 && errOf(out) == "try again in a few seconds", "a second request inside 10 s: 429");
  host::advanceMs(5001);
  CHECK(pair(b.body("Bea"), out, true) == 200 && b.finish(out), "after 10 s: 200");
  host::advanceMs(10001);
  CHECK(pair(c.body("Cy"), out, true) == 429 && errOf(out) == "two requests are waiting already. Try again later.",
        "a third while two wait: 429");
  host::advanceMs(600000);
  seq = logSeq;
  CHECK(pair(c.body("Cy"), out, true) == 200 && c.finish(out), "once one has waited over 10 minutes: 200");
  CHECK(slotOf(a) < 0 && slotOf(b) >= 0 && slotOf(c) >= 0 && asksWaiting() == 2, "the oldest request is replaced");
  CHECK(has(logFrom(seq), "Kid's request to join was replaced by a newer one"), "the log line");

  secStart();
  CHECK(pairFirst(o), "an owner pairs");
  for (int i = 1; i < MAX_KEYS; i++) lockedPut(i, 1, 0, (uint8_t)(0x10 * i), "Guest");
  host::advanceMs(10001);
  CHECK(pair(d.body(), out, true) == 403 && errOf(out) == "no room for another phone", "all eight places taken: 403");
}

static void testPairedMeanwhile() {
  secStart();
  SimPhone a, b;
  std::string out, other;
  int otherSt = 0;
  host::duringTake(mx, [&] { otherSt = atoi(pairDo(b.body("Bea"), other)); }, 1);   // between the lock's two takes
  CHECK(pair(a.body(), out) == 409 && errOf(out) == "another phone paired at the same moment. Try again.",
        "another phone pairs during the key exchange: 409");
  CHECK(otherSt == 200 && b.finish(other) && slotOf(b) >= 0 && slotOf(a) < 0, "the other phone is the owner");
}

static void testLinkVector() {
  std::string v = readFile(wireDir + "/link.json");
  CHECK(!v.empty(), "link.json reads");
  auto s = [&](const char *k) { return linkJsonStr(v, k); };
  ClientKey k[MAX_KEYS] = {};
  k[0].used = 1; k[0].role = 1;
  unhex(s("cid"), k[0].id, 8);
  unhex(s("key"), k[0].key, 32);
  strlcpy(k[0].name, "Vector", sizeof k[0].name);
  host::wipeFlash();
  host::putFlashBlob("blinds", "keys", k, sizeof k);
  host::putFlashBlob("blinds", "topic", std::vector<uint8_t>(16, 9).data(), 16);
  unplugAll();
  motionRestart(bytesOf(s("boot")));                // the boot id is the start's first random bytes: the vector's
  CHECK(hexOf(bootId, 4) == s("boot"), "the boot id is the vector's");
  blind(0, 290);                                    // at open: the vector's command moves it
  host::queueRandom(bytesOf(s("replyRnd")));
  std::string resp;
  CHECK(s("cmd") == "/api/home?b=0&lift=5000" && atoi(secDo(strOf(s("frame")), resp, &req)) == 200, "the vector's frame: 200");
  CHECK(movingPort(0) && near(bs[0].target, tiltOfHomeLift(5000, cfg.closeUp), 0.01) && !movingPort(1),
        "it opens to the vector's command: blind 1 to the tilt for 50 % closed");
  CHECK(hexOf((const uint8_t *)resp.data(), (int)resp.size()) == s("reply"), "the answer is the vector's reply, byte for byte");
  CHECK(host::randomQueued() == 0 && locksFree(), "the reply took the vector's random bytes; the locks are free");
  endsBy(60000);
}

static void testSealedRefused() {
  secStart();
  SimPhone o, w, stranger;
  CHECK(pairFirst(o), "an owner pairs");
  std::string resp;
  CHECK(atoi(secDo(std::string(36, 'x'), resp, &req)) == 400 && errOf(resp) == "short", "under 37 bytes: 400 short");
  memset(stranger.cid, 0x77, 8);
  memset(stranger.key, 0x55, 32);
  Answer a = send(stranger, "/api/s");
  CHECK(a.st == 401 && errOf(a.out) == "not paired", "an unknown phone: 401 not paired");
  uint8_t other[4];
  memcpy(other, bootId, 4);
  other[0] ^= 1;
  a = sendFrame(o, o.seal("/api/s", other));
  CHECK(a.st == 409 && errOf(a.out) == "stale" && jsonStr(a.out, "boot") == hexOf(bootId, 4), "another boot id: 409 stale with this start's boot");
  std::string frame = o.seal("/api/s", bootId);
  CHECK(sendFrame(o, frame).st == 200 && sendFrame(o, frame).st == 409, "the same frame twice: 200, then 409");
  o.ctr -= 5;
  CHECK(send(o, "/api/s").st == 409, "a lower counter: 409");
  o.ctr += 10;
  frame = o.seal("/api/s", bootId);
  std::string bent = frame;
  bent[25] ^= 1;
  a = sendFrame(o, bent);
  CHECK(a.st == 401 && errOf(a.out) == "bad key", "one byte changed: 401 bad key");
  CHECK(sendFrame(o, frame).st == 200, "the counter did not move: the true frame still opens");

  CHECK(askJoin(w, "Kid"), "a phone asks to join");
  int before = pokes;
  a = send(w, "/api/s");
  CHECK(a.st == 403 && errOf(a.out) == "waiting" && pokes == before, "a waiting phone sends a command: 403 waiting, no handler run");
  uint32_t seq = logSeq;
  a = send(w, "/api/leave");
  CHECK(a.st == 401 && errOf(a.out) == "not paired" && slotOf(w) < 0, "it sends /api/leave: 401, its place free");
  CHECK(has(logFrom(seq), "Kid took the request back") && keysInFlash(), "the log line, and flash");
}

// Nothing a handler does: no lock taken (Lock pokes the blinds task), no call on the hub link's chip, no home window opened.
struct Quiet { int pokes, chipCalls, homeOpens; uint32_t lastWeb; bool restart; };
static Quiet quiet() { return {pokes, chip().calls, homeOpens, lastWeb, restartSoon}; }
static bool same(const Quiet &a) { Quiet b = quiet(); return a.pokes == b.pokes && a.chipCalls == b.chipCalls && a.homeOpens == b.homeOpens && a.lastWeb == b.lastWeb && a.restart == b.restart; }
static void testWhoMayDoWhat() {
  secStart();
  SimPhone o, g, o2;
  CHECK(pairFirst(o) && addGuest(o, g, "Bea"), "an owner and a Guest");
  bool allRefused = true;
  int owners = 0;
  for (int i = 0; i < routeCount; i++) {
    if (routes[i].who != OWNER && routes[i].who != KEEPER) continue;   // KEEPER: a plain Guest is not the hub's key
    owners++;
    Quiet q = quiet();
    Answer a = send(g, std::string(routes[i].uri) + "?cid=" + o.cidHex());
    if (a.st != 200 || a.out != refused("only the owner can do that") || !same(q)) {
      allRefused = false;
      printf("  %s from a Guest: %d %s\n", routes[i].uri, a.st, a.out.c_str());
    }
  }
  CHECK(owners >= 25 && allRefused, "a Guest sends each OWNER and KEEPER route: a sealed \"only the owner can do that\", the handler never run");
  Answer a = send(o, "/api/reboot");
  CHECK(a.out == OK && restartSoon, "an Owner sends one: the handler runs");
  restartSoon = false;
  a = send(g, "/api/keyname?cid=" + g.cidHex() + "&name=Bee");
  CHECK(a.out == OK && !strcmp(keys[slotOf(g)].name, "Bee"), "a Guest renames itself: allowed");
  CHECK(send(g, "/api/keyname?cid=" + o.cidHex() + "&name=X").out == refused("only the owner can do that"), "with another phone's cid: refused");
  CHECK(send(g, "/api/keyname?name=X").out == refused("only the owner can do that"), "with no cid: refused");
  CHECK(send(g, "/api/keyname?cid=" + o.cidHex() + "&cid=" + g.cidHex() + "&name=X").out == refused("only the owner can do that"),
        "with two cids: refused");
  CHECK(!strcmp(keys[slotOf(o)].name, "Ann's iPhone"), "and the owner's name is unchanged");
  CHECK(send(o, "/api/nope").out == refused("unknown command"), "an unknown path: a sealed \"unknown command\"");

  // The phone is removed while its command waits for secMx (a command that ran just before it).
  int after = 0;
  std::string removed;
  host::duringTake(secMx, [&] { removed = send(o, "/api/revoke?cid=" + g.cidHex()).out; after = pokes; });
  a = send(g, "/api/s");
  CHECK(jsonStr(removed, "proof").size() == 32, "the owner removes the Guest meanwhile");
  CHECK(a.st == 200 && a.out == refused("not paired") && pokes == after, "removed while waiting for secMx: a sealed \"not paired\", no handler run");

  // An Owner made a Guest while its OWNER command waits for secMx.
  CHECK(askJoin(o2, "Cy") && approve(o, o2, true), "a second owner");
  std::string demoted;
  host::duringTake(secMx, [&] { demoted = send(o, "/api/makeowner?cid=" + o2.cidHex() + "&on=0").out; });
  a = send(o2, "/api/reboot");
  CHECK(demoted == OK && keys[slotOf(o2)].role == 0, "the first owner makes it a Guest meanwhile");
  CHECK(a.out == refused("only the owner can do that") && !restartSoon, "made a Guest while waiting for secMx: refused, no handler run");
  restartSoon = false;
}

static void testStaleAfterLetIn() {
  secStart();
  SimPhone o, w;
  CHECK(pairFirst(o) && askJoin(w, "Kid"), "an owner, and a phone that asks to join");
  std::string frame = w.seal("/api/s", bootId);
  CHECK(sendFrame(w, frame).st == 403, "a frame it sends while waiting: 403 waiting");
  CHECK(approve(o, w), "the owner lets it in");
  Answer a = sendFrame(w, frame);
  CHECK(a.st == 409 && errOf(a.out) == "stale", "the frame it sent while waiting, sent again after approval: 409 stale");
  CHECK(send(w, "/api/s").st == 200, "its next frame: 200");
}

static void testHubProofs() {
  secStart();
  SimPhone o;
  CHECK(pairFirst(o), "an owner pairs");
  CHECK(hubMac("x") == "" && !hubMacOk("x", "") && !hubMacOk("x", std::string(32, '0')), "no hub key: no proof, none checks");
  std::string v = readFile(wireDir + "/link.json");
  auto s = [&](const char *k) { return linkJsonStr(v, k); };
  std::vector<uint8_t> vboot = bytesOf(s("boot"));
  ClientKey k[MAX_KEYS] = {};
  k[0] = keys[slotOf(o)];
  k[1].used = 1; k[1].role = 0;
  memset(k[1].id, 0xa5, 8);
  unhex(s("hubKey"), k[1].key, 32);
  strlcpy(k[1].name, "Tilt Hub", sizeof k[1].name);
  host::putFlashBlob("blinds", "keys", k, sizeof k);
  host::putFlashBlob("blinds", "hubkey", k[1].id, 8);
  motionRestart();
  CHECK(hubSlot() == 1, "link.json's hubKey paired and marked as the hub's");
  CHECK(hubMac(proofText(Proof::CtlPush, vboot.data(), s("pushJson") + s("pushN"))) == s("proofPush"), "the push's proof is the vector's");
  std::string tm = proofText(Proof::HubTime, vboot.data(), s("timeMsg")), good = s("proofTime");
  CHECK(hubMacOk(tm, good), "the time's proof checks");
  std::string bent = good;
  bent[5] = bent[5] == 'a' ? 'b' : 'a';
  CHECK(!hubMacOk(tm, bent) && !hubMacOk(tm, good.substr(0, 31)) && !hubMacOk(tm, ""), "one character changed, one short, empty: no");
  SimPhone hub;
  memcpy(hub.cid, k[1].id, 8);
  memcpy(hub.key, k[1].key, 32);
  bool fromHub = false;
  CHECK(sendFrame(hub, hub.seal("/api/s", bootId), &fromHub).st == 200 && fromHub, "a command sealed with the hub's key: from the hub");
  CHECK(sendFrame(o, o.seal("/api/s", bootId), &fromHub).st == 200 && !fromHub, "with another phone's: not");
  CHECK(send(o, "/api/revoke?cid=" + hub.cidHex()).out.find("\"ok\":1") != std::string::npos, "the owner removes the hub's phone");
  CHECK(hubMac(tm) == "" && !hubMacOk(tm, good), "then the proofs stop");
  motionRestart();
  CHECK(hubKeySet && hubSlot() == -1, "the key marked in flash but its phone gone, after a restart: hubSlot() -1");
}

// ---- the handlers' helpers (api.h)
static void testApiHelpers() {
  secStart();
  secQuery = "a=1%202&n=42&b=";
  CHECK(arg(&req, "a") == "1 2" && arg(&req, "b") == "" && argi(&req, "n") == 42 && argi(&req, "x") == 0, "arg, argi inside a command");
  secQuery = nullptr;
  CHECK(arg(&req, "a") == "" && argi(&req, "n") == 0, "outside one: \"\"");
  CHECK(sendJson(&req, "{}") == ESP_FAIL && ok(&req) == ESP_FAIL, "outside one: nobody to answer, ESP_FAIL");
  std::string out;
  secOut = &out;
  CHECK(ok(&req) == ESP_OK && out == OK, "ok: {\"ok\":1}");
  fail(&req, "say \"no\"");
  CHECK(out == "{\"ok\":0,\"err\":\"say \\\"no\\\"\"}", "fail: the reason, quotes escaped");
  done(&req, nullptr);
  CHECK(out == OK, "done with no reason: ok");
  done(&req, "no");
  CHECK(out == refused("no"), "done with a reason: fail");
  secOut = nullptr;

  host::restart();
  lockBegin();
  int before = pokes;
  bool inside = false;
  { Lock l; inside = host::held(mx); }
  CHECK(inside && lastWeb == 1, "Lock: the controller lock held inside, lastWeb 1 when the clock reads 0");
  CHECK(!host::held(mx) && pokes == before + 1, "and the blinds task poked once on the way out");
  host::advanceMs(5000);
  { Lock l; }
  CHECK(lastWeb == 5000, "Lock: lastWeb is the time");
  before = pokes;
  { QuietLock l; inside = host::held(mx); }
  CHECK(inside && lastWeb == 5000 && pokes == before && !host::held(mx), "QuietLock: held inside, neither lastWeb nor a poke");
}

// ---- people (people.h)
// The keys the answer's objects carry, in order (a value's text left out): {"keys":[{"cid","name",...}]} for its first row.
static std::string shapeOf(const std::string &j) {
  std::string out;
  size_t a = j.find('{', 1), b = j.find('}', a);
  for (size_t i = a; i != std::string::npos && i < b;) {
    size_t q = j.find('"', i);
    if (q == std::string::npos || q > b) break;
    std::string k;
    size_t e = q + 1;
    for (; e < j.size() && j[e] != '"'; e++) { if (j[e] == '\\') e++; k += j[e]; }
    if (e + 1 < j.size() && j[e + 1] == ':') out += k + ",";
    i = e + 1;
  }
  return out;
}
static void testPeopleList() {
  secStart();
  SimPhone o, g, w;
  CHECK(pairFirst(o) && addGuest(o, g, "Bea") && askJoin(w, "Kid"), "an owner, a Guest, a waiting phone");
  Answer a = send(o, "/api/keys");
  CHECK(has(a.out, ("{\"cid\":\"" + o.cidHex() + "\",\"name\":\"Ann's iPhone\",\"owner\":1,\"me\":1,\"wait\":0,\"code\":\"\"}").c_str()),
        "/api/keys as an Owner: the owner's row, me on the caller");
  CHECK(has(a.out, ("{\"cid\":\"" + g.cidHex() + "\",\"name\":\"Bea\",\"owner\":0,\"me\":0,\"wait\":0,\"code\":\"\"}").c_str()), "the Guest's row");
  CHECK(has(a.out, ("{\"cid\":\"" + w.cidHex() + "\",\"name\":\"Kid\",\"owner\":0,\"me\":0,\"wait\":1,\"code\":\"" + w.code() + "\"}").c_str()),
        "the waiting phone's row, with the code that phone works out");
  CHECK(a.out.rfind("{\"keys\":[", 0) == 0 && shapeOf(a.out) == shapeOf(readFile(wireDir + "/keys.json")) && !shapeOf(a.out).empty(),
        "the answer has the shape of wire/keys.json");
  a = send(g, "/api/keys");
  CHECK(has(a.out, "\"name\":\"Kid\",\"owner\":0,\"me\":0,\"wait\":1,\"code\":\"\"}") && has(a.out, "\"name\":\"Bea\",\"owner\":0,\"me\":1"),
        "as a Guest: the code \"\", me on the Guest");
}

static void testRevoke() {
  secStart();
  SimPhone o, g, g2;
  CHECK(pairFirst(o) && addGuest(o, g, "Bea") && addGuest(o, g2, "Cy"), "an owner and two Guests");
  uint32_t seq = logSeq;
  Answer a = send(o, "/api/revoke?cid=" + g.cidHex());
  uint8_t h[32];
  hmac256(g.key, 32, (const uint8_t *)"removed", 7, h);
  CHECK(num(a.out, "ok") == 1 && jsonStr(a.out, "proof") == hexOf(h, 16), "a Guest removed: ok, with a proof made with its own key");
  CHECK(slotOf(g) < 0 && send(g, "/api/s").st == 401, "its next command: 401");
  CHECK(has(logFrom(seq), "Bea removed") && keysInFlash(), "the log line, and flash");
  CHECK(send(o, "/api/revoke?cid=" + o.cidHex()).out == refused("you cannot remove yourself"), "the caller's own id: refused");
  CHECK(send(o, "/api/revoke?cid=0011223344556677").out == refused("no such phone"), "an unknown id: no such phone");
  CHECK(send(o, "/api/revoke?cid=xyz").out == refused("bad id"), "not hex: bad id");

  // The only Owner, with no caller (the rule as a second guard: an Owner cannot name itself through a command).
  std::string out, q = "cid=" + o.cidHex();
  secClient = -1; secQuery = q.c_str(); secOut = &out;
  hRevoke(&req);
  secQuery = nullptr; secOut = nullptr;
  CHECK(out == refused("that is the only owner") && slotOf(o) >= 0, "the only owner, no caller: refused, the key kept");

  a = send(o, "/api/revoke?cid=all");
  CHECK(num(a.out, "ok") == 1 && !owned() && slotOf(g2) < 0 && keysInFlash(), "cid=all: no keys left, owned() false");
}

static void testKeyName() {
  secStart();
  SimPhone o, g;
  CHECK(pairFirst(o) && addGuest(o, g, "Bea"), "an owner and a Guest");
  CHECK(send(o, "/api/keyname?cid=" + g.cidHex() + "&name=Den%20iPad").out == OK && !strcmp(keys[slotOf(g)].name, "Den iPad") && keysInFlash(),
        "/api/keyname: the new name saved");
  CHECK(send(o, "/api/keyname?cid=" + g.cidHex() + "&name=").out == refused("a name is needed"), "an empty name: refused");
  CHECK(send(o, "/api/keyname?cid=0011223344556677&name=X").out == refused("no such phone"), "an unknown id: no such phone");
  CHECK(send(o, "/api/keyname?cid=12&name=X").out == refused("bad id"), "a bad id");
}

static void testApprove() {
  secStart();
  SimPhone o, a, b, c;
  CHECK(pairFirst(o) && askJoin(a, "Bea") && askJoin(b, "Cy"), "an owner and two waiting phones");
  uint32_t seq = logSeq;
  CHECK(approve(o, a), "ok=1");
  CHECK(keys[slotOf(a)].used == 1 && keys[slotOf(a)].role == 0 && keysInFlash(), "a Guest");
  CHECK(has(logFrom(seq), "Bea approved (guest)"), "the log line says guest");
  CHECK(approve(o, b, true) && keys[slotOf(b)].role == 1 && has(logFrom(seq), "Cy approved (owner)"), "ok=1&owner=1: an Owner");
  CHECK(askJoin(c, "Kid"), "another asks");
  CHECK(send(o, "/api/approve?cid=" + c.cidHex() + "&ok=0").out == OK && slotOf(c) < 0 && keysInFlash(), "ok=0: gone");
  CHECK(has(logFrom(seq), "Kid turned down") && send(c, "/api/s").st == 401, "the log line, and its next command is 401");
  CHECK(send(o, "/api/approve?cid=" + a.cidHex() + "&ok=1").out == refused("no such request"), "a phone already in: no such request");
  CHECK(send(o, "/api/approve?cid=0011223344556677&ok=1").out == refused("no such request"), "an unknown id: no such request");
  CHECK(send(o, "/api/approve?cid=zz&ok=1").out == refused("bad id"), "a bad id");
}

static void testMakeOwner() {
  secStart();
  SimPhone o, g, w;
  CHECK(pairFirst(o) && addGuest(o, g, "Bea") && askJoin(w, "Kid"), "an owner, a Guest, a waiting phone");
  uint32_t seq = logSeq;
  CHECK(send(o, "/api/makeowner?cid=" + g.cidHex()).out == OK && keys[slotOf(g)].role == 1 && keysInFlash(), "a Guest becomes an Owner");
  CHECK(send(g, "/api/reboot").out == OK && restartSoon, "and may then send an OWNER route");
  restartSoon = false;
  CHECK(has(logFrom(seq), "Bea is now an owner"), "the log line");
  CHECK(send(o, "/api/makeowner?cid=" + g.cidHex() + "&on=0").out == OK && keys[slotOf(g)].role == 0 && keysInFlash(), "on=0: a Guest again");
  CHECK(has(logFrom(seq), "Bea is now a guest"), "the log line");
  CHECK(send(o, "/api/makeowner?cid=" + o.cidHex() + "&on=0").out == refused("you cannot change yourself"), "on=0 on the caller: refused");
  CHECK(send(o, "/api/makeowner?cid=" + w.cidHex()).out == refused("no such phone"), "a waiting phone: no such phone");
  CHECK(send(o, "/api/makeowner?cid=0011223344556677").out == refused("no such phone"), "an unknown id: no such phone");
  CHECK(send(o, "/api/makeowner?cid=q").out == refused("bad id"), "a bad id");
}

// ---- Recovery (people.h): blind 2 (port 1) is the only one set up, at open (290 degrees: up 200, open 290, down 20)
static void recoverTicks(int s = 3) { for (int i = 0; i < s; i++) { run(1000); lockedDo(recoverTick); } }
static void recoverSetUp(SimPhone &o) {
  secStart();
  blind(1, 290);
  CHECK(pairFirst(o), "an owner pairs (and later loses the phone)");
  host::advanceMs(10001);
}
static void testRecoverRefused() {
  secStart();
  SimPhone o, r;
  std::string out;
  CHECK(recoverStart(r.body("Lost"), out) == 409 && errOf(out) == "no blind is set up, so there is nothing to turn", "no blind with Marks: 409");
  blind(1, 290);
  CHECK(recoverStart(r.body("Lost"), out) == 403 && errOf(out) == "this controller has no owner yet", "no keys at all: 403");
}
static void testRecoverWhole() {
  SimPhone o, r, x;
  recoverSetUp(o);
  lockedDo([] { ramp[2].on = true; });              // a gentle move running
  std::string out;
  uint32_t seq = logSeq;
  CHECK(recoverStart(r.body("Lost"), out) == 200 && num(out, "recover") == 1 && num(out, "blind") == 1 && jsonStr(out, "blindName") == "Blind 2",
        "a start: 200, the first movable blind and its name");
  CHECK(num(out, "wait") == 1 && r.finish(out) && keys[slotOf(r)].used == 2, "a waiting key");
  CHECK(!rampAny() && has(logFrom(seq), "recovery started: turn blind 2"), "the gentle move ended; the log line");
  CHECK(recoverStateJson() == "{\"on\":1,\"step\":0,\"left\":120}", "the state: on, step 0, 120 s left");
  std::string frame = r.seal("/api/s", bootId);
  CHECK(sendFrame(r, frame).st == 403, "a frame it sends meanwhile: 403 waiting");
  host::advanceMs(10001);
  CHECK(recoverStart(x.body("X"), out) == 429, "a second start meanwhile: 429");

  lockedDo([] { bs[1].tilt = NAN; recoverTick(); });
  CHECK(recover.slot == slotOf(r) && recover.step == 0, "a blind with no reading: the attempt waits");
  host::turnByHand(1, 90);                         // closed down first: the wrong order
  recoverTicks();
  CHECK(recover.step == 0, "closed down first: no step");
  host::turnByHand(1, -180);                       // closed up
  recoverTicks();
  CHECK(recover.step == 1 && num(recoverStateJson(), "step") == 1, "closed up: step 1");
  host::turnByHand(1, 180);                        // closed down
  recoverTicks();
  CHECK(recover.step == 2, "closed down: step 2");
  seq = logSeq;
  host::turnByHand(1, -90);                        // open
  recoverTicks();
  int s = slotOf(r);
  CHECK(s >= 0 && keys[s].used == 1 && keys[s].role == 1 && keysInFlash(), "open: the phone is an Owner");
  CHECK(has(logFrom(seq), "Lost recovered access by turning blind 2"), "the log line");
  CHECK(num(recoverStateJson(), "on") == 0, "the state: on 0");
  Answer a = sendFrame(r, frame);
  CHECK(a.st == 409 && errOf(a.out) == "stale", "the frame it sent while waiting, sent again after the Recovery: 409 stale");
  CHECK(send(r, "/api/reboot").out == OK && restartSoon, "its next command is taken as an Owner's");
  restartSoon = false;
}
static void testRecoverEnds() {
  SimPhone o, r, r2, r3;
  std::string out;
  recoverSetUp(o);
  CHECK(recoverStart(r.body("Lost"), out) == 200 && r.finish(out), "a Recovery starts");
  host::advanceMs(120001);
  uint32_t seq = logSeq;
  lockedDo(recoverTick);
  CHECK(slotOf(r) < 0 && has(logFrom(seq), "recovery timed out") && recover.slot < 0 && keysInFlash(), "two minutes pass: the key gone, timed out");

  host::advanceMs(10001);
  CHECK(recoverStart(r2.body("Lost"), out) == 200 && r2.finish(out), "a Recovery starts again");
  CHECK(send(o, "/api/go?b=1&t=50").out == OK, "a move from another phone");
  seq = logSeq;
  lockedDo(recoverTick);
  CHECK(slotOf(r2) < 0 && recover.slot < 0 && has(logFrom(seq), "recovery stopped: a motor ran") && keysInFlash(), "a motor runs: the key gone");
  endsBy(60000);

  host::advanceMs(10001);
  CHECK(recoverStart(r3.body("Lost"), out) == 200 && r3.finish(out), "a Recovery starts again");
  CHECK(send(o, "/api/approve?cid=" + r3.cidHex() + "&ok=0").out == OK, "an Owner turns the request down meanwhile");
  seq = logSeq;
  lockedDo(recoverTick);
  CHECK(recover.slot < 0 && slotOf(o) >= 0 && keys[slotOf(o)].role == 1 && logSeq == seq, "the attempt is over, nothing else removed");
}
// The request turned down, and another phone's Join request put in the same key place before the next tick: that
// phone is not the one recovering (#355).
static void testRecoverPlaceTaken() {
  SimPhone o, r, w;
  std::string out;
  recoverSetUp(o);
  CHECK(recoverStart(r.body("Lost"), out) == 200 && r.finish(out), "a Recovery starts");
  int place = slotOf(r);
  CHECK(send(o, "/api/approve?cid=" + r.cidHex() + "&ok=0").out == OK, "an Owner turns the request down");
  CHECK(askJoin(w, "Kid") && slotOf(w) == place && keys[place].used == 2, "another phone asks to join: the same key place");
  uint32_t seq = logSeq;
  lockedDo(recoverTick);
  CHECK(recover.slot < 0 && logSeq == seq, "the recovery ends, nothing logged");
  host::turnByHand(1, -90);                        // closed up
  recoverTicks();
  host::turnByHand(1, 180);                        // closed down
  recoverTicks();
  host::turnByHand(1, -90);                        // open
  recoverTicks();
  CHECK(slotOf(w) == place && keys[place].used == 2 && keys[place].role == 0, "turning the blind through the three steps: the other phone is still only waiting");
}
static void testRecoverFull() {
  SimPhone o, r;
  recoverSetUp(o);
  host::advanceMs(60000);
  for (int i = 1; i < 6; i++) lockedPut(i, 1, 0, (uint8_t)(0x10 * i), "Guest");
  lockedPut(6, 2, 0, 0x60, "Newer");
  lockedPut(7, 2, 0, 0x70, "Older");
  askAt[6] = millis() - 5000;
  askAt[7] = millis() - 50000;
  std::string out;
  uint32_t seq = logSeq;
  CHECK(recoverStart(r.body("Lost"), out) == 200 && r.finish(out), "all places taken, two waiting: a Recovery starts");
  CHECK(slotOf(r) == 7 && recover.slot == 7 && keys[6].used == 2 && !strcmp(keys[6].name, "Newer"), "it takes the oldest waiting place");
  CHECK(has(logFrom(seq), "Older's request to join was replaced by a newer one"), "the log line");
}

// ---- firmware on trial and the release signature (update.h, fwkey.h)
static void testOnTrial() {
  host::Slots kept = host::slots();
  host::slots().state = host::SLOT_ON_TRIAL;
  host::slots().imageLen = 1234567;
  start();
  CHECK(otaPending && appSize == 1234567, "the running slot on trial: otaPending; appSize is the image length");
  host::slots().state = host::SLOT_KEPT;
  host::slots().imageLen = -1;
  start();
  CHECK(!otaPending && appSize == 0, "kept: not pending; the image length cannot be read: 0");
  host::slots().state = host::SLOT_UNREADABLE;
  start();
  CHECK(!otaPending, "the state cannot be read: not pending");
  host::slots() = kept;
}
static void testReleaseSignature() {
  std::string v = readFile(wireDir + "/fw_sig.json");
  std::vector<uint8_t> hash = bytesOf(linkJsonStr(v, "hash")), sig = bytesOf(linkJsonStr(v, "sig"));
  CHECK(hash.size() == 32 && sig.size() == 64 && linkJsonStr(v, "tag") == "fw-v2.3.0-dev31", "fw_sig.json reads");
  if (hash.size() != 32 || sig.size() != 64) return;
  CHECK(fwSignatureOk(hash.data(), sig.data()), "the release's hash and signature: ok");
  std::vector<uint8_t> h = hash, s = sig;
  h[7] ^= 0x10;
  CHECK(!fwSignatureOk(h.data(), sig.data()), "one bit changed in the hash: no");
  s[3] ^= 1;
  CHECK(!fwSignatureOk(hash.data(), s.data()), "one bit changed in r: no");
  s = sig;
  s[40] ^= 1;
  CHECK(!fwSignatureOk(hash.data(), s.data()), "one bit changed in s: no");
  std::vector<uint8_t> zero(64, 0);
  CHECK(!fwSignatureOk(hash.data(), zero.data()), "64 zero bytes: no");
}

// ---- the board as the chip has it: a clock that runs before it is set, a restart that does not return
static void testBoardClockBeforeSet() {
  host::restart();
  host::advanceMs(5000);
  CHECK(time(nullptr) == 5, "a wall clock never set: the seconds since the start, as on the chip");
}
static void testRebootDoesNotReturn() {
  secStart();
  SimPhone o;
  CHECK(pairFirst(o) && send(o, "/api/reboot").out == OK, "an Owner asks for a restart");
  int before = host::restarts();
  CHECK(webTickOnce() && host::restarts() == before + 1, "the next webTick: one restart, and the code after it never runs");
}

// ---- the commands (web.h, routes.h): a controller with blinds 1 to 3 at open (290 degrees: up 200, open 290, down
// 20), an Owner and a Guest
struct Room { SimPhone o, g; };
static void roomStart(Room &r) {
  secStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  CHECK(pairFirst(r.o) && addGuest(r.o, r.g, "Bea"), "an Owner and a Guest");
}
static std::string pct(const std::string &s) {       // every byte but letters and digits as %XX
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c)) o += (char)c;
    else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o;
}
// The top-level keys of a JSON object, in order ("a,b,"), and the raw text of one top-level value.
static void walkTop(const std::string &j, const std::function<void(const std::string &, size_t)> &fn) {
  int depth = 0;
  for (size_t i = 0; i < j.size(); i++) {
    char c = j[i];
    if (c == '"') {
      std::string k;
      size_t e = i + 1;
      for (; e < j.size() && j[e] != '"'; e++) { if (j[e] == '\\') e++; k += j[e]; }
      if (depth == 1 && e + 1 < j.size() && j[e + 1] == ':') fn(k, e + 2);
      i = e;
    } else if (c == '{' || c == '[') depth++;
    else if (c == '}' || c == ']') depth--;
  }
}
static std::string topKeys(const std::string &j) { std::string o; walkTop(j, [&](const std::string &k, size_t) { o += k + ","; }); return o; }
static std::string valueEnd(const std::string &j, size_t at) {   // the value that starts at `at`
  int depth = 0;
  size_t i = at;
  for (; i < j.size(); i++) {
    char c = j[i];
    if (c == '"') { for (i++; i < j.size() && j[i] != '"'; i++) if (j[i] == '\\') i++; continue; }
    if (c == '{' || c == '[') depth++;
    else if (c == '}' || c == ']') { if (!depth) break; depth--; }
    else if (c == ',' && !depth) break;
  }
  return j.substr(at, i - at);
}
static std::string rawOf(const std::string &j, const char *key) {
  std::string v = "?";
  bool found = false;
  walkTop(j, [&](const std::string &k, size_t at) { if (!found && k == key) { v = valueEnd(j, at); found = true; } });
  return v;
}
static std::vector<std::string> items(const std::string &arr) {   // the elements of a JSON array's raw text
  std::vector<std::string> o;
  for (size_t at = 1; at < arr.size() && arr[at] != ']'; at++) {
    std::string v = valueEnd(arr, at);
    o.push_back(v);
    at += v.size();
    if (at >= arr.size() || arr[at] != ',') break;
  }
  return o;
}
static time_t localAt(int y, int mo, int d, int h, int mi, int s) {   // in the time zone the controller runs on
  struct tm tm = {};
  tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d; tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s; tm.tm_isdst = -1;
  return mktime(&tm);
}
// Once a second for n seconds, as the blinds task: webTick with the lock held (motion: motionTick every millisecond
// between). True when a restart came.
static bool seconds(int n, bool motion = false) {
  for (int i = 0; i < n; i++) {
    if (motion) run(1000); else host::advanceMs(1000);
    if (webTickOnce()) return true;
  }
  return false;
}

static void testGuestCommands() {
  Room r;
  roomStart(r);
  const char *cmds[] = {"/api/s", "/api/cfg", "/api/go?b=0&t=30", "/api/stop", "/api/scenes", "/api/scene?gid=5&mask=1&t=0,0,0"};
  bool all = true;
  for (const char *c : cmds) {
    Answer a = send(r.g, c);
    if (a.st != 200 || a.out.find("\"err\"") != std::string::npos) { all = false; printf("  %s from a Guest: %s\n", c, a.out.c_str()); }
  }
  CHECK(all, "a Guest sends /api/s, /api/cfg, /api/go, /api/stop, /api/scenes and /api/scene: each works");
  endsBy(60000);
}

// ---- status and the developer page (hState, hDev, resetReason)
static void testStatus() {
  Room r;
  roomStart(r);
  host::setWallClock(1795370000);
  host::advanceMs(2000);
  homes = 2;
  SimPhone w;
  CHECK(askJoin(w, "Kid"), "a phone asks to join");
  Answer a = send(r.o, "/api/s");
  std::string s = a.out;
  CHECK(jsonStr(s, "v") == FW_VERSION && jsonStr(s, "name") == "Blinds", "/api/s: the firmware version and the name");
  CHECK(num(s, "me") == 1 && num(s, "t") == (int)time(nullptr) && num(s, "tok") == 1 && num(s, "up") == (int)(millis() / 1000),
        "/api/s as an Owner: me 1, the clock, clock set, seconds running");
  std::string b = rawOf(s, "batt");
  CHECK(rawOf(b, "v") == "3.90" && num(b, "pct") == battPercent(3.9f) && jsonStr(b, "st") == "battery" && num(b, "low") == 0 && num(b, "src") == SRC_BATTERY,
        "the battery: resting volts, Battery level, charge state, not under the Motor cut-off, Power source Battery");
  CHECK(num(s, "mv") == -1 && num(s, "gentle") == 0 && num(s, "asks") == 1 && num(s, "hkey") == 0 && num(s, "hk") == 2,
        "no move, no gentle move, one Join request waiting, no hub key, in two Matter homes");
  CHECK(jsonStr(s, "topic") == hexOf(cloudTopic, 16) && num(s, "closeUp") == 1 && num(s, "sync") == 0 && num(s, "par") == 1, "the topic, and the modes");
  tiltTo(1, -50);
  lockedDo([] { ramp[2] = {true, 0, 50, millis(), 60000, 0}; });
  lockedDo([] { vbatRest = 3.30f; vin = 4.3f; powered = true; });
  host::setWallClock(localAt(2026, 11, 23, 2, 0, 0));
  lockedDo([] { sx.lat = 41.88f; sx.lon = -87.63f; });
  s = send(r.g, "/api/s").out;
  b = rawOf(s, "batt");
  CHECK(num(s, "me") == 0 && jsonStr(s, "topic") == hexOf(cloudTopic, 16), "as a Guest: me 0, the topic too");
  CHECK(num(b, "low") == 1 && rawOf(b, "vin") == "4.30" && jsonStr(b, "st") == "charging" && num(b, "src") == SRC_USB,
        "under the Motor cut-off: low 1; input power at night: charging, Power source USB");
  CHECK(num(s, "mv") == 1 && num(s, "gentle") == 1, "blind 2 moving, a gentle move running");
  std::vector<std::string> blinds = items(rawOf(s, "b"));
  std::vector<std::string> fixture = items(readFile(wireDir + "/state_blinds.json"));
  CHECK(blinds.size() == 3 && fixture.size() == 5 && topKeys(blinds[0]) == topKeys(fixture[1]) && rawOf(blinds[0], "an") == "1",
        "the b list: an analog blind has the keys of state_blinds.json's analog blind, in order, an 1");
  CHECK(num(blinds[1], "mov") == 1 && rawOf(blinds[1], "tgt") == "-50" && jsonStr(blinds[0], "name") == "Blind 1", "blind 2 moving to -50");
  lockedDo([] { vbatRest = vbat = 3.9f; powered = false; });
  lockedDo(moveStop);
  endsBy(60000);
  cfgSave();
  motionRestart();
  blind(0, 100, true);
  s = send(r.o, "/api/s").out;
  blinds = items(rawOf(s, "b"));
  CHECK(topKeys(blinds[0]) == topKeys(fixture[0]) && rawOf(blinds[0], "an") == "?", "a PWM blind: the keys of state_blinds.json's first blind, no an");
}

static void testDevPage() {
  Room r;
  roomStart(r);
  const uint8_t mac[6] = {0x60, 0x55, 0xF9, 0x01, 0x02, 0x03};
  host::setMac(mac);
  host::board().chipRev = 2;
  host::board().heapFree = 123456;
  host::board().heapMin = 99999;
  host::board().celsius = 31.3f;
  chip().th = {2, 15, -61, 0x2c01};
  lockedDo([] { stats.otaOk = 4; stats.brownouts = 2; cfg.b[2].down = NAN; });
  Answer a = send(r.o, "/api/dev");
  std::string sys = rawOf(a.out, "sys");
  CHECK(num(sys, "rev") == 2 && jsonStr(sys, "mac") == "60:55:F9:01:02:03" && num(sys, "heap") == 123456 && num(sys, "heapMin") == 99999 &&
            rawOf(sys, "temp") == "31.3",
        "/api/dev: the chip revision, MAC, free memory and temperature the board has");
  CHECK(jsonStr(sys, "part") == "ota_0" && num(sys, "appMax") == 0x1e0000 && num(sys, "pending") == 0 && jsonStr(sys, "rst") == "power on",
        "the running slot's label and size, nothing on trial, the reset reason");
  CHECK(rawOf(a.out, "thread") == "{\"role\":2,\"ch\":15,\"parentRssi\":-61,\"rloc\":11265,\"hub\":0}", "the Thread facts from the hub link");
  std::string st = rawOf(a.out, "st");
  CHECK(num(st, "boots") == 1 && num(st, "brown") == 2 && num(st, "ota") == 4, "the counters");
  CHECK(rawOf(a.out, "tune") == "{\"grace\":8000,\"stall\":2500,\"deg10\":10,\"max\":180,\"lead10\":80}", "the stall tune");
  CHECK(num(rawOf(a.out, "pwr"), "next") == 0, "no Schedule: next 0");
  std::vector<std::string> p = items(rawOf(a.out, "p"));
  CHECK(p.size() == 3 && rawOf(p[0], "up") == "200.0" && rawOf(p[0], "open") == "290.0" && rawOf(p[0], "down") == "20.0" && rawOf(p[0], "prob") == "null" &&
            jsonStr(p[0], "sig") == "analog",
        "per blind: its Marks, no problem, analog");
  CHECK(rawOf(p[2], "down") == "null" && jsonStr(p[2], "prob") != "", "a blind missing a Mark: null, and its problem");
  host::board().noTempSensor = true;
  motionRestart();
  CHECK(!tsens, "webBegin with a temperature sensor that will not install: none");
  a = send(r.o, "/api/dev");
  CHECK(a.st == 200 && rawOf(rawOf(a.out, "sys"), "temp") == "0.0", "no temperature sensor: temp 0.0, no crash");
  host::board().noTempSensor = false;
  host::board().chipRev = 1;
  host::board().heapFree = 180000;
  host::board().heapMin = 150000;
  host::board().celsius = 24.5f;
  motionRestart();
  CHECK(tsens != nullptr, "webBegin: the temperature sensor ready");
}

static void testResetReasonWords() {
  struct { esp_reset_reason_t why; const char *words; } cases[] = {
      {ESP_RST_POWERON, "power on"}, {ESP_RST_SW, "restart / update"}, {ESP_RST_PANIC, "crash"}, {ESP_RST_BROWNOUT, "brownout (supply dipped)"},
      {ESP_RST_INT_WDT, "watchdog"}, {ESP_RST_TASK_WDT, "watchdog"}, {ESP_RST_WDT, "watchdog"}, {ESP_RST_USB, "USB"}, {ESP_RST_EXT, "other"}};
  bool all = true;
  for (auto &c : cases) {
    host::setResetReason(c.why);
    if (strcmp(resetReason(), c.words)) { all = false; printf("  reset reason %d: %s\n", (int)c.why, resetReason()); }
  }
  CHECK(all, "each reset reason in words");
  host::setResetReason(ESP_RST_POWERON);
}

// ---- settings (hCfg, hSet, hReset)
static void testCfgAsTheAppWrites() {
  Room r;
  roomStart(r);
  std::string want = readFile(wireDir + "/cfg.json");
  const char *sets[] = {"name&v=Den%20%22East%22", "closeUp&v=1", "sync&v=1", "par&v=0", "tz&v=CST6CDT%2CM3.2.0%2CM11.1.0&n=America%2FChicago",
                        "hksep&v=0", "loc&v=41.88%2C-87.63", "b0.fav&v=0", "b1.name&v=Middle", "b1.speed&v=80", "b1.fav&v=-50",
                        "b2.name&v=Right", "b2.hid&v=1", "b2.speed&v=50", "b2.fav&v=100"};
  bool ok = send(r.o, "/api/set?k=b0.name&v=" + pct("Mom\xE2\x80\x99s caf\xC3\xA9")).out == OK;
  for (const char *k : sets) ok = send(r.o, std::string("/api/set?k=") + k).out == OK && ok;
  ok = send(r.o, "/api/sched?i=0&on=1&days=62&mask=7&min=420&tilt=0&kind=0&off=0&ramp=0&gid=1").out == OK && ok;
  std::string slot = readFile(wireDir + "/slot_write.txt");
  while (!slot.empty() && (slot.back() == '\n' || slot.back() == '\r')) slot.pop_back();
  ok = send(r.o, slot).out == OK && ok;
  CHECK(ok, "the app's writes: the name, the modes, the place, the blinds, two Schedules");
  time_t at = 1795385700;
  host::setWallClock(at + 60);
  lockedDo([&] { lite.l[2].day = 20261123; lite.l[2].at = (uint32_t)at; lite.l[2].why = LIGHT_BY_LIGHT; lite.pw.lastDark = lite.pw.lastLit = (uint32_t)at; });
  std::string got = send(r.o, "/api/cfg").out;
  restartSoon = false;
  CHECK(topKeys(got) == topKeys(want), "/api/cfg: the keys of cfg.json, in its order");
  const char *same[] = {"name", "ports", "slots", "panel", "closeUp", "sync", "par", "tz", "tzn", "hksep", "b", "sched", "lat", "lon"};
  bool all = true;
  for (const char *k : same) if (rawOf(got, k) != rawOf(want, k)) { all = false; printf("  %s: %s, cfg.json %s\n", k, rawOf(got, k).c_str(), rawOf(want, k).c_str()); }
  CHECK(all, "the written values are cfg.json's (the blinds, the Schedules, the Light trigger's last fire, the place)");
  std::vector<std::string> sun = items(rawOf(got, "sun"));
  CHECK(sun.size() == 2 && atol(sun[0].c_str()) == 1795351717 && atol(sun[1].c_str()) == 1795386302, "the sun times for that day and place");
}

static void testSetEachKey() {
  Room r;
  roomStart(r);
  auto set = [&](const std::string &k, const std::string &v) { return send(r.o, "/api/set?k=" + k + "&v=" + pct(v)).out; };
  bool ok = set("name", "Sal\xC3\xB3n") == OK && !strcmp(cfg.name, "Sal\xC3\xB3n");
  ok = set("closeUp", "1") == OK && cfg.closeUp == 1 && ok;
  lockedDo([] { hand.ref[0] = 12; });
  ok = set("sync", "1") == OK && syncMode == 1 && isnan(hand.ref[0]) && ok;
  ok = set("par", "0") == OK && parMode == 0 && ok;
  ok = set("hksep", "1") == OK && hkSeparate == 1 && restartSoon && host::flashBlob("blinds", "hksep") == std::vector<uint8_t>{1} && ok;
  restartSoon = false;
  ok = set("tune.grace", "40000") == OK && tune.graceMs == 30000 && ok;
  ok = set("tune.stall", "100") == OK && tune.stallMs == 200 && ok;
  ok = set("tune.deg10", "500") == OK && tune.stallDeg10 == 100 && ok;
  ok = set("tune.max", "1") == OK && tune.moveMaxS == 5 && ok;
  ok = set("tune.lead10", "5") == OK && leadMax10 == 20 && ok;
  ok = set("tz", "EST5EDT,M3.2.0,M11.1.0") == OK && !strcmp(cfg.tz, "EST5EDT,M3.2.0,M11.1.0") && ok;
  ok = send(r.o, "/api/set?k=tz&v=" + pct("MST7") + "&n=" + pct("America/Denver")).out == OK && !strcmp(cfg.tz, "MST7") && !strcmp(cfg.tzName, "America/Denver") && ok;
  ok = set("b0.name", "Caf\xC3\xA9") == OK && !strcmp(cfg.b[0].name, "Caf\xC3\xA9") && ok;
  ok = set("b1.speed", "20") == OK && cfg.b[1].speed == 50 && ok;
  ok = set("b1.fav", "-300") == OK && cfg.b[1].fav == -100 && ok;
  ok = set("b2.hid", "1") == OK && cfg.b[2].hidden == 1 && ok;
  ok = set("b2.sign", "-1") == OK && cfg.b[2].motSign == -1 && ok;
  CHECK(ok, "each /api/set key: the new value in force, the tune held to its ends");
  motionRestart();
  CHECK(!strcmp(cfg.name, "Sal\xC3\xB3n") && cfg.closeUp == 1 && hkSeparate == 1 && tune.graceMs == 30000 && tune.stallMs == 200 &&
            tune.stallDeg10 == 100 && tune.moveMaxS == 5 && leadMax10 == 20 && !strcmp(cfg.tz, "MST7") && !strcmp(cfg.tzName, "America/Denver") &&
            !strcmp(cfg.b[0].name, "Caf\xC3\xA9") && cfg.b[1].speed == 50 && cfg.b[1].fav == -100 && cfg.b[2].hidden == 1 && cfg.b[2].motSign == -1,
        "and each still there after a restart");
  CHECK(parMode == 0, "par too (sync: the test start turns Follow off)");
  CHECK(set("name", "") == OK && !strcmp(cfg.name, "Blinds") && set("b1.name", "") == OK && !strcmp(cfg.b[1].name, "Blind 2"),
        "an empty name: Blinds; an empty blind name: Blind 2");
  CHECK(set("speed", "1") == refused("unknown setting") && set("b1.speed", "140") == OK && cfg.b[1].speed == 100 && set("b1.fav", "300") == OK &&
            cfg.b[1].fav == 100 && set("b2.sign", "1") == OK && cfg.b[2].motSign == 1 && set("tune.lead10", "900") == OK && leadMax10 == 250,
        "the other ends");
  set("tz", "CST6CDT,M3.2.0,M11.1.0");
}

static void testSetRefusals() {
  Room r;
  roomStart(r);
  auto set = [&](const std::string &k, const std::string &v) { return send(r.o, "/api/set?k=" + k + "&v=" + pct(v)).out; };
  Settings before = cfg;
  SchedExtra sxBefore = sx;
  static const std::string longZone(44, 'A');
  struct { const char *k, *v, *why; } cases[] = {
      {"loc", "41.8", "bad place"}, {"loc", "91,0", "bad place"}, {"loc", "0,181", "bad place"}, {"loc", "nan,5", "bad place"},
      {"tz", "ab", "bad time zone"}, {"tz", longZone.c_str(), "bad time zone"},
      {"battMode", "1", "not in this version"}, {"checkin", "1", "not in this version"}, {"tx", "20", "not in this version"},
      {"b9.name", "X", "no such blind"}, {"b0.zzz", "1", "unknown setting"}, {"zzz", "1", "unknown setting"}};
  bool all = true;
  for (auto &c : cases) {
    std::string out = set(c.k, c.v);
    if (out != refused(c.why) || memcmp(&cfg, &before, sizeof cfg) || memcmp(&sx, &sxBefore, sizeof sx)) {
      all = false;
      printf("  /api/set %s=%s: %s\n", c.k, c.v, out.c_str());
    }
  }
  CHECK(all, "each refusal with its reason, nothing changed");
}

static void testResetCommand() {
  Room r;
  roomStart(r);
  lockedDo([] { stats.moves[0] = 5; stats.otaOk = 2; battHist[BATT_HIST - 1] = 120; cfg.closeUp = 0; strlcpy(cfg.name, "Den", sizeof cfg.name); });
  uint32_t seq = logSeq;
  CHECK(send(r.o, "/api/reset?what=stats").out == OK && stats.magic == STAT_MAGIC && stats.moves[0] == 0 && stats.otaOk == 0 && stats.boots == 0,
        "/api/reset stats: the counters zero, the magic kept");
  CHECK(send(r.o, "/api/reset?what=hist").out == OK && battHist[BATT_HIST - 1] == 0, "hist: the history zero");
  CHECK(send(r.o, "/api/reset?what=all").out == OK && !strcmp(cfg.name, "Blinds") && cfg.closeUp == 1 && isnan(cfg.b[0].up), "all: the defaults back");
  CHECK(count(logFrom(seq), "reset: ") == 3 && has(logFrom(seq), "reset: stats") && has(logFrom(seq), "reset: hist") && has(logFrom(seq), "reset: all"),
        "a log line each");
  seq = logSeq;
  CHECK(send(r.o, "/api/reset?what=zzz").out == refused("unknown") && logSeq == seq, "what=zzz: unknown, no log line");
  motionRestart();
  CHECK(stats.moves[0] == 0 && battHist[BATT_HIST - 1] == 0 && !strcmp(cfg.name, "Blinds"), "all three kept in flash");
}

// ---- the Tilt Hub lets people in (ADR 0008): its own key answers a phone's request to join, and may remove it
static void testHubLetsIn() {
  Room r;
  roomStart(r);
  SimHub hub;
  SimPhone p;
  CHECK(hubIn(r.o, hub) && askJoin(p, "Dee"), "the hub let in; a phone asks to join");
  uint32_t seq = logSeq;
  CHECK(hub.command("/api/approve?cid=" + p.cidHex() + "&ok=1").out == OK, "the hub's key lets it in");
  CHECK(keys[slotOf(p)].used == 1 && keys[slotOf(p)].role == 0 && has(logFrom(seq), "Dee approved (guest)") && keysInFlash(), "as a Guest");
  CHECK(send(p, "/api/go?b=1&t=40").out == OK && near(bs[1].target, 40, 0.01), "it moves a blind");
  CHECK(send(p, "/api/set?name=X").out == refused("only the owner can do that"), "and is refused a setting");
  CHECK(hub.command("/api/makeowner?cid=" + p.cidHex() + "&on=1").out == OK && keys[slotOf(p)].role == 1, "the hub's key makes it an Owner");
  CHECK(hub.command("/api/makeowner?cid=" + p.cidHex() + "&on=0").out == OK && keys[slotOf(p)].role == 0, "and a Guest again");
  CHECK(hub.command("/api/makeowner?cid=" + hub.key.cidHex() + "&on=1").out == refused("the Tilt Hub cannot do that") && keys[hubSlot()].role == 0,
        "the hub's key may not make itself an Owner");
  CHECK(hub.command("/api/revoke?cid=all").out == refused("the Tilt Hub cannot do that") && owned() && slotOf(p) >= 0, "nor remove every phone");
  {  // nor by its own id in upper case, or with a sign or a space (#305 review M1)
    std::string up = hub.key.cidHex();
    for (char &ch : up) ch = (char)toupper((unsigned char)ch);
    for (const std::string &c : {up, "+" + hub.key.cidHex().substr(1), "%20" + hub.key.cidHex().substr(1)})
      CHECK(hub.command("/api/makeowner?cid=" + c + "&on=1").out == refused("the Tilt Hub cannot do that") && keys[hubSlot()].role == 0, c.c_str());
    CHECK(send(r.o, "/api/makeowner?cid=" + hub.key.cidHex() + "&on=1").out == refused("the Tilt Hub cannot do that") && keys[hubSlot()].role == 0,
          "and no Owner's phone can make the hub's key an Owner");
  }
  for (const char *c : {"/api/set?name=X", "/api/factory", "/api/hubkey?cid=0011223344556677", "/api/reset?what=all"})
    CHECK(hub.command(c).out == refused("only the owner can do that"), c);
  CHECK(send(r.g, "/api/approve?cid=" + p.cidHex() + "&ok=1").out == refused("only the owner can do that"), "a plain Guest may not let a phone in");
  CHECK(send(r.g, "/api/revoke?cid=" + p.cidHex()).out == refused("only the owner can do that") && slotOf(p) >= 0, "nor remove one");
  CHECK(num(hub.command("/api/revoke?cid=" + p.cidHex()).out, "ok") == 1 && slotOf(p) < 0, "the hub's key removes the phone");
  CHECK(send(p, "/api/s").st == 401, "its next command: not paired");
  CHECK(hub.command("/api/revoke?cid=" + r.o.cidHex()).out == refused("that is the only owner"), "the only owner stays, for the hub too");
}

// ---- moves (hGo, hStop, hJog, hAngle, hMark, hWatch, hTrace, hAwake)
static bool noMotorOn() { for (int p = 0; p < PORTS; p++) if (host::enHigh(p) || movingPort(p)) return false; return true; }
static void testGo() {
  Room r;
  roomStart(r);
  CHECK(send(r.o, "/api/go?b=1&t=40").out == OK && near(bs[1].target, 40, 0.01) && movingPort(1) && !movingPort(0), "/api/go?b=1&t=40: blind 2 to tilt 40");
  lockedDo([] { cfg.b[1].fav = -30; });
  struct { const char *to; int closeUp; float want; } words[] = {{"open", 1, 0}, {"up", 1, 100}, {"down", 1, -100}, {"fav", 1, -30}, {"close", 0, -100}, {"close", 1, 100}};
  bool all = true;
  for (auto &w : words) {
    lockedDo([&] { cfg.closeUp = w.closeUp; });
    std::string out = send(r.o, std::string("/api/go?b=1&to=") + w.to).out;
    if (out != OK || !near(bs[1].target, w.want, 0.01)) { all = false; printf("  to=%s closeUp=%d: %s %.1f\n", w.to, w.closeUp, out.c_str(), bs[1].target); }
  }
  CHECK(all, "each word: open, up, down, fav, close (closeUp 0 and 1) gives its Target");
  endsBy(60000);
  lockedDo([] { cfg.b[0].fav = 10; cfg.b[1].fav = -20; cfg.b[2].fav = 30; });
  CHECK(send(r.o, "/api/go?b=all&to=fav").out == OK && near(bs[0].target, 10, 0.01) && near(bs[1].target, -20, 0.01) && near(bs[2].target, 30, 0.01),
        "b=all&to=fav: each blind to its own favorite");
  endsBy(60000);
  CHECK(send(r.o, "/api/go?t=-40").out == OK && near(bs[0].target, -40, 0.01) && !movingPort(1), "no b: blind 1 moves (today's rule)");
  endsBy(60000);
  uint32_t seq = logSeq;
  CHECK(send(r.o, "/api/go?b=0&t=-60&ramp=5").out == OK && ramp[0].on && ramp[0].durMs == 300000 && !movingPort(0) && has(logFrom(seq), "gentle move started (5 min)"),
        "ramp=5: a gentle move, and its log line");
  CHECK(send(r.o, "/api/go?b=0&t=-60&ramp=600").out == OK && ramp[0].on && ramp[0].durMs == 3600000 && has(logFrom(seq), "gentle move started (60 min)"),
        "ramp=600 is held to 60 minutes");
  CHECK(send(r.o, "/api/stop").out == OK && !rampAny(), "/api/stop during a gentle move: ended");
  CHECK(send(r.o, "/api/go?b=0&to=sideways").out == refused("unknown position") && noMotorOn(), "an unknown word: unknown position, no motor on");
  lockedDo([] { vbatRest = 3.30f; });
  CHECK(send(r.o, "/api/go?b=0&t=20").out == refused("battery too low") && noMotorOn(), "under the Motor cut-off: battery too low, no motor on");
  lockedDo([] { vbatRest = 3.9f; });
  send(r.o, "/api/go?b=2&t=-80");
  run(500);
  CHECK(movingPort(2) && send(r.o, "/api/stop").out == OK, "/api/stop during a move");
  CHECK(endsBy(30000) && is(bs[2].last, "stopped"), "the move ends: stopped");
}

static void testJogAngleWatch() {
  Room r;
  roomStart(r);
  CHECK(send(r.o, "/api/jog?b=0&d=1&p=60&ms=500").out == OK && mvs[0].kind == MV_JOG && mvs[0].jogDir == 1 && mvs[0].pct == 60, "/api/jog: the motor runs");
  CHECK(send(r.o, "/api/jog?b=9&d=1&p=60&ms=500").out == refused("no such blind"), "/api/jog on blind 9: no such blind");
  endsBy(10000);
  CHECK(send(r.o, "/api/jog?b=1&d=-1&p=10&ms=500&seek=1").out == OK && mvs[1].jogDir == -1 && mvs[1].pct == 30 && mvs[1].seek, "a seek, the power held to 30");
  endsBy(60000);
  CHECK(send(r.o, "/api/angle?b=0&a=250").out == OK && mvs[0].kind == MV_ANGLE, "/api/angle: the motor runs");
  CHECK(send(r.o, "/api/angle?b=9&a=250").out == refused("no such blind"), "/api/angle on blind 9: no such blind");
  CHECK(send(r.o, "/api/mark?b=1&w=open").out == refused("wait until it stops"), "/api/mark during a move: wait until it stops");
  endsBy(60000);
  Answer a = send(r.o, "/api/mark?b=1&w=open");
  CHECK(num(a.out, "ok") == 1 && near(atof(rawOf(a.out, "ang").c_str()), 290, 1) && rawOf(a.out, "prob") == "null" && near(cfg.b[1].open, 290, 1),
        "/api/mark: the Mark set, its angle, no problem");
  lockedDo([] { cfg.b[2].up = 100; });
  a = send(r.o, "/api/mark?b=2&w=open");
  CHECK(num(a.out, "ok") == 1 && jsonStr(a.out, "prob") == marksProblem(2), "Marks with a problem: the problem");
  CHECK(send(r.o, "/api/mark?b=1&w=sideways").out == refused("unknown mark"), "an unknown mark: refused");
  CHECK(send(r.o, "/api/watch?b=2").out == OK && hand.port == 2, "/api/watch: Setup open for that blind");
  CHECK(send(r.o, "/api/watch?b=9").out == refused("no such blind") && send(r.o, "/api/watch?b=-1").out == refused("no such blind"), "blind 9 or -1: no such blind");
}

static void testTraceAndAwake() {
  Room r;
  roomStart(r);
  host::tilter(0).degPerS = 4;
  CHECK(send(r.o, "/api/go?b=0&to=down").out == OK, "a long move");
  run(3000);
  Answer a = send(r.o, "/api/trace");
  CHECK(num(a.out, "moving") == 1 && num(a.out, "n") > 0, "/api/trace during the move: moving 1");
  endsBy(120000);
  int n = traceN;
  a = send(r.o, "/api/trace");
  CHECK(n > 300 && num(a.out, "n") == n && num(a.out, "from") == 0 && num(a.out, "moving") == 0 && items(rawOf(a.out, "p")).size() == 300,
        "after a long move: the first page of 300 points");
  a = send(r.o, "/api/trace?from=300");
  CHECK(items(rawOf(a.out, "p")).size() == (size_t)std::min(300, n - 300) && rawOf(a.out, "p").rfind(std::string("[[") + std::to_string(trace[300].t) + ",", 0) == 0,
        "from=300: the next page, from point 300");
  a = send(r.o, "/api/trace?from=" + std::to_string(n + 50));
  CHECK(num(a.out, "from") == n && rawOf(a.out, "p") == "[]", "from past the end: held to the count, no points");
  CHECK(send(r.o, "/api/awake?min=5").out == OK && keepAwake.left(uptimeMs()) == 300000, "/api/awake?min=5: 5 minutes");
  CHECK(send(r.o, "/api/awake?min=9999").out == OK && keepAwake.left(uptimeMs()) == 720u * 60000, "min=9999: 720 minutes");
  CHECK(send(r.o, "/api/awake?min=0").out == OK && keepAwake.left(uptimeMs()) == 0, "min=0: now");
}

// ---- logs (hLog, hHist, hPowerLog, hLightLog)
static void testLogs() {
  Room r;
  roomStart(r);
  for (int i = 0; i < 70; i++) event("line %d", i);
  uint32_t first = logSeq - LOG_N;
  Answer a = send(r.o, "/api/log?since=" + std::to_string(logSeq - 3));
  std::vector<std::string> lines = items(rawOf(a.out, "lines"));
  CHECK(num(a.out, "seq") == (int)logSeq && lines.size() == 3 && has(lines[2], "line 69"), "/api/log since a line inside it: the lines from there");
  a = send(r.o, "/api/log?since=" + std::to_string(first - 1));
  lines = items(rawOf(a.out, "lines"));
  CHECK(lines.size() == (size_t)LOG_N && jsonStr("{\"x\":" + lines[0] + "}", "x") == logLines[first % LOG_N], "older than the oldest kept: all 60");
  a = send(r.o, "/api/log?since=" + std::to_string(logSeq + 5));
  CHECK(items(rawOf(a.out, "lines")).size() == (size_t)LOG_N, "past the end: all 60");
  lockedDo([] { memset(battHist, 0, sizeof battHist); battHist[0] = 7; battHist[BATT_HIST - 1] = 140; });
  a = send(r.o, "/api/hist");
  std::vector<std::string> h = items(rawOf(a.out, "h"));
  CHECK(h.size() == (size_t)BATT_HIST && h[0] == "7" && h[1] == "0" && h[BATT_HIST - 1] == "140", "/api/hist: the week of hours as stored");
  a = send(r.o, "/api/powerlog");
  CHECK(a.out == "{\"cols\":[\"at\",\"rest\",\"vin\",\"on\",\"temp\",\"motor\",\"flags\",\"lit\",\"vinAvg\"],\"rows\":[]}", "/api/powerlog, an empty log: no rows");
  lockedDo([] {
    plog[PLOG_N - 2] = {1800000000, 140, 172, 30, 25, 12, 1, 20, 96, {0, 0}};
    plog[PLOG_N - 1] = {1800003600, 120, 0, 0, -3, 0, 0, 0, 0, {0, 0}};
  });
  a = send(r.o, "/api/powerlog");
  CHECK(rawOf(a.out, "rows") == "[[1800000000,3.90,4.30,30,25,12,1,20,2.40],[1800003600,3.70,0.00,0,-3,0,0,0,0.00]]",
        "one row per stored hour, oldest first, in volts and minutes");
  a = send(r.o, "/api/lightlog");
  CHECK(a.out == "{\"scale\":40,\"w\":[]}", "/api/lightlog, nothing stored: no windows");
  lockedDo([] {
    llog[LLOG_N - 1].start = 1800000000; llog[LLOG_N - 1].rise = 1; llog[LLOG_N - 1].v[0] = 9;
    llCur.start = 1800036000; llCur.rise = 0; llCur.v[LLOG_MIN - 1] = 44;
  });
  a = send(r.o, "/api/lightlog");
  std::vector<std::string> w = items(rawOf(a.out, "w"));
  CHECK(w.size() == 2 && num(w[0], "start") == 1800000000 && num(w[0], "rise") == 1 && items(rawOf(w[0], "v")).size() == (size_t)LLOG_MIN &&
            items(rawOf(w[0], "v"))[0] == "9",
        "/api/lightlog: each stored window");
  CHECK(w.size() == 2 && num(w[1], "start") == 1800036000 && num(w[1], "rise") == 0 && items(rawOf(w[1], "v")).back() == "44", "and the one being filled, last");
}

// ---- the start, the hello, a restart, a firmware on trial (webBegin, helloJson, hReboot, hKeep, trialTick)
static void testHello() {
  secStart();
  const uint8_t mac[6] = {0x60, 0x55, 0xF9, 0xAA, 0xBB, 0x0C};
  host::setMac(mac);
  for (int i = 0; i < 32; i++) host::slots().sha[i] = (uint8_t)i;
  std::string h = helloJson();
  CHECK(topKeys(h) == topKeys(readFile(wireDir + "/hello.json")) && !topKeys(h).empty(), "helloJson: the keys of wire/hello.json, in its order");
  CHECK(jsonStr(h, "id") == "6055f9aabb0c" && jsonStr(h, "name") == "Blinds" && jsonStr(h, "fw") == FW_VERSION && jsonStr(h, "img") == hexOf(host::slots().sha, 32) &&
            jsonStr(h, "boot") == hexOf(bootId, 4) && num(h, "owned") == 0 && num(h, "home") == 0 && jsonStr(h, "net") == "thread" && num(h, "hub") == 0 &&
            num(h, "proto") == LINK_PROTO,
        "helloJson: id from the MAC, the name, the firmware, the slot's SHA-256, the boot id, not owned");
  CHECK(!host::held(mx), "helloJson: the controller lock is free after it");
  SimPhone o;
  SimHub hub;
  CHECK(pairFirst(o) && hubIn(o, hub), "a first phone pairs, the hub let in");
  homes = 1;
  CHECK(hub.command("/api/s").st == 200 && hubOk(), "the hub heard");
  host::slots().sha[0] = 0xEE;
  h = helloJson();
  CHECK(num(h, "owned") == 1 && num(h, "home") == 1 && num(h, "hub") == 1, "owned 1 after Pairing; home and hub as the hub link says");
  CHECK(jsonStr(h, "img").rfind("0001", 0) == 0, "the slot's hash is read once a start: a changed slot does not show yet");
  motionRestart();
  host::setMac(mac);
  CHECK(jsonStr(helloJson(), "img").rfind("ee01", 0) == 0, "after a restart: the changed slot's hash");
  memset(host::slots().sha, 0, 32);
}

static void testRestartFromTheApp() {
  Room r;
  roomStart(r);
  parMode = 0;
  tiltTo(0, -60);
  run(300);
  tiltTo(1, -60);
  lockedDo([] { ramp[2] = {true, 0, 50, millis(), 60000, 0}; });
  CHECK(movingPort(0) && bs[1].queued && rampAny(), "blind 1 moving, blind 2 waiting, a gentle move on blind 3");
  CHECK(send(r.o, "/api/reboot").out == OK && restartSoon, "/api/reboot: asked");
  struct { bool seen, lockFree, stopped, nothingWaits, noGentle, asleep, held; uint32_t at; } w = {};
  std::function<void()> look = [&] {
    if (host::held(mx)) { host::duringDelay(look); return; }   // a sensor read on the way: not the wait yet
    w.seen = true;
    w.lockFree = true;
    w.stopped = !moving() && is(bs[0].last, "stopped: restarting");
    w.nothingWaits = !bs[0].queued && !bs[1].queued && !bs[2].queued;
    w.noGentle = !rampAny();
    w.asleep = !host::enHigh(0) && !host::enHigh(1) && !host::enHigh(2);
    w.held = motorsHeld && is(startTilt(2, 0), "restarting");
    w.at = millis();
  };
  host::duringDelay(look);
  int before = host::restarts();
  bool restarted = webTickOnce();
  CHECK(w.seen && w.lockFree, "the wait before the restart: the controller lock free");
  CHECK(w.stopped && w.nothingWaits && w.noGentle, "the moving blind stopped: restarting; nothing waiting; the gentle move ended");
  CHECK(w.asleep && w.held, "every driver asleep, and no motor may start");
  CHECK(restarted && host::restarts() == before + 1 && !restartSoon && esp_reset_reason() == ESP_RST_SW, "then one restart");
}

static void testKeepCommand() {
  host::slots().state = host::SLOT_ON_TRIAL;
  Room r;
  roomStart(r);
  CHECK(otaPending, "a firmware on trial");
  uint32_t seq = logSeq, ok0 = stats.otaOk;
  CHECK(send(r.o, "/api/keep").out == OK && !otaPending && stats.otaOk == ok0 + 1 && host::slots().state == host::SLOT_KEPT,
        "/api/keep: it is kept, the update counter up by one");
  CHECK(has(logFrom(seq), "new firmware " FW_VERSION " confirmed"), "the log line");
  seq = logSeq;
  CHECK(send(r.o, "/api/keep").out == OK && stats.otaOk == ok0 + 1 && logSeq == seq, "none on trial: nothing");
  seq = logSeq;
  CHECK(send(r.o, "/api/otaopen").out == OK && otaWindow.left(uptimeMs()) == OTA_WINDOW_MS && has(logFrom(seq), "firmware updates allowed for 5 minutes"),
        "/api/otaopen: updates allowed for 5 minutes, the log line");
  CHECK(send(r.o, "/api/homeopen").out == homeCodeJson() && homeOpens == 1, "/api/homeopen: the home window opened, the code answered");
}

static void trialStart() {
  host::slots().state = host::SLOT_ON_TRIAL;
  motionStart();
}
// The hub heard the real way: an owner lets it in, and a command sealed with its key comes through it.
static void hubHeardNow() {
  SimPhone o;
  SimHub hub;
  CHECK(pairFirst(o) && hubIn(o, hub) && hub.command("/api/s").st == 200 && hubOk(), "the hub heard (a command sealed with its key)");
}
static void testTrial() {
  trialStart();
  hubHeardNow();
  seconds(60);
  CHECK(otaPending, "on trial, hub link up for a minute: still on trial");
  uint32_t seq = logSeq;
  seconds(2);
  CHECK(!otaPending && host::slots().state == host::SLOT_KEPT && has(logFrom(seq), "confirmed"), "up for over a minute: kept");

  trialStart();
  CHECK(SimHub().hello().st == 200 && hubLinkSeen && !hubOk(), "a hello from the hub: Thread to it seen");
  seconds(62);
  CHECK(!otaPending, "Thread to the hub seen lately counts as the link up too: kept");

  trialStart();
  saveNet();
  host::slots().otherHasFirmware = true;
  blind(0, 290);
  seconds(298);
  CHECK(otaPending, "joined, no link, under 5 minutes: waits");
  tiltTo(0, -60);
  struct { bool seen, line, moving, lockFree; } w = {};
  seq = logSeq;
  std::function<void()> look = [&] {
    if (host::held(mx)) { host::duringDelay(look); return; }
    w = {true, has(logFrom(seq), "new firmware could not reach the Tilt Hub: going back"), movingPort(0), true};
  };
  host::duringDelay(look);
  int before = host::restarts();
  bool restarted = seconds(5);
  CHECK(restarted && w.seen && w.line && w.lockFree, "no link after 5 minutes, another firmware there: the log line, the lock let go");
  CHECK(w.moving, "the go-back leaves the moves alone");
  CHECK(host::restarts() == before + 1 && host::slots().state == host::SLOT_GONE_BACK, "and goes back");
  host::slots().otherHasFirmware = false;

  trialStart();
  saveNet();
  seq = logSeq;
  CHECK(!seconds(310), "the same with no firmware in the other slot: no restart");
  CHECK(count(logFrom(seq), "going back") == 1 && count(logFrom(seq), "cannot go back (ESP_ERR_OTA_ROLLBACK_FAILED): staying on this firmware") == 1,
        "cannot go back: logged once");
  seconds(60);
  CHECK(count(logFrom(seq), "going back") == 1 && otaPending, "no second try, still on trial");
  SimPhone o;
  CHECK(pairFirst(o) && send(o, "/api/keep").out == OK && !otaPending, "and /api/keep still works");

  trialStart();
  seq = logSeq;
  seconds(400);
  CHECK(otaPending && !has(logFrom(seq), "going back"), "on trial but not joined: it waits");
  host::slots().state = host::SLOT_KEPT;
  motionStart();
  hubHeardNow();
  saveNet();
  seq = logSeq;
  seconds(400);
  CHECK(!otaPending && !has(logFrom(seq), "firmware"), "not on trial: nothing");
}

// ---- once a second (histTick, devlogTick, powerTick)
static void testHistTick() {
  motionStart();
  host::board().celsius = 27.0f;
  host::setWallClock(1800000000);
  lockedDo([] { vbatRest = 3.80f; });
  seconds(1);
  CHECK(battHist[BATT_HIST - 1] == 130 && plog[PLOG_N - 1].at == 0, "clock set: one battery history point at once, no power-log row yet");
  lockedDo([] { vbatRest = 3.70f; });
  seconds(3599);
  CHECK(battHist[BATT_HIST - 1] == 130 && battHist[BATT_HIST - 2] != 130, "not again within the hour");
  seconds(1);
  CHECK(battHist[BATT_HIST - 1] == 120 && battHist[BATT_HIST - 2] == 130, "the next an hour later");
  CHECK(plog[PLOG_N - 1].at == 1800003601 &&plog[PLOG_N - 1].tempC == 27 && plog[PLOG_N - 1].rest == 120, "and a power-log row from the second one on, with the board's temperature");
  host::setWallClock(1799990000);
  seconds(1);
  CHECK(battHist[BATT_HIST - 2] == 120 && plog[PLOG_N - 1].at == 1799990001, "clock set back: a point at the next tick");
  host::board().celsius = 24.5f;

  motionStart();
  seconds(3598);
  CHECK(battHist[BATT_HIST - 1] == 0, "clock never set: no point in the first hour");
  seconds(2);
  CHECK(battHist[BATT_HIST - 1] == 140, "a point after an hour of running");
}

static void testDevlogAndPowerTicks() {
  trialStart();
  lockedDo([] { plogAcc.flags = 0; vin = 4.0f; powered = true; });
  uint32_t seq = logSeq;
  seconds(1);
  CHECK(plogAcc.flags == 2 && plogAcc.ms == 0, "the first tick with a firmware on trial: the power-log flag 2, nothing added");
  CHECK(!has(logFrom(seq), "input power") && !has(logFrom(seq), "on battery"), "the first tick: no power line");
  seconds(3);
  CHECK(plogAcc.ms == 3000 && plogAcc.poweredMs == 3000 && near(plogAcc.vinMax, 4.0, 0.001), "later ticks add the input and the powered time");
  lockedDo([] { powered = false; vin = 0.2f; });
  seconds(2);
  lockedDo([] { powered = true; vin = 4.25f; });
  seconds(2);
  std::string l = logFrom(seq);
  CHECK(count(l, "on battery (3.90 V)") == 1 && count(l, "input power connected (4.25 V)") == 1, "input power goes, then comes: \"on battery\" and \"input power connected\" once each");
  host::slots().state = host::SLOT_KEPT;
}

// ---- Schedules (schedules.h). Monday 2026-11-23 in Chicago (the controller's time zone); the place of cfg.json.
static const float LAT = 41.88f, LON = -87.63f;
static void schedStart() {
  motionStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
}
static void putSched(int i, int on, int days, int mask, int minute, int tilt, int kind = 0, int off = 0, int rampMin = 0, uint32_t gid = 0) {
  lockedDo([&] {
    Settings c = cfg;
    c.sched[i] = Sched{};
    Sched &s = c.sched[i];
    s.on = on; s.days = days; s.mask = mask; s.minute = minute; s.tilt = tilt;
    sx.x[i] = {(uint8_t)kind, (uint8_t)rampMin, (int16_t)off, gid};
    sxSave();
    cfgApply(c);
  });
}
static bool targetIs(int p, float t) { return near(bs[p].target, t, 0.01); }
static bool noTargets() { return isnan(bs[0].target) && isnan(bs[1].target) && isnan(bs[2].target); }

static void testSchedBegin() {
  motionStart();
  CHECK(sx.magic == SX_MAGIC && isnan(sx.lat) && isnan(sx.lon) && sx.x[0].kind == 0 && lite.magic == LITE_MAGIC && lite.l[0].day == 0,
        "schedBegin on empty flash: no extra facts, no place, no Light trigger memory");
  SchedExtra other = {};
  other.magic = SX_MAGIC + 1;
  other.lat = 10;
  LiteStore otherLite = {};
  otherLite.magic = LITE_MAGIC + 1;
  otherLite.l[0].day = 20261123;
  host::putFlashBlob("blinds", "schx", &other, sizeof other);
  host::putFlashBlob("blinds", "lite", &otherLite, sizeof otherLite);
  motionRestart();
  CHECK(sx.magic == SX_MAGIC && isnan(sx.lat) && lite.magic == LITE_MAGIC && lite.l[0].day == 0, "on another magic: the same");
  lockedDo([] {
    sx.lat = LAT; sx.lon = LON; sx.x[3] = {4, 10, -15, 77};
    lite.l[3] = {20261123, 1795385700, 1, 9, 1, 0};
    lite.pw = {1795300000, 1795310000, 5, 6, {0, 0}};
    sxSave();
    liteSave();
  });
  motionRestart();
  CHECK(near(sx.lat, LAT, 1e-4) && near(sx.lon, LON, 1e-4) && sx.x[3].kind == 4 && sx.x[3].ramp == 10 && sx.x[3].off == -15 && sx.x[3].gid == 77,
        "saved ones come back");
  CHECK(lite.l[3].day == 20261123 && lite.l[3].at == 1795385700 && lite.l[3].why == 1 && lite.pw.lastDark == 1795300000 && lite.pw.lastLit == 1795310000,
        "the Light trigger memory comes back");
  CHECK(lite.l[3].run == 0 && lite.pw.darkRun == 0 && lite.pw.litRun == 0, "the steady runs at zero");
}

static void testClockSchedule() {
  schedStart();
  putSched(0, 1, 127, 0x05, 420, -50);
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 58));
  uint32_t seq = logSeq;
  seconds(1);
  CHECK(noTargets(), "a clock Schedule at 07:00: no move at 06:59:59");
  seconds(1);
  CHECK(targetIs(0, -50) && targetIs(2, -50) && isnan(bs[1].target), "at 07:00: blinds 1 and 3 move");
  CHECK(count(logFrom(seq), "schedule 1: tilt -50") == 1, "the log line");
  seconds(1);
  CHECK(count(logFrom(seq), "schedule 1: tilt -50") == 1, "none a second later");
  endsBy(60000);

  schedStart();
  putSched(0, 1, 127 & ~(1 << 1), 0x07, 420, -50);           // every day but Monday
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 58));
  seconds(4);
  CHECK(noTargets(), "a day not in its days: no move");

  schedStart();
  putSched(0, 1, 127, 0x01, 420, -50);
  host::setWallClock(localAt(2026, 11, 23, 7, 0, 59));
  seconds(1);
  CHECK(targetIs(0, -50), "the clock set 60 seconds after a Schedule's time: it runs");
  endsBy(60000);
  schedStart();
  putSched(0, 1, 127, 0x01, 420, -50);
  host::setWallClock(localAt(2026, 11, 23, 9, 0, 0));
  seconds(2);
  CHECK(noTargets(), "set 2 hours after: it does not");

  schedStart();
  putSched(0, 1, 127, 0x01, 420, -50);
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 59));
  seq = logSeq;
  seconds(3);
  host::setWallClock(localAt(2026, 11, 23, 7, 0, 0));      // set back 2 seconds (the Tilt Hub's time, a little off)
  seconds(3);
  CHECK(count(logFrom(seq), "schedule 1:") == 1, "the clock set back a little after a Schedule ran: it does not run twice");
  endsBy(60000);

  schedStart();
  host::setWallClock(localAt(2026, 11, 23, 7, 0, 30));
  seconds(1);
  SimPhone o;
  CHECK(pairFirst(o) && send(o, "/api/sched?i=1&on=1&days=127&mask=1&min=420&tilt=-50&kind=0").out == OK, "/api/sched saves a Schedule for the minute just past");
  lastSched = (uint32_t)localAt(2026, 11, 23, 6, 59, 0);      // as if the tick before had been a while ago
  CHECK(send(o, "/api/sched?i=1&on=1&days=127&mask=1&min=420&tilt=-50&kind=0").out == OK && lastSched == (uint32_t)time(nullptr), "it starts from now");
  seconds(2);
  CHECK(noTargets(), "it does not run now");
  CHECK(send(o, "/api/sched?i=8").out == refused("no such schedule") && send(o, "/api/sched?i=-1").out == refused("no such schedule"), "/api/sched?i=8: no such schedule");
}

static void testSunSchedules() {
  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; });
  time_t noon = localAt(2026, 11, 23, 12, 0, 0);
  uint32_t rise = sunEvent(noon, true), set = sunEvent(noon, false);
  CHECK(rise && set && rise < (uint32_t)noon && set > (uint32_t)noon, "sunrise and sunset at the place");
  putSched(0, 1, 127, 0x01, 0, -50, 1, 20);                 // sunrise + 20 minutes
  putSched(1, 1, 127, 0x02, 0, 60, 2, -30);                 // sunset - 30 minutes
  host::setWallClock(rise + 20 * 60 - 3);
  CHECK(schedNext() == rise + 20 * 60, "schedNext: the nearest one that is on");
  seconds(2);
  CHECK(noTargets(), "before sunrise + 20: nothing");
  seconds(1);
  CHECK(targetIs(0, -50) && isnan(bs[1].target), "at sunrise + 20 minutes: its blind moves");
  endsBy(60000);
  host::setWallClock(set - 30 * 60 - 1);
  CHECK(schedNext() == set - 30 * 60, "then the sunset one");
  seconds(1);
  CHECK(targetIs(1, 60), "at sunset - 30 minutes: its blind moves");
  endsBy(60000);
  putSched(0, 0, 127, 0x01, 0, -50, 1, 20);
  putSched(1, 0, 127, 0x02, 0, 60, 2, -30);
  CHECK(schedNext() == 0, "none on: schedNext 0");

  schedStart();
  putSched(0, 1, 127, 0x01, 0, -50, 1, 0);
  putSched(1, 1, 127, 0x01, 0, -50, 3, 0);
  host::setWallClock(rise - 2);
  seconds(5);
  CHECK(noTargets() && schedNext() == 0, "with no place: no sun Schedule, schedNext 0");
  host::restart();
  start();
  CHECK(schedNext() == 0, "the clock not set: schedNext 0");
}

static void testCriticalBattery() {
  schedStart();
  putSched(0, 1, 127, 0x01, 420, -50);
  putSched(1, 1, 127, 0x01, 430, 40);
  lockedDo([] { vbatRest = 3.52f; });
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 59));
  uint32_t seq = logSeq;
  seconds(2);
  CHECK(has(logFrom(seq), "schedule 1: tilt -50") && noTargets(), "Critical battery: the log line, no move");
  lockedDo([] { vbatRest = 3.53f; });
  host::setWallClock(localAt(2026, 11, 23, 7, 9, 59));
  seconds(2);
  CHECK(targetIs(0, 40), "the Battery level back at 10%: the next one moves");
  endsBy(60000);
}

static void testGentleSchedule() {
  schedStart();
  putSched(0, 1, 127, 0x01, 420, -100, 0, 0, 10);
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 59));
  float from = bs[0].tilt;
  seconds(1, true);
  CHECK(ramp[0].on && ramp[0].durMs == 600000 && near(ramp[0].to, -100, 0.01) && near(ramp[0].from, from, 0.01) && !movingPort(0),
        "a gentle Schedule of 10 minutes: a gentle move toward its Target");
  uint32_t moves = stats.moves[0];
  seconds(19, true);
  CHECK(stats.moves[0] == moves, "no step in the first 20 seconds");
  seconds(1, true);
  CHECK(movingPort(0) && near(bs[0].target, from + (-100 - from) * 20.0f / 600.0f, 1), "a step at 20 seconds, a little nearer the Target");
  endsBy(30000);
  host::tilter(1).degPerS = 1;
  tiltTo(1, 100);                                          // a long move of another blind
  uint32_t last = ramp[0].last, m0 = stats.moves[0];
  seconds(30, true);
  CHECK(movingPort(1) && ramp[0].last == last && stats.moves[0] == m0 && !movingPort(0), "none while a blind moves");
  endsBy(200000);
  seconds(600, true);
  endsBy(60000);
  CHECK(!ramp[0].on && near(bs[0].tilt, -100, 5), "the end at the Target");
}

static void testLightTrigger() {
  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; });
  time_t noon = localAt(2026, 11, 23, 12, 0, 0);
  uint32_t set = sunEvent(noon, false);
  putSched(2, 1, 127, 0x01, 0, -100, LIGHT_KIND_DARK, 0, 0, 4000000000u);
  host::setWallClock(set - 30 * 60);
  lockedDo([] { lite.pw.lastDark = lite.pw.lastLit = (uint32_t)time(nullptr) - 3600; vin = 2.0f; });
  uint32_t seq = logSeq;
  seconds(5 * 60);
  CHECK(noTargets(), "still light: no move");
  lockedDo([] { vin = 0.1f; });
  seconds(14 * 60);
  CHECK(noTargets(), "dark for under 15 minutes: no move yet");
  seconds(2 * 60);
  CHECK(targetIs(0, -100) && count(logFrom(seq), "schedule 3: tilt -100 (by light)") == 1, "When it gets dark, the input falling inside the window: one move, by light");
  LiteStore saved;
  std::vector<uint8_t> f = host::flashBlob("blinds", "lite");
  memcpy(&saved, f.data(), std::min(f.size(), sizeof saved));
  CHECK(f.size() == sizeof saved && saved.l[2].day == 20261123 && saved.l[2].why == LIGHT_BY_LIGHT, "the fire in flash");
  endsBy(60000);
  seconds(60 * 60);
  CHECK(count(logFrom(seq), "schedule 3:") == 1, "none again that day");
  motionRestart();
  host::setWallClock(set + 10 * 60);
  lockedDo([] { vin = 2.0f; });
  seconds(3 * 60);
  lockedDo([] { vin = 0.1f; });
  seconds(30 * 60);
  CHECK(noTargets() && !has(logFrom(0), "schedule 3:"), "nor after a restart");
}

static void testLightFallBack() {
  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; });
  uint32_t set = sunEvent(localAt(2026, 11, 23, 12, 0, 0), false);
  putSched(2, 1, 127, 0x01, 0, -100, LIGHT_KIND_DARK);
  host::setWallClock(set + LIGHT_WINDOW_S - 5 * 60);
  lockedDo([] { lite.pw.lastDark = lite.pw.lastLit = (uint32_t)time(nullptr) - 3600; vin = 1.0f; });
  uint32_t seq = logSeq;
  seconds(7 * 60);
  CHECK(targetIs(0, -100) && count(logFrom(seq), "(fell back)") == 1, "no steady reading by the window's end: fell back");
  endsBy(60000);

  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; vin = 0; });
  putSched(2, 1, 127, 0x01, 0, -100, LIGHT_KIND_DARK);
  host::setWallClock(set - 3 * 60);
  seq = logSeq;
  seconds(5 * 60);
  CHECK(targetIs(0, -100) && count(logFrom(seq), "(no panel: sun time)") == 1, "no panel seen: the move at sunset time");
  endsBy(60000);

  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; vin = 0; vbatRest = 3.52f; });
  putSched(2, 1, 127, 0x01, 0, -100, LIGHT_KIND_DARK);
  host::setWallClock(set - 3 * 60);
  seq = logSeq;
  seconds(5 * 60);
  CHECK(noTargets() && count(logFrom(seq), "schedule 3:") == 1 && lite.l[2].day == 20261123, "under Critical battery: no move, and it counts as run for the day");

  schedStart();
  putSched(2, 0, 127, 0x01, 0, -100, LIGHT_KIND_DARK);
  host::setWallClock(set);
  lockedDo([] { sx.lat = LAT; sx.lon = LON; lite.l[2].run = 7; });
  seconds(2 * 60);
  CHECK(lite.l[2].run == 0, "a Light Schedule turned off: its steady run cleared");
}

static void testSchedSlotLatch() {
  schedStart();
  SimPhone o;
  CHECK(pairFirst(o), "an Owner");
  std::string slot = readFile(wireDir + "/slot_write.txt");
  while (!slot.empty() && (slot.back() == '\n' || slot.back() == '\r')) slot.pop_back();
  CHECK(send(o, slot).out == OK, "a Light Schedule in slot 3");
  lockedDo([] { lite.l[2] = {20261123, 1795385700, 1, 0, 0, 0}; });
  CHECK(send(o, "/api/sched?i=2&on=1&days=127&mask=7&min=480&tilt=-80&kind=4&off=-10&ramp=0&gid=4000000000").out == OK && lite.l[2].day == 20261123,
        "an edit of the same one: its last fire kept");
  CHECK(send(o, "/api/sched?i=2&on=1&days=127&mask=7&min=480&tilt=-80&kind=4&off=-10&ramp=0&gid=12").out == OK && lite.l[2].day == 0 && lite.l[2].at == 0,
        "another Schedule in the slot: its last fire cleared");
}
// A slot write that says what the slot held when the phone read it (wgid, wmask) is refused when the slot holds
// another Schedule now, and changes nothing (#372). Without them it writes as before (the tests above).
static void testSchedSlotHeld() {
  schedStart();
  SimPhone o;
  CHECK(pairFirst(o), "an Owner");
  std::string refused = readFile(wireDir + "/slot_refused.json");
  while (!refused.empty() && (refused.back() == '\n' || refused.back() == '\r')) refused.pop_back();
  auto w = [&](int i, int mask, uint32_t gid, uint32_t wgid, int wmask) {
    return send(o, "/api/sched?i=" + std::to_string(i) + "&on=1&days=127&mask=" + std::to_string(mask) + "&min=480&tilt=0&kind=4&off=0&ramp=0&gid=" +
                       std::to_string(gid) + "&wgid=" + std::to_string(wgid) + "&wmask=" + std::to_string(wmask)).out;
  };
  CHECK(w(0, 1, 1, 0, 0) == OK && sx.x[0].gid == 1, "Schedule 1 into empty slot 0");
  lockedDo([] { lite.l[0] = {20261123, 1795385700, 1, 0, 0, 0}; lastSched = 1234; });
  std::string before = send(o, "/api/cfg").out;
  CHECK(!refused.empty() && w(0, 2, 5, 5, 1) == refused, "a write that expects Schedule 5 in slot 0 (1 is there): the answer of wire/slot_refused.json");
  CHECK(send(o, "/api/cfg").out == before && lite.l[0].day == 20261123 && lastSched == 1234,
        "nothing changed: the slot, the Light trigger's latch for it, lastSched");
  CHECK(w(0, 2, 7, 0, 0) == refused && sx.x[0].gid == 1, "a write that expects an empty slot, sent to a taken one: refused");
  CHECK(w(1, 2, 7, 0, 0) == OK && sx.x[1].gid == 7 && cfg.sched[1].mask == 2, "the same write to the next empty slot is taken");
  CHECK(send(o, "/api/sched?i=2&on=1&days=127&mask=1&min=480&tilt=0&kind=4&off=0&ramp=0&gid=2").out == OK, "Schedule 2 in slot 2, from an app that sends no held values");
  CHECK(send(o, "/api/sched?i=2&on=0&days=127&mask=0&min=480&tilt=0&kind=0&off=0&ramp=0&gid=0&wgid=1&wmask=1").out == refused &&
            sx.x[2].gid == 2 && cfg.sched[2].mask == 1, "a clear that expects Schedule 1, sent when the slot holds 2: refused, 2 still there");
  CHECK(w(3, 4, 9, 0, 0) == OK && w(3, 4, 9, 0, 0) == OK && sx.x[3].gid == 9, "the same write sent twice is taken both times");
}

static void testPowerSourceAndPanel() {
  schedStart();
  lockedDo([] { sx.lat = LAT; sx.lon = LON; });
  uint32_t noon = (uint32_t)localAt(2026, 11, 23, 12, 0, 0);
  host::setWallClock(noon);
  lockedDo([] { powered = true; });
  CHECK(!panelSeen() && powerSource() == SRC_UNKNOWN, "by day with input power, no panel seen: not known (the v2.2 board cannot tell)");
  lockedDo([] { lite.pw.lastDark = lite.pw.lastLit = (uint32_t)time(nullptr) - 3600; });
  CHECK(panelSeen() && powerSource() == SRC_UNKNOWN, "a panel seen: panelSeen");
  host::setWallClock(noon + 12 * 3600);
  CHECK(powerSource() == SRC_USB, "input power deep in the night: USB");
  lockedDo([] { powered = false; });
  CHECK(powerSource() == SRC_BATTERY, "no input power: Battery");
  host::setWallClock(noon + 5 * 86400);
  CHECK(!panelSeen(), "a panel last seen over 3 days ago: not seen");
}

// ---- Scenes (scenes.h)
static std::string sceneWrite() {
  std::string s = readFile(wireDir + "/scene_write.txt");
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  return s;
}
static int scenesKept() { int n = 0; for (const SceneSlot &s : scn.s) if (s.gid) n++; return n; }
static void testScenes() {
  motionStart();
  CHECK(scn.magic == SCN_MAGIC && scenesKept() == 0, "scenesBegin on empty flash: none");
  SceneTable other = {};
  other.magic = SCN_MAGIC - 1;
  other.s[0].gid = 9;
  host::putFlashBlob("blinds", "scn", &other, sizeof other);
  motionRestart();
  CHECK(scn.magic == SCN_MAGIC && scenesKept() == 0, "on another magic: none");
  Room r;
  roomStart(r);
  CHECK(send(r.o, sceneWrite()).out == OK && send(r.o, "/api/scene?gid=7&ver=1795300000&name=Morning&sym=sunrise&mask=2&t=0,50,0").out == OK,
        "the two Scenes of scenes.json written");
  std::string want = readFile(wireDir + "/scenes.json");
  while (!want.empty() && (want.back() == '\n' || want.back() == '\r')) want.pop_back();
  CHECK(send(r.o, "/api/scenes").out == want, "/api/scenes: scenes.json byte for byte");
  motionRestart();
  CHECK(send(r.o, "/api/scenes").out == want, "they come back after a restart");
  CHECK(send(r.g, "/api/scene?gid=7&ver=1795300001&name=Early&sym=sun.max&mask=6&t=10,20,30").out == OK && scenesKept() == 2 && scn.s[1].gid == 7 &&
            !strcmp(scn.s[1].name, "Early") && scn.s[1].mask == 6 && scn.s[1].tilt[0] == 0 && scn.s[1].tilt[2] == 30,
        "a Guest writes a Scene: the same gid, the same slot changed, still two");
  CHECK(has(send(r.g, "/api/scenes").out, "\"name\":\"Early\""), "and reads it");
  CHECK(send(r.o, "/api/scene?gid=7&mask=0").out == OK && scenesKept() == 1 && scn.s[1].gid == 0, "mask=0: the Scene gone");
  SceneTable before = scn;
  CHECK(send(r.o, "/api/scene?gid=99&mask=0").out == OK && !memcmp(&scn, &before, sizeof scn), "mask=0 for a gid not there: ok, nothing changed");
  CHECK(send(r.o, "/api/scene?mask=1&name=X").out == refused("no scene id"), "no gid: no scene id");
  CHECK(send(r.o, "/api/scene?gid=100&mask=1&name=").out == OK && !strcmp(scn.s[1].name, "Scene"), "an empty name: Scene");
  std::string longName;
  for (int i = 0; i < 23; i++) longName += "\xC3\xA9";                                  // 46 bytes ...
  longName += "ab";                                                                     // ... then 2 more: 48
  CHECK(send(r.o, "/api/scene?gid=101&mask=1&name=" + pct(longName)).out == OK && strlen(scn.s[2].name) == 47 && scn.s[2].name[46] == 'a',
        "a name over 47 bytes: cut to 47");
  longName = "a" + longName.substr(0, 46);                                              // a, then 23 two-byte letters: 47 bytes, then ab
  longName += "\xC3\xA9";
  CHECK(send(r.o, "/api/scene?gid=102&mask=1&name=" + pct(longName)).out == OK && strlen(scn.s[3].name) == 47 &&
            (unsigned char)scn.s[3].name[46] == 0xA9,
        "a name over 47 bytes ending in a two-byte letter: cut at a whole UTF-8 character");
  for (uint32_t g = 200; scenesKept() < SCENES; g++) send(r.o, "/api/scene?gid=" + std::to_string(g) + "&mask=1");
  CHECK(scenesKept() == 16 && send(r.o, "/api/scene?gid=999&mask=1").out == refused("this controller already has 16 scenes"), "16 Scenes, then a 17th: refused");
  CHECK(send(r.o, "/api/scene?gid=200&mask=0").out == OK && send(r.o, "/api/scene?gid=999&mask=1").out == OK && scenesKept() == 16, "one deleted, then a new one: kept");
}

// ---- the link to the Tilt Hub (hub_link.h), through hubHeard and hubTick, on the fake chip
// A controller let onto the hub: an owner, the hub's key marked, and the link started (hubBegin).
struct Linked { SimPhone o; SimHub hub; };
static void linkStart(Linked &l, bool keyed = true) {
  secStart();
  CHECK(pairFirst(l.o), "an owner pairs");
  if (keyed) CHECK(hubIn(l.o, l.hub), "the hub let in, its key marked");
  hubBegin();
}
static std::string flashNow() {                      // every value in flash, as text: to see that nothing changed
  std::string o;
  for (auto &ns : host::board().flash)
    for (auto &k : ns.second) o += ns.first + "/" + k.first + "=" + hexOf(k.second.bytes.data(), (int)k.second.bytes.size()) + ";";
  return o;
}

static void testHubTime() {
  secStart();
  SimPhone o;
  SimHub hub;
  CHECK(pairFirst(o), "an owner pairs");
  hubBegin();
  long t0 = 1795370000;
  CHECK(hub.timeAnswer(t0) && time(nullptr) < 1700000000 && !hubOk(), "before any hub key is marked: the time is not taken, nothing sent back");
  CHECK(hubIn(o, hub), "the hub let in, its key marked");
  std::string ts = std::to_string(t0), good = hub.proofOf(Proof::HubTime, ts), bent = good;
  bent[3] = bent[3] == '0' ? '1' : '0';
  uint8_t other[4];
  memcpy(other, bootId, 4);
  other[2] ^= 1;
  int before = chip().calls;
  CHECK(hub.timeAnswer(t0, bent) && hub.raw(DG_TIME, "200" + ts).empty() && hub.timeAnswer(t0, proof(hub.link, Proof::HubTime, other, ts)),
        "one character of the proof changed, no proof, a proof for another boot id: nothing sent back");
  CHECK(time(nullptr) < 1700000000 && !hubOk() && chip().calls == before, "and no clock change, not the hub");
  uint32_t seq = logSeq;
  CHECK(hub.timeAnswer(t0) && time(nullptr) == t0 && hubOk() && has(logFrom(seq), "time set by the Tilt Hub"), "a good proof: the clock set, logged, the hub heard");
  CHECK(has(logFrom(seq), "first proven message from the hub ('s')"), "the first proven message, logged");
  tick();
  std::vector<Sent> p = sentOf(DG_PUSH);
  CHECK(!p.empty() && sameAddr(p.back().to, hub.at), "pushes go to the hub's address from then on");
  host::advanceMs(10000);
  long now = time(nullptr);
  seq = logSeq;
  hub.timeAnswer(now + 2);
  CHECK(time(nullptr) == now && !has(logFrom(seq), "time set"), "a time 2 s off is left alone");
  hub.timeAnswer(now + 5);                           // a newer one, 3 s off from the one before
  hub.timeAnswer(now + 8);
  CHECK(time(nullptr) == now + 5 + 3 && count(logFrom(seq), "time set") == 2, "3 s off: set");
  host::setWallClock(now + 100);
  hub.timeAnswer(now + 8);
  CHECK(time(nullptr) == now + 100, "the same good time answer again: not taken");
  hub.timeAnswer(now + 7);
  CHECK(time(nullptr) == now + 100, "an older one after a newer one: not taken (an old time is not taken again)");
  host::setWallClock(0);
  hub.timeAnswer(1600000000);
  CHECK(time(nullptr) < 1700000000, "a time before 2023: refused");
}

static void testHubHello() {
  secStart();
  SimPhone o;
  SimHub anyone;
  anyone.at = addr6(9);
  CHECK(pairFirst(o), "an owner pairs");
  Answer a = anyone.hello();
  CHECK(a.st == 200 && a.out == helloJson(), "a hello from anyone: the hello answer");
  CHECK(hubLinkSeen && !hubOk() && hubWantsStatus && calls("checkInFast") == 1, "Thread to the hub seen, not proven, a status wanted, a fast check-in");
  hubWantsStatus = false;
  host::advanceMs(5000);
  anyone.hello();
  CHECK(calls("checkInFast") == 1 && !hubWantsStatus, "another hello 5 s later: no second check-in, no status asked");
  host::advanceMs(15001);
  anyone.hello();
  CHECK(calls("checkInFast") == 2 && hubWantsStatus, "20 s after the first: both again");

  secStart();
  SimHub hub;
  CHECK(pairFirst(o) && hubIn(o, hub), "an owner, the hub let in");
  int fast = calls("checkInFast");
  a = hub.ask(DG_COMMAND, std::string(40, 'x'));
  CHECK(a.st == 401 && errOf(a.out) == "not paired" && !hubLinkSeen && !hubOk() && calls("checkInFast") == fast, "a bad frame: 401, nothing set, no check-in");
  std::string frame = o.seal("/api/s", bootId);
  a = hub.ask(DG_COMMAND, frame);
  CHECK(a.st == 200 && num(o.open(frame, a.out), "me") == 1, "a sealed command with another phone's key: its answer");
  CHECK(hubLinkSeen && !hubOk() && calls("checkInFast") == fast + 1, "Thread to the hub seen, not the hub");
  a = hub.command("/api/s");
  CHECK(a.st == 200 && num(a.out, "me") == 0 && hubOk(), "a command sealed with the hub's key: its answer, the hub heard");

  secStart();
  int c0 = chip().calls;
  const char never[] = {'S', 'L', 'G', 'P', 'x', 'h', 'b'};
  bool none = true;
  for (char t : never) none = hub.raw(t, "{}").empty() && none;
  char two[2] = {'H', 0};
  char zero[1] = {'H'};
  none = hubHeard(two, 2, hub.at).empty() && hubHeard(zero, 0, hub.at).empty() && none;
  CHECK(none && chip().calls == c0 && !hubLinkSeen && !hubOk() && !hubWantsStatus, "types the hub never sends, 2 bytes, 0 bytes: nothing back, nothing changed");
}

static void testHubJoinAndRecovery() {
  secStart();
  SimPhone o, kid;
  SimHub hub;
  CHECK(pairFirst(o), "an owner pairs");
  host::advanceMs(10001);
  std::string dg = dgEncode(DG_ASK, 7, kid.body("Kid"));
  uint32_t seq = logSeq;
  std::vector<std::string> first = hubHeard(dg.data(), (int)dg.size(), hub.at);
  Answer a = answerOf(first, DG_ASK);
  CHECK(a.st == 200 && num(a.out, "wait") == 1 && kid.finish(a.out) && asksWaiting() == 1, "a Join request through the hub: the waiting answer");
  CHECK(send(o, "/api/keys").out.find("\"code\":\"" + kid.code() + "\"") != std::string::npos, "with its code");
  CHECK(calls("checkInFast") == 1, "and a fast check-in");
  host::advanceMs(20000);
  CHECK(hubHeard(dg.data(), (int)dg.size(), hub.at) == first && count(logFrom(seq), "asked to join") == 1 && asksWaiting() == 1,
        "the same datagram again within 30 s: the same answer, no second request");
  host::advanceMs(10001);
  std::vector<std::string> later = hubHeard(dg.data(), (int)dg.size(), hub.at);
  CHECK(!later.empty() && later != first, "after 30 s it is handled again");

  SimPhone r;
  recoverSetUp(o);
  CHECK(hub.ask(DG_RECOVER_STATE, "").out == "{\"on\":0,\"step\":0,\"left\":0}" && calls("checkInFast") == 0, "Recovery's progress with none on: off, no fast check-in");
  dg = dgEncode(DG_RECOVER, 9, r.body("Lost"));
  first = hubHeard(dg.data(), (int)dg.size(), hub.at);
  a = answerOf(first, DG_RECOVER);
  CHECK(a.st == 200 && num(a.out, "recover") == 1 && jsonStr(a.out, "blindName") == "Blind 2" && r.finish(a.out), "a Recovery through the hub: people.h's answer");
  CHECK(calls("checkInFast") == 1 && hubHeard(dg.data(), (int)dg.size(), hub.at) == first, "a fast check-in; sent again: the same answer");
  a = hub.ask(DG_RECOVER_STATE, "");
  CHECK(a.st == 200 && a.out == recoverStateJson() && num(a.out, "on") == 1 && calls("checkInFast") == 2, "its progress while it is on: a fast check-in each");
}

static void testHubPushes() {
  Linked l;
  secStart();
  hubBegin();
  tick();
  std::vector<Sent> p = sentOf(DG_PUSH);
  CHECK(p.size() == 1 && everyoneAddr(p[0].to) && p[0].dg.compare(0, 3, "S00") == 0, "the first tick on the network: one push, to everyone");
  std::string j = p[0].dg.substr(3);
  CHECK(j.find('\n') == std::string::npos, "no hub key yet: no proof");
  CHECK(jsonStr(j, "id") == ctrlId() && jsonStr(j, "name") == "Blinds" && jsonStr(j, "fw") == FW_VERSION && jsonStr(j, "boot") == hexOf(bootId, 4),
        "the id, name, firmware and boot id");
  CHECK(num(j, "bn") == 1 && num(j, "sep") == 0 && num(j, "pct") == battPercent(3.9f) && num(j, "low") == 0 && num(j, "chg") == 0 && num(j, "src") == SRC_BATTERY &&
            num(j, "closeUp") == 1 && num(j, "mv") == -1 && num(j, "own") == 0,
        "the start count, the layout, the battery, the Power source, the close direction, no move, not owned");
  std::vector<std::string> bl = items(rawOf(j, "b"));
  CHECK(bl.size() == 3 && jsonStr(bl[1], "n") == "Blind 2" && num(bl[1], "ok") == 0 && rawOf(bl[1], "t") == "null" && num(bl[1], "st") == 0, "a row per blind");
  ticks(4);
  CHECK(sentOf(DG_PUSH).size() == 1, "no change: none for 4 s");
  ticks(1);
  CHECK(sentOf(DG_PUSH).size() == 2, "the next after 5 s with no hub");
  CHECK(pairFirst(l.o) && hubIn(l.o, l.hub) && l.hub.command("/api/s").st == 200 && hubOk(), "the hub heard");
  tick();
  size_t n = sentOf(DG_PUSH).size();
  uint32_t from = millis();
  while (sentOf(DG_PUSH).size() == n && millis() - from < 700000) ticks(1);
  CHECK(millis() - from == 600000, "with the hub there: the next after 10 minutes");
  host::advanceMs(30000);
  l.hub.hello();
  n = sentOf(DG_PUSH).size();
  tick();
  CHECK(sentOf(DG_PUSH).size() == n + 1, "at once after a hello");

  blind(0, 290);
  tick();
  n = sentOf(DG_PUSH).size();
  tiltTo(0, -50);
  tick();
  CHECK(sentOf(DG_PUSH).size() == n + 1 && num(sentOf(DG_PUSH).back().dg.substr(3), "mv") == 0, "a blind moves: a push");
  endsBy(60000);
  tick();
  n = sentOf(DG_PUSH).size();
  lockedDo([] { strlcpy(cfg.name, "Den", sizeof cfg.name); });
  tick();
  CHECK(sentOf(DG_PUSH).size() == n + 1 && jsonStr(sentOf(DG_PUSH).back().dg.substr(3), "name") == "Den", "a name changes: a push");
  int p0 = battPercent(vbatRest);
  float v2 = vbatRest, v3 = vbatRest;
  for (float v = vbatRest; v > 3.0f; v -= 0.001f) {
    if (battPercent(v) == p0 - 2 && v2 == vbatRest) v2 = v;
    if (battPercent(v) == p0 - 3) { v3 = v; break; }
  }
  n = sentOf(DG_PUSH).size();
  lockedDo([&] { vbatRest = v2; });
  tick();
  CHECK(v2 < 3.9f && sentOf(DG_PUSH).size() == n, "the battery percent moves by 2: no push");
  lockedDo([&] { vbatRest = v3; });
  tick();
  CHECK(v3 != 3.9f && sentOf(DG_PUSH).size() == n + 1 && num(sentOf(DG_PUSH).back().dg.substr(3), "pct") == p0 - 3, "by 3: a push with the new percent");
}

static void testHubPushProofs() {
  Linked l;
  linkStart(l);
  ticks(1);
  ticks(5);
  std::vector<Sent> p = sentOf(DG_PUSH);
  CHECK(p.size() == 2, "two pushes");
  PushIn a = pushParse(p[0].dg.substr(3)), b = pushParse(p[1].dg.substr(3));
  CHECK(a.n && b.n == a.n + 1 && b.mac.size() == 32 && p[1].dg == "S00" + b.json + "\n" + std::to_string(b.n) + "." + b.mac && b.json.back() == '}',
        "with the hub's key: \\n count . proof after the JSON, the count one higher each push");
  CHECK(proofOk(l.hub.link, Proof::CtlPush, bootId, a.json + std::to_string(a.n), a.mac) && proofOk(l.hub.link, Proof::CtlPush, bootId, b.json + std::to_string(b.n), b.mac),
        "each proof good by the link key");
  CHECK(l.hub.take(p[0].dg) == PushVerdict::Take && l.hub.take(p[1].dg) == PushVerdict::Take, "the hub's rule: each new push taken");
  CHECK(l.hub.take(p[0].dg) == PushVerdict::Refuse, "an earlier one sent again: refused");
  std::string old = p[1].dg;
  motionRestart();
  hubBegin();
  ticks(1);
  p = sentOf(DG_PUSH);
  PushIn c = pushParse(p[0].dg.substr(3));
  CHECK(p.size() == 1 && num(c.json, "bn") == num(a.json, "bn") + 1 && c.n == 1, "after a restart: the start count one higher, the push count from 1");
  CHECK(l.hub.take(p[0].dg) == PushVerdict::Take, "and the first push taken");
  CHECK(l.hub.take(old) == PushVerdict::Refuse, "a push recorded before the restart: refused (an old push is not taken again)");

  chip().sendErr = ENETUNREACH;
  uint32_t seq = logSeq;
  ticks(60);
  char want[60];
  snprintf(want, sizeof want, "status to hub not sent (errno %d)", ENETUNREACH);
  CHECK(count(logFrom(seq), want) == 3, "a send that fails: logged three times at most");
}

static void testHubWhere() {
  secStart();
  hubBegin();
  tick();
  CHECK(everyoneAddr(sentOf(DG_PUSH).back().to) && everyoneAddr(sentOf(DG_LOG).back().to), "before any hello: pushes and log lines to everyone");
  SimHub hello;
  hello.at = addr6(5);
  hello.hello();
  ticks(1);
  CHECK(sameAddr(sentOf(DG_PUSH).back().to, hello.at), "after a hello: to where it came from");
  host::advanceMs(1198000);
  tick();
  CHECK(sameAddr(sentOf(DG_PUSH).back().to, hello.at), "for 20 minutes");
  host::advanceMs(6000);
  hubWantsStatus = true;                           // a push due (no answer: 10 minutes apart by now)
  tick();
  CHECK(everyoneAddr(sentOf(DG_PUSH).back().to), "then to everyone again");

  Linked l;
  linkStart(l);
  l.hub.hello(&hello.at);
  CHECK(l.hub.command("/api/s").st == 200, "a hello from one address, then a proven message from the hub's");
  tick();
  CHECK(sameAddr(sentOf(DG_PUSH).back().to, l.hub.at) && sameAddr(sentOf(DG_LOG).back().to, l.hub.at), "pushes and log lines to the hub's address");
  host::advanceMs(1199000);
  tick();
  CHECK(sameAddr(sentOf(DG_PUSH).back().to, l.hub.at), "for 20 minutes");
  host::advanceMs(6000);
  tick();
  CHECK(everyoneAddr(sentOf(DG_PUSH).back().to), "then back to everyone");

  secStart();
  hubBegin();
  for (int i = 0; i < 5; i++) event("early %d", i);
  uint32_t first = logSeq;
  tick();
  std::vector<Sent> lines = sentOf(DG_LOG);
  bool inOrder = lines.size() == 3;
  for (size_t k = 0; inOrder && k < 3; k++) inOrder = lines[k].dg == "L00" + std::string(logLines[k % LOG_N].c_str());
  CHECK(first == 5 && inOrder && has(lines[0].dg, "early 0") && has(lines[2].dg, "early 2"), "log lines: three a tick, oldest first, L00 and the line");
  for (int i = 0; i < 70; i++) event("line %d", i);
  chip().sent.clear();
  tick();
  lines = sentOf(DG_LOG);
  uint32_t from = logSeq - LOG_N;
  CHECK(lines.size() == 3 && lines[0].dg == "L00" + std::string(logLines[from % LOG_N].c_str()), "after more than 60 unsent lines: only the newest 60, from the oldest of them");
}

static void testHubTick() {
  secStart();
  ticks(100);
  CHECK(chip().calls == 0, "before hubBegin(): no call on the chip at all");
  hubBegin();
  CHECK(calls("listen") == 1 && calls("join") == 0 && (host::flashBlob("blinds", "bootn") == std::vector<uint8_t>{1, 0, 0, 0}), "hubBegin: listen once, no network saved: no join, the start count 1");
  saveNet();
  motionRestart();
  hubBegin();
  CHECK(calls("listen") == 1 && calls("join") == 1 && chip().joinedDs == strOf(NET) && (host::flashBlob("blinds", "bootn") == std::vector<uint8_t>{2, 0, 0, 0}),
        "the next start: the start count 2, the saved network joined");

  uint32_t seq = logSeq;
  tick();
  tick();
  chip().th.role = 3;
  tick();
  tick();
  chip().th.role = 9;
  tick();
  CHECK(count(logFrom(seq), "Thread: joined (child)") == 1 && count(logFrom(seq), "Thread: router") == 1 && count(logFrom(seq), "Thread: ?") == 1,
        "a role change is logged once, by name");

  chip().th.role = 1;
  chip().sent.clear();
  int joins = calls("join");
  ticks(150);
  CHECK(calls("join") == joins && chip().sent.empty(), "off the network: no push, no log line, and the network not joined again (the search: testHubSearch)");

  Linked l;
  linkStart(l);
  saveNet();
  homes = 1;
  seq = logSeq;
  CHECK(l.hub.command("/api/s").st == 200, "in a Matter home, the hub heard");
  joins = calls("join");
  tick();
  CHECK(calls("leaveHomes") == 1 && has(logFrom(seq), "left the home (the Tilt Hub shows these blinds now)"), "the homes left, logged");
  ticks(2);
  CHECK(calls("join") == joins, "the network not joined yet");
  ticks(1);
  CHECK(calls("join") == joins + 1, "joined again 3 s later");
  ticks(20);
  CHECK(calls("leaveHomes") == 1 && calls("join") == joins + 1, "never a second time");

  secStart();
  hubBegin();
  ticks(59);
  CHECK(calls("openCommissioning") == 0, "not owned, no hub: no window in the first minute");
  ticks(2);
  CHECK(calls("openCommissioning") == 1, "then commissioning opened");
  ticks(30);
  CHECK(calls("openCommissioning") == 1, "not again within a minute");
  ticks(31);
  CHECK(calls("openCommissioning") == 2 && calls("closeCommissioning") == 0, "once a minute");
  SimPhone o;
  SimHub hub;
  CHECK(pairFirst(o) && hubIn(o, hub) && hub.command("/api/s").st == 200, "an owner, the hub heard");
  tick();
  CHECK(calls("closeCommissioning") == 1, "with the hub heard: commissioning closed");
  ticks(60);
  CHECK(calls("closeCommissioning") == 1, "not again within a minute");
  ticks(2);
  CHECK(calls("closeCommissioning") == 2 && calls("openCommissioning") == 2, "once a minute, never opened again");
}

// ---- Searching (hub_search.h, through hubTick): the hub lost, Thread off between tries
static const uint32_t MIN_MS = 60000;
static uint32_t searchT0;                            // when the link started (the loss of the hub)
static void searchStart(bool blinds = false) {       // a network saved, the link started, Thread detached
  if (blinds) schedStart(); else secStart();
  saveNet();
  hubBegin();
  searchT0 = millis();
  chip().th.role = 1;
}
static void testHubSearch() {
  searchStart();
  uint32_t seq = logSeq;
  int joins = calls("join");
  ticks(119);
  CHECK(calls("join") == joins && calls("threadOn(true)") == 0 && calls("threadOn(false)") == 0, "detached, a network saved: for 2 minutes no join and Thread left alone");
  ticks(1);
  CHECK(calls("threadOn(false)") == 1 && chip().offAt[0] - searchT0 == 2 * MIN_MS && count(logFrom(seq), "Thread: searching every 1 min") == 1,
        "at 2:00: Thread off once, and \"Thread: searching every 1 min\"");
  while (millis() - searchT0 < 60 * MIN_MS) ticks(1);
  std::vector<uint32_t> on, want = {3 * MIN_MS, 4 * MIN_MS, 5 * MIN_MS, 10 * MIN_MS, 15 * MIN_MS, 20 * MIN_MS, 35 * MIN_MS, 50 * MIN_MS};
  for (uint32_t t : chip().onAt) on.push_back(t - searchT0);
  CHECK(on == want, "an hour detached: Thread on at 3, 4, 5, 10, 15, 20, 35 and 50 minutes");
  bool eachOff = chip().offAt.size() == 1 + want.size();
  for (size_t k = 0; eachOff && k < want.size(); k++) eachOff = chip().offAt[k + 1] - chip().onAt[k] == SEARCH_TRY_MS;
  CHECK(eachOff, "each try: Thread off again 8 s later");
  std::string l = logFrom(seq);
  CHECK(count(l, "Thread: searching every 1 min") == 1 && count(l, "Thread: searching every 5 min") == 1 && count(l, "Thread: searching every 15 min") == 1,
        "one line for each step");
  CHECK(count(l, "Thread: detached") == 1 && !has(l, "Thread: off") && calls("join") == joins, "one \"Thread: detached\", no line per try, no join");

  while (calls("threadOn(true)") == (int)want.size()) ticks(1);   // the try at 65:00
  chip().th.role = HUB_ROLE_CHILD;
  chip().sent.clear();
  int offs = calls("threadOn(false)");
  seq = logSeq;
  ticks(1);
  CHECK(has(logFrom(seq), "Thread: joined (child)") && sentOf(DG_PUSH).size() == 1, "joined during a try: logged, and a push at the next tick");
  ticks(30);
  CHECK(calls("threadOn(false)") == offs && !has(logFrom(seq), "searching"), "no Thread off after it");
  chip().th.role = 1;
  seq = logSeq;
  ticks(120);                                      // the loss is seen at the first of these ticks
  CHECK(calls("threadOn(false)") == offs && count(logFrom(seq), "Thread: detached") == 1, "the next loss: \"Thread: detached\", 2 eager minutes again");
  ticks(1);
  CHECK(calls("threadOn(false)") == offs + 1 && count(logFrom(seq), "Thread: searching every 1 min") == 1, "then Thread off, every 1 min");

  secStart();
  hubBegin();
  chip().th.role = 1;
  seq = logSeq;
  ticks(3600);
  CHECK(calls("threadOn(true)") + calls("threadOn(false)") == 0 && !has(logFrom(seq), "searching"), "detached with no network saved, for an hour: Thread left alone, no searching line");

  Room r;
  roomStart(r);
  saveNet();
  hubBegin();
  chip().th.role = 1;
  ticks(25 * 60);
  joins = calls("join");
  offs = calls("threadOn(false)");
  std::string other = NET;
  other.back() = other.back() == '3' ? '4' : '3';
  CHECK(send(r.o, "/api/hubjoin?ds=" + other).out == OK && calls("join") == joins + 1 && chip().joinedDs == strOf(other),
        "searching, /api/hubjoin with a new network: joined");
  ticks(119);
  CHECK(calls("threadOn(false)") == offs, "and no Thread off for the next 2 minutes");
  ticks(1);
  CHECK(calls("threadOn(false)") == offs + 1, "then off, the new network searched for every 1 min");
}

// The 15-minute step (Thread off between the tries at 20:00 and 35:00), every blind read once by the look-round.
static void searchAt15(bool follow) {
  searchStart(true);
  syncMode = follow;
  seconds(25 * 60);
  lastWeb = millis();
  run(3500);
  lastWeb = 0;
}
static void testHubSearchWakes() {
  searchAt15(false);
  host::setWallClock(localAt(2026, 11, 23, 6, 59, 59));
  putSched(0, 1, 127, 0x01, 420, -50);
  int n = calls("threadOn(true)");
  seconds(1, true);
  CHECK(targetIs(0, -50) && calls("threadOn(true)") == n, "searching, a Schedule starts a move");
  seconds(1, true);
  CHECK(calls("threadOn(true)") == n + 1, "Thread on at the next tick");
  endsBy(60000);

  searchAt15(false);
  n = calls("threadOn(true)");
  lockedDo([] { powered = true; vin = 4.25f; });
  uint32_t t = millis();
  seconds(2);
  CHECK(calls("threadOn(true)") == n + 1 && chip().onAt.back() - t == 2000, "input power connects: Thread on at the tick after");

  searchAt15(true);
  n = calls("threadOn(true)");
  host::turnByHand(0, -27);
  CHECK(runUntil([] { return sensorPort == 0; }, 5000) && calls("threadOn(true)") == n, "Follow on, a blind turned by hand: seen at the look-round");
  t = millis();
  seconds(1, true);
  CHECK(calls("threadOn(true)") == n + 1 && chip().onAt.back() - t <= 1000, "Thread on within a second");

  searchAt15(false);
  n = calls("threadOn(true)");
  host::turnByHand(0, -27);
  seconds(62, true);
  CHECK(calls("threadOn(true)") == n + 1 && !moving(), "Follow off, a blind turned by hand: Thread on after the next look-round, nothing moves");
}

// Child, but the hub never answers: the status push slows down the same way, never under the normal 10 minutes.
static void testHubPushPace() {
  secStart();
  hubBegin();
  std::vector<uint32_t> at;
  size_t n = 0;
  uint32_t t0 = millis();
  while (millis() - t0 < 60 * MIN_MS) {
    ticks(1);
    size_t k = sentOf(DG_PUSH).size();
    if (k != n) { at.push_back(millis()); n = k; }
  }
  std::vector<uint32_t> gaps;
  for (size_t k = 1; k < at.size(); k++) gaps.push_back(at[k] - at[k - 1]);
  bool fast = gaps.size() > 32, steps = fast, capped = fast;
  for (size_t k = 0; fast && k < 24; k++) fast = gaps[k] == 5000;
  for (size_t k = 24; steps && k < 30; k++) steps = gaps[k] == (k < 27 ? MIN_MS : 5 * MIN_MS);
  for (size_t k = 30; capped && k < gaps.size(); k++) capped = gaps[k] == 10 * MIN_MS;
  CHECK(fast, "no answer: pushes 5 s apart for 2 minutes");
  CHECK(steps, "then 1 minute apart three times, 5 minutes three times");
  CHECK(capped, "then every 10 minutes, never more");
  n = sentOf(DG_PUSH).size();
  host::advanceMs(1000);
  SimHub h;
  h.hello();
  tick();
  CHECK(sentOf(DG_PUSH).size() == n + 1, "a hello from the hub: a push at once");
  ticks(1);
  lockedDo([] { strlcpy(cfg.name, "Den", sizeof cfg.name); });
  tick();
  CHECK(sentOf(DG_PUSH).size() == n + 2, "a changed status: a push at once");
  chip().th.role = 1;
  ticks(1);
  chip().th.role = HUB_ROLE_CHILD;
  n = sentOf(DG_PUSH).size();
  ticks(5);
  CHECK(sentOf(DG_PUSH).size() == n + 1, "joined again: 5 s apart again");
}

// New firmware on trial with the hub gone: the search's tries fall inside the 5 minutes, and it still goes back.
static void testHubSearchTrial() {
  trialStart();
  saveNet();
  hubBegin();
  chip().th.role = 1;
  host::slots().otherHasFirmware = true;
  seconds(298);
  CHECK(otaPending && calls("threadOn(true)") == 2, "on trial, the hub gone: tries at 3:00 and 4:00, still on trial");
  CHECK(seconds(5) && host::slots().state == host::SLOT_GONE_BACK, "and back to the firmware before at 5 minutes");
  host::slots().otherHasFirmware = false;
}

static void testHubThreadFacts() {
  secStart();
  chip().th = {3, 25, -48, 0x6c00};
  CHECK(hubThreadJson() == "{\"role\":3,\"ch\":25,\"parentRssi\":-48,\"rloc\":27648,\"hub\":0}", "hubThreadJson: the chip's role, channel, RSSI and RLOC, hub 0");
  SimPhone o;
  SimHub hub;
  CHECK(pairFirst(o) && hubIn(o, hub) && hub.command("/api/s").st == 200, "the hub heard");
  CHECK(hubThreadJson() == "{\"role\":3,\"ch\":25,\"parentRssi\":-48,\"rloc\":27648,\"hub\":1}", "hub 1");
}

// A firmware file through the hub: image | signature (64) | "TILTSIG1", the image's hash and signature wire/fw_sig.json's.
static std::string fwFile(const std::vector<uint8_t> &sig) {
  std::string f;
  for (int i = 0; i < 300; i++) f += (char)(i * 7);
  return f + std::string(sig.begin(), sig.end()) + "TILTSIG1";
}
static Answer sendFile(SimHub &hub, const std::string &f) {
  for (size_t off = 0; off < f.size(); off += 100) {
    Answer a = hub.piece((uint32_t)off, f.substr(off, 100));
    if (a.st != 200) return a;
  }
  return hub.end();
}
static void testHubUpdate() {
  std::string v = readFile(wireDir + "/fw_sig.json");
  std::vector<uint8_t> hash = bytesOf(linkJsonStr(v, "hash")), sig = bytesOf(linkJsonStr(v, "sig"));
  Linked l;
  linkStart(l, false);
  host::setWallClock(1795370000);
  long ep = 1795370000;
  auto spec = [&](size_t size) { return std::to_string(size) + "@" + std::to_string(++ep); };
  std::string f = fwFile(sig);
  CHECK(send(l.o, "/api/otaopen").out == OK, "the owner allows updates");
  CHECK(l.hub.begin(spec(f.size()), std::string(32, 'a')).out == "{\"err\":\"not from the Tilt Hub\"}", "before a hub key: 403 not from the Tilt Hub");
  CHECK(hubIn(l.o, l.hub), "the hub let in, its key marked");
  std::string sp = spec(f.size()), bent = l.hub.proofOf(Proof::HubOta, sp);
  bent[0] = bent[0] == 'a' ? 'b' : 'a';
  Answer a = l.hub.begin(sp, bent), b = l.hub.ask(DG_BEGIN, spec(f.size()));
  CHECK(a.st == 403 && errOf(a.out) == "not from the Tilt Hub" && b.st == 403 && errOf(b.out) == "not from the Tilt Hub", "a bad proof, no proof: 403 not from the Tilt Hub");
  CHECK(!hubOtaRx.going() && !hubOk() && !chip().radioOn, "nothing opened");

  blind(0, 290);
  tiltTo(0, -50);
  a = l.hub.begin(spec(f.size()));
  CHECK(a.st == 200 && a.out == "0", "a begin with the hub's proof, inside the owner's 5 minutes: 200");
  CHECK(!moving() && chip().radioOn && calls("listenAlways") == 1 && hubOk(), "the blinds stopped, the radio on, the hub heard");
  SimHub other;
  other.at = addr6(7);
  CHECK(l.hub.piece(0, f.substr(0, 100), &other.at).st == 409 && l.hub.end(&other.at).st == 409, "a piece and the end from another address: 409");
  memcpy(chip().sink.sha, hash.data(), 32);
  std::string badSig = fwFile(sig);
  badSig[300 + 5] ^= 1;
  a = sendFile(l.hub, badSig);
  CHECK(a.st == 403 && errOf(a.out) == "the file's signature is not valid" && !host::slots().bootOther && !restartSoon, "one byte of the signature changed: 403, nothing set");
  CHECK(l.hub.piece(0, "abcde").st == 409, "a piece with no update going: 409");

  CHECK(l.hub.begin(spec(f.size())).st == 200, "another begin");
  a = sendFile(l.hub, f);
  CHECK(a.st == 200 && a.out == "{\"ok\":1}" && chip().sink.written == f.substr(0, 300), "the whole file, fw_sig.json's hash and signature: 200");
  CHECK(host::slots().bootOther && restartSoon && !chip().radioOn, "the other slot set to start, a restart soon, the radio back to sleeping");
  Answer again = l.hub.end();
  CHECK(again.st == 200 && again.out == a.out, "the end sent again after it finished: the same answer");
  restartSoon = false;
  host::slots().bootOther = false;

  host::advanceMs(1000);
  CHECK(l.hub.begin(spec(f.size())).st == 200 && l.hub.piece(0, f.substr(0, 100)).st == 200 && hubOtaBusy(), "a begin and a piece");
  uint32_t seq = logSeq;
  host::advanceMs(30001);
  tick();
  CHECK(hubOtaRx.going() && chip().radioOn, "nothing for 30 s: still open until the hub task looks");
  hubHeard(nullptr, 0, l.hub.at);
  CHECK(!hubOtaRx.going() && !hubOtaBusy() && !chip().radioOn && has(logFrom(seq), "update through the hub stopped (nothing came for 30 s)"),
        "stopped at the next hubHeard: the radio back to sleeping, the log line");

  Linked m;
  linkStart(m);
  host::setWallClock(1795370000);
  a = m.hub.begin(std::to_string(f.size()) + "@1795370001");
  CHECK(a.st == 403 && errOf(a.out).rfind("updates are locked", 0) == 0 && !hubOtaRx.going(), "a good proof but no window: 403 updates are locked, nothing opened");
  CHECK(send(m.o, "/api/otaopen").out == OK, "the owner allows updates");
  host::advanceMs(OTA_WINDOW_MS + 1000);
  a = m.hub.begin(std::to_string(f.size()) + "@1795370400");
  CHECK(a.st == 403 && errOf(a.out).rfind("updates are locked", 0) == 0 && !hubOtaRx.going(), "5 minutes and 1 s after /api/otaopen: updates are locked");
}

// ---- the eight commands of the hub link
static void testHomeCommand() {
  Room r;
  roomStart(r);
  CHECK(send(r.o, "/api/home?b=0&lift=5000").out == OK && movingPort(0) && near(bs[0].target, tiltOfHomeLift(5000, cfg.closeUp), 0.01) && !movingPort(1),
        "/api/home for one blind: it moves to the tilt for that lift");
  endsBy(60000);
  CHECK(send(r.g, "/api/home?b=all&lift=10000").out == OK && near(bs[0].target, 100, 0.01) && near(bs[1].target, 100, 0.01) && near(bs[2].target, 100, 0.01),
        "all blinds, as a Guest (the hub): closed");
  endsBy(60000);
  CHECK(send(r.o, "/api/home?lift=0").out == OK && near(bs[0].target, 0, 0.01), "no b: all blinds");
  endsBy(60000);
  CHECK(send(r.o, "/api/home?b=1&lift=10001").out == refused("bad tilt") && noMotorOn(), "a bad lift: bad tilt");
  lockedDo([] { vbatRest = 3.30f; });
  CHECK(send(r.o, "/api/home?b=1&lift=3000").out == refused("battery too low") && noMotorOn(), "under the Motor cut-off: refused with the reason");
  lockedDo([] { vbatRest = 3.9f; });
}

static void testHubNetwork() {
  Room r;
  roomStart(r);
  CHECK(!hubJoined() && send(r.o, "/api/hubnet").out == refused("no Tilt Hub network"), "no network saved: not joined, /api/hubnet fails");
  uint32_t seq = logSeq;
  CHECK(send(r.o, std::string("/api/hubjoin?ds=") + NET).out == OK, "/api/hubjoin with a good network: ok");
  CHECK(host::flashBlob("blinds", "hubds") == bytesOf(NET) && calls("join") == 1 && chip().joinedDs == strOf(NET) && has(logFrom(seq), "Tilt Hub network saved"),
        "it is saved and joined");
  CHECK(hubJoined(), "hubJoined() follows");
  CHECK(jsonStr(send(r.o, "/api/hubnet").out, "ds") == NET, "/api/hubnet gives it back");
  std::string flash = flashNow();
  std::string upper = NET;
  for (char &ch : upper) ch = (char)toupper((unsigned char)ch);
  const std::string bad[] = {std::string(38, 'a'), std::string(510, 'a'), std::string(41, 'a'), std::string(40, 'g'), upper};
  bool all = true;
  for (const std::string &b : bad) all = send(r.o, "/api/hubjoin?ds=" + b).out == refused("bad network") && all;
  CHECK(all && flashNow() == flash && calls("join") == 1, "too short, too long, odd, not hex, upper case: bad network, nothing saved");
}

// ---- an id has one spelling (#349): an Owner's phone that names a phone any other way is answered "bad id"
static void testStrictIds() {
  Room r;
  roomStart(r);
  SimPhone w;
  CHECK(askJoin(w, "Wes"), "a phone waits");
  auto upper = [](std::string s) { for (char &ch : s) ch = (char)toupper((unsigned char)ch); return s; };
  auto plus = [](std::string s) { return "+" + s.substr(1); };
  auto space = [](std::string s) { return "%20" + s.substr(1); };
  const std::string g = r.g.cidHex(), wh = w.cidHex();
  CHECK(upper(g) != g && upper(wh) != wh, "both ids have a letter, so upper case is another spelling");
  const std::string k0((const char *)keys, sizeof keys), f0 = flashNow();
  bool all = true;
  for (auto spell : {+upper, +plus, +space})
    for (const std::string &cmd : {"/api/revoke?cid=" + spell(g), "/api/keyname?name=X&cid=" + spell(g), "/api/approve?ok=1&cid=" + spell(wh),
                                   "/api/makeowner?on=1&cid=" + spell(g), "/api/hubkey?cid=" + spell(g)}) {
      std::string out = send(r.o, cmd).out;
      if (out != refused("bad id")) { all = false; printf("  %s: %s\n", cmd.c_str(), out.c_str()); }
    }
  CHECK(all, "each command, each other spelling: bad id");
  CHECK(std::string((const char *)keys, sizeof keys) == k0 && flashNow() == f0, "no key changed, nothing saved");
  CHECK(send(r.o, "/api/approve?ok=1&cid=" + wh).out == OK && keys[slotOf(w)].used == 1, "the same, written as ids are: done");
}

static void testHubKeyCommand() {
  Room r;
  roomStart(r);
  SimPhone w;
  CHECK(askJoin(w, "Kid"), "a phone asks to join");
  std::string flash = flashNow();
  CHECK(send(r.o, "/api/hubkey?cid=0011223344556677").out == refused("no such key") && send(r.o, "/api/hubkey?cid=" + w.cidHex()).out == refused("no such key") &&
            send(r.o, "/api/hubkey?cid=xyz").out == refused("bad id"),
        "an unknown id, a Join request's id, bad hex: refused");
  CHECK(!hubKeySet && hubSlot() < 0 && flashNow() == flash && hubMac("x") == "", "and nothing changed");
  uint32_t seq = logSeq;
  CHECK(send(r.o, "/api/hubkey?cid=" + r.g.cidHex()).out == OK && hubSlot() == slotOf(r.g) && has(logFrom(seq), "Tilt Hub key marked"), "a paired phone's id: marked");
  CHECK(host::flashBlob("blinds", "hubkey") == std::vector<uint8_t>(r.g.cid, r.g.cid + 8) && hubMac("x").size() == 32, "kept in flash, and proofs start");
}

static void testBackupRestore() {
  Room r;
  roomStart(r);
  SimPhone o2;
  const char *sets[] = {"name&v=Den", "closeUp&v=0", "par&v=0", "tz&v=MST7&n=America%2FDenver", "b1.speed&v=70", "b2.name&v=Right", "b0.fav&v=-20",
                        "tune.grace&v=4000", "tune.max&v=90", "hksep&v=1", "loc&v=41.88%2C-87.63"};
  bool ok = true;
  for (const char *k : sets) ok = send(r.o, std::string("/api/set?k=") + k).out == OK && ok;
  ok = send(r.o, "/api/sched?i=3&on=1&days=62&mask=5&min=420&tilt=-40&kind=3&off=10&ramp=5&gid=77").out == OK && ok;
  restartSoon = false;
  lockedDo([] { strlcpy(cfg.ssid, "HomeNet", sizeof cfg.ssid); strlcpy(cfg.pass, "hunter22", sizeof cfg.pass); syncMode = 1; pwmSaved = 5; });
  CHECK(ok, "a board with other settings, a Schedule, tuning and switches");
  Answer b = send(r.o, "/api/backup");
  std::string d = jsonStr(b.out, "d"), cv = rawOf(b.out, "cv");
  CHECK(num(b.out, "ok") == 1 && !cv.empty() && cv.find_first_not_of("0123456789") == std::string::npos, "/api/backup: cv a number, as the hub reads it");
  CHECK(d.size() % 2 == 0 && d.size() / 2 <= 2048 && strOf(d).compare(0, 3, "TB1") == 0, "d: hex, under 2048 bytes, as the hub reads it");
  CHECK(strOf(d).find("HomeNet") == std::string::npos && strOf(d).find("hunter22") == std::string::npos, "no Wi-Fi fields in the blob");
  Settings want = cfg;
  memset(want.ssid, 0, sizeof want.ssid); memset(want.pass, 0, sizeof want.pass);
  Tune wantT = tune;
  SchedExtra wantX = sx;
  uint8_t sw[4] = {syncMode, parMode, hkSeparate, pwmSaved};
  CHECK(send(r.o, "/api/reset?what=all").out == OK, "then everything reset");
  lockedDo([] { tune.graceMs = 1; syncMode = 0; parMode = 1; hkSeparate = 0; pwmSaved = 0; memset(&sx, 0, sizeof sx); });
  bool pieces = true;
  for (size_t o = 0; o < d.size(); o += 600) {
    bool last = o + 600 >= d.size();
    pieces = send(r.o, "/api/restore?o=" + std::to_string(o / 2) + "&d=" + d.substr(o, 600) + (last ? "&end=1" : "")).out == OK && pieces;
  }
  CHECK(pieces && !memcmp(&cfg, &want, sizeof cfg) && !memcmp(&tune, &wantT, sizeof tune) && !memcmp(&sx, &wantX, sizeof sx), "restored in pieces: every setting, Mark, Schedule and tuning value back");
  uint8_t now[4] = {syncMode, parMode, hkSeparate, pwmSaved};
  CHECK(!memcmp(now, sw, 4) && rawOf(send(r.o, "/api/backup").out, "cv") == cv, "the switches back, cv equal");
  motionRestart();
  CHECK(!strcmp(cfg.name, "Den") && tune.graceMs == 4000 && sx.x[3].gid == 77 && hkSeparate == 1 && pwmSaved == 5, "and kept in flash");

  // Refused: nothing changes (settings, tuning, Schedules and flash byte for byte).
  Room q;
  roomStart(q);
  std::string good = jsonStr(send(q.o, "/api/backup").out, "d"), blob = strOf(good);
  auto hexOfS = [](const std::string &s) { return hexOf((const uint8_t *)s.data(), (int)s.size()); };
  auto upperS = [](std::string s) { for (char &ch : s) ch = (char)toupper((unsigned char)ch); return s; };
  std::string magic = blob, size = blob.substr(0, blob.size() - 1), zone = blob;
  magic[2] = '2';
  memset(&zone[9 + offsetof(Settings, tz)], 'x', sizeof cfg.tz);
  Settings c0 = cfg;
  Tune t0 = tune;
  SchedExtra x0 = sx;
  std::string f0 = flashNow();
  struct { std::string cmd, why; } cases[] = {
      {"/api/restore?o=0&end=1&d=" + hexOfS(magic), "not a Tilt backup"},
      {"/api/restore?o=0&end=1&d=" + hexOfS(size), "this backup is from a different firmware"},
      {"/api/restore?o=0&end=1&d=" + hexOfS(zone), "bad time zone"},
      {"/api/restore?o=5&d=00", "pieces out of order"},
      {"/api/restore?o=0&d=zz", "bad piece"},
      {"/api/restore?o=0&d=" + upperS(hexOfS(blob).substr(0, 600)), "bad piece"},
      {"/api/restore?o=0&d=" + std::string(2050 * 2, 'a'), "pieces out of order"}};
  bool all = true;
  for (auto &c : cases) {
    std::string out = send(q.o, c.cmd).out;
    if (out != refused(c.why.c_str())) { all = false; printf("  %s: %s\n", c.cmd.substr(0, 40).c_str(), out.c_str()); }
  }
  CHECK(all && !memcmp(&cfg, &c0, sizeof cfg) && !memcmp(&tune, &t0, sizeof tune) && !memcmp(&sx, &x0, sizeof sx) && flashNow() == f0,
        "a refused backup (wrong magic, wrong size, a bad time zone, pieces out of order, bad hex, upper case, over 2048 bytes): the error, nothing changed");

  // Another Schedule in a slot: that slot's Light trigger latch cleared, the others kept. Names kept as typed, ended.
  Settings named = cfg;
  memset(named.b[1].name, 'y', sizeof named.b[1].name);           // not ended
  strlcpy(named.name, "Caf\xC3\xA9 \"East\"", sizeof named.name);
  SchedExtra other = sx;
  other.x[2].gid = 999;
  other.x[2].kind = 3;
  other.x[4].gid = 6;
  other.x[4].kind = 3;
  std::string in = blob;
  memcpy(&in[9], &named, sizeof named);
  memcpy(&in[9 + sizeof cfg + sizeof tune], &other, sizeof other);
  lockedDo([] { sx.x[2].gid = 5; sx.x[2].kind = 3; sx.x[4].gid = 6; sx.x[4].kind = 3; lite.l[2].day = 20261123; lite.l[4].day = 20261123; });
  CHECK(send(q.o, "/api/restore?o=0&end=1&d=" + hexOfS(in)).out == OK, "a backup with another Schedule in slot 3");
  CHECK(lite.l[2].day == 0 && lite.l[4].day == 20261123, "that slot's Light trigger latch cleared, the others kept");
  CHECK(!strcmp(cfg.name, "Caf\xC3\xA9 \"East\"") && strlen(cfg.b[1].name) == sizeof cfg.b[1].name - 1, "names kept as typed, every string ended");
}

// A restore keeps every value inside the ranges the app's set path allows (logic.h, wire.h slotInRange); a bad place
// refuses the whole backup. F-5: a restored tune can never switch the stall stop off.
static std::string hexOfStr(const std::string &s) { return hexOf((const uint8_t *)s.data(), (int)s.size()); }
static std::string restoreOne(SimPhone &o, const std::string &blob) { return send(o, "/api/restore?o=0&end=1&d=" + hexOfStr(blob)).out; }
static const size_t B_CFG = 9, B_TUNE = 9 + sizeof(Settings), B_SX = 9 + sizeof(Settings) + sizeof(Tune);
static void testRestoreRanges() {
  Room r;
  roomStart(r);
  std::string blob = strOf(jsonStr(send(r.o, "/api/backup").out, "d"));
  Tune bad = tune;
  bad.graceMs = 0xFFFF; bad.stallMs = 0; bad.stallDeg10 = 0; bad.moveMaxS = 0xFFFF;
  std::string in = blob;
  memcpy(&in[B_TUNE], &bad, sizeof bad);
  CHECK(restoreOne(r.o, in) == OK, "a backup with the tune 65535 / 0 / 0 / 65535: taken");
  CHECK(rawOf(send(r.o, "/api/dev").out, "tune") == "{\"grace\":30000,\"stall\":200,\"deg10\":1,\"max\":600,\"lead10\":80}",
        "the status shows the tune held to its ranges: 30000 / 200 / 1 / 600");
  // F-5: with that tune a held rod still stops on a stall, within the grace and the stall time.
  uint32_t stalls = stats.stalls[0];
  host::hold(0);
  seenReset();
  tiltTo(0, 50);
  bool ended = endsBy(200000);
  uint32_t ranFor = seen.offAt[0] - seen.onAt[0];
  CHECK(ended && seen.offAt[0] && ranFor <= 30000u + 200u + 100u && stats.stalls[0] == stalls + 1 && is(bs[0].last, "blocked (stalled)"),
        "then a move with the rod held: the motor off within grace plus stall time, a stall counted");
  host::letGo(0);
  motionRestart();
  CHECK(tune.graceMs == 30000 && tune.stallMs == 200 && tune.stallDeg10 == 1 && tune.moveMaxS == 600, "and the same after a restart (saved in flash)");

  // Blinds and a Schedule slot out of range: each brought into range.
  Room q;
  roomStart(q);
  blob = strOf(jsonStr(send(q.o, "/api/backup").out, "d"));
  Settings c;
  memcpy(&c, &blob[B_CFG], sizeof c);
  SchedExtra x;
  memcpy(&x, &blob[B_SX], sizeof x);
  c.b[0].speed = 0; c.b[1].speed = 255; c.b[0].fav = 127; c.b[1].fav = -128; c.b[0].hidden = 9; c.b[0].motSign = 0; c.b[1].motSign = 100; c.b[2].motSign = -100;
  c.closeUp = 7;
  c.sched[2] = {5, 0xFF, 0xFF, 65535, 127};
  x.x[2] = {9, 255, 30000, 42};
  in = blob;
  memcpy(&in[B_CFG], &c, sizeof c);
  memcpy(&in[B_SX], &x, sizeof x);
  CHECK(restoreOne(q.o, in) == OK, "a backup with blinds and a slot out of range: taken");
  std::string cj = send(q.o, "/api/cfg").out;
  std::vector<std::string> b = items(rawOf(cj, "b")), sc = items(rawOf(cj, "sched"));
  CHECK(b.size() == 3 && num(b[0], "speed") == 50 && num(b[1], "speed") == 100 && num(b[0], "fav") == 100 && num(b[1], "fav") == -100 && num(b[0], "hid") == 1,
        "/api/cfg: speed 50 and 100, favorite 100 and -100, hidden 1");
  CHECK(cfg.b[0].motSign == 1 && cfg.b[1].motSign == 2 && cfg.b[2].motSign == -2 && cfg.b[0].hidden == 1 && cfg.closeUp == 1 && num(cj, "closeUp") == 1,
        "motor direction 0 to 1 (the default), 100 to 2, -100 to -2; closeUp 7 to 1");
  CHECK(sc.size() == SCHEDS && num(sc[2], "on") == 1 && num(sc[2], "days") == 127 && num(sc[2], "mask") == 7 && num(sc[2], "min") == 1439 && num(sc[2], "tilt") == 100 &&
            num(sc[2], "kind") == 4 && num(sc[2], "off") == 180 && num(sc[2], "ramp") == 60 && num(sc[2], "gid") == 42,
        "/api/cfg: the slot at its limits, mask to the Ports, days to 7 bits, its gid kept");

  // A bad place: the whole backup refused, nothing changed.
  Settings c0 = cfg;
  Tune t0 = tune;
  SchedExtra x0 = sx;
  uint8_t sw0[4] = {syncMode, parMode, hkSeparate, pwmSaved};
  std::string f0 = flashNow();
  bool all = true;
  for (int k = 0; k < 2; k++) {
    SchedExtra px;
    memcpy(&px, &blob[B_SX], sizeof px);
    if (k == 0) { px.lat = 91; px.lon = 0; } else { px.lat = 41.88f; px.lon = INFINITY; }
    in = blob;
    memcpy(&in[B_SX], &px, sizeof px);
    in[in.size() - 4] = (char)(1 - syncMode);
    all = restoreOne(q.o, in) == refused("bad place") && all;
  }
  uint8_t sw1[4] = {syncMode, parMode, hkSeparate, pwmSaved};
  CHECK(all && !memcmp(&cfg, &c0, sizeof cfg) && !memcmp(&tune, &t0, sizeof tune) && !memcmp(&sx, &x0, sizeof sx) && !memcmp(sw0, sw1, 4) && flashNow() == f0,
        "lat 91, an infinite lon: \"bad place\", and settings, tune, Schedules, switches and flash as before");

  // The switch bytes: each to 0/1, the PWM ports to the Ports' bits. Every wand turn noted is forgotten.
  in = blob;
  in[in.size() - 4] = 7; in[in.size() - 3] = 9; in[in.size() - 2] = 3; in[in.size() - 1] = (char)0xFF;
  lockedDo([] { hand.ref[0] = 12; hand.ref[1] = -30; hand.ref[2] = 0; });
  CHECK(restoreOne(q.o, in) == OK && syncMode == 1 && parMode == 1 && hkSeparate == 1 && pwmSaved == 7, "switches 7, 9, 3, 255: Follow 1, par 1, hksep 1, PWM only the 3 Ports");
  CHECK(num(send(q.o, "/api/cfg").out, "sync") == 1 && isnan(hand.ref[0]) && isnan(hand.ref[1]) && isnan(hand.ref[2]),
        "Follow on after a restore: no old wand turn is followed");
}

// A start puts what flash holds in range too (a controller that took a bad backup before this check), and saves only
// when something changed.
static void testStartRanges() {
  firstStart();
  start();
  const char *keys[] = {"tune", "lmax", "sync", "par", "hksep", "pwm", "schx"};
  bool none = true;
  for (const char *k : keys) none = none && !host::flashHas("blinds", k);
  CHECK(none, "a normal start: nothing more written (no tune, lmax, switches or Schedule extras saved)");
  Tune t = {TUNE_MAGIC, 0, 0, 0, 65535};
  host::putFlashBlob("blinds", "tune", &t, sizeof t);
  host::putFlashU8("blinds", "lmax", 5);
  host::putFlashU8("blinds", "sync", 7);
  host::putFlashU8("blinds", "pwm", 0xFF);
  Settings c = cfg;
  c.b[1].speed = 0;
  host::putFlashBlob("blinds", "cfg", &c, sizeof c);
  SchedExtra x = sx;
  x.lat = 95; x.lon = 10; x.x[1].kind = 200;
  host::putFlashBlob("blinds", "schx", &x, sizeof x);
  host::setMilliVolts(PIN_VIN, 3300);
  start(ESP_RST_POWERON, {}, true);
  CHECK(tune.graceMs == 0 && tune.stallMs == 200 && tune.stallDeg10 == 1 && tune.moveMaxS == 600 && leadMax10 == 20, "a saved tune of 0 / 0 / 0 / 65535 and lmax 5: 0 / 200 / 1 / 600 and 20");
  Tune ft;
  std::vector<uint8_t> fb = host::flashBlob("blinds", "tune");
  CHECK(fb.size() == sizeof ft && (memcpy(&ft, fb.data(), sizeof ft), ft.stallMs == 200 && ft.stallDeg10 == 1 && ft.moveMaxS == 600) &&
            host::flashBlob("blinds", "lmax") == std::vector<uint8_t>{20},
        "the repaired tune and lead limit in flash");
  CHECK(syncMode == 1 && pwmSaved == 7 && cfg.b[1].speed == 50 && sx.x[1].kind == 4 && isnan(sx.lat) && isnan(sx.lon), "Follow 7 to 1, PWM to the Ports, speed 0 to 50, kind 200 to 4, a bad place to no place");
  SchedExtra fx;
  fb = host::flashBlob("blinds", "schx");
  CHECK(fb.size() == sizeof fx && (memcpy(&fx, fb.data(), sizeof fx), isnan(fx.lat)) && host::flashBlob("blinds", "sync") == std::vector<uint8_t>{1} &&
            host::flashBlob("blinds", "pwm") == std::vector<uint8_t>{7},
        "and saved so");
  unplugAll();
}

static void testFactory() {
  Linked l;
  linkStart(l);
  CHECK(send(l.o, "/api/factory").out == refused("add sure=yes") && chip().sent.empty() && calls("eraseAndRestart") == 0, "/api/factory without sure=yes: fails, nothing sent");
  CHECK(l.hub.command("/api/s").st == 200, "the hub heard");
  chip().sent.clear();
  uint32_t seq = logSeq;
  CHECK(send(l.o, "/api/factory?sure=yes").out == OK && has(logFrom(seq), "factory reset"), "with sure=yes: the answer, logged");
  std::vector<Sent> g = sentOf(DG_BYE);
  CHECK(g.size() == 1 && sameAddr(g[0].to, l.hub.at) && g[0].dg.compare(0, 3, "G00") == 0 && proofOk(l.hub.link, Proof::CtlBye, bootId, "", g[0].dg.substr(3)),
        "one goodbye to the hub, with a good proof");
  CHECK(calls("eraseAndRestart") == 1, "and the wipe asked");
  blind(0, 290);
  tiltTo(0, -50);
  run(200);
  int before = host::restarts();
  bool restarted = false;
  try { factoryWipe(); } catch (host::Restarted &) { restarted = true; }
  CHECK(restarted && host::restarts() == before + 1, "factoryWipe: a restart");
  int duty = 0;
  CHECK(host::board().flash.size() == 1 && host::board().flash["blinds"].size() == 1 && host::flashBlob("blinds", "board") == std::vector<uint8_t>{2},
        "flash empty, but for the board's kind");
  CHECK(!host::enHigh(0) && !host::enHigh(1) && !host::enHigh(2) && host::motorDir(0, &duty) == 0, "every motor off, its driver asleep");

  Linked m;
  linkStart(m);
  CHECK(send(m.o, "/api/factory?sure=yes").out == OK && sentOf(DG_BYE).empty() && calls("eraseAndRestart") == 1, "with no hub heard: no goodbye");
}

static void testSwapFw() {
  Room r;
  roomStart(r);
  CHECK(send(r.o, "/api/swapfw").out == refused("no other firmware") && !restartSoon, "no firmware in the other slot: no other firmware");
  host::slots().otherHasFirmware = true;
  host::slots().refuseSwitch = true;
  CHECK(send(r.o, "/api/swapfw").out == refused("could not switch") && !restartSoon, "a switch refused: could not switch");
  host::slots().refuseSwitch = false;
  uint32_t seq = logSeq;
  CHECK(send(r.o, "/api/swapfw").out == "{\"ok\":1,\"fw\":\"2.2.9\"}" && restartSoon && host::slots().bootOther, "another firmware there: its version, a restart soon");
  CHECK(has(logFrom(seq), "switching to the other firmware (2.2.9)"), "the log line");
  restartSoon = false;
  host::slots().otherHasFirmware = host::slots().bootOther = false;
}

static void testLongAnswers() {
  Linked l;
  linkStart(l);
  std::string frame = l.hub.key.seal("/api/backup", bootId);
  std::vector<std::string> dgs = l.hub.raw(DG_COMMAND, frame);
  Answer a = answerOf(dgs, DG_COMMAND);
  std::string direct = send(l.o, "/api/backup").out;
  CHECK(dgs.size() > 1 && dgs[0][0] == DG_PIECES && a.st == 200 && l.hub.key.open(frame, a.out) == direct,
        "a sealed /api/backup through the hub: # pieces that PieceJoin joins to the same answer");
}

// hubStatusJson of a board put in wire/push.json's state: the fixture's keys in its order, and its values but for the
// three that follow the firmware and this start (fw, boot, cv).
static void testPushFixture() {
  Room r;
  roomStart(r);
  const uint8_t mac[6] = {0x60, 0x55, 0xF9, 0xAA, 0xBB, 0x0C};
  host::setMac(mac);
  uint32_t six = 6;
  host::putFlashBlob("blinds", "bootn", &six, sizeof six);
  hubBegin();
  const char *sets[] = {"name&v=Den%20%22Caf%C3%A9%22", "hksep&v=1", "b0.name&v=Left", "b1.name&v=Middle", "b1.hid&v=1", "b2.name&v=Right"};
  bool ok = true;
  for (const char *k : sets) ok = send(r.o, std::string("/api/set?k=") + k).out == OK && ok;
  restartSoon = false;
  host::unplug(1);
  host::unplug(2);
  lockedDo([] { cfg.b[1].up = cfg.b[1].open = cfg.b[1].down = NAN; cfg.b[2].up = cfg.b[2].open = cfg.b[2].down = NAN; portsThere = 3; });   // Port 3 is not on this board
  pulseRead(1);
  pulseRead(2);
  blind(0, 252.2f);
  lockedDo([] { vin = 4.3f; powered = true; sx.lat = 41.88f; sx.lon = -87.63f; });
  host::setWallClock(localAt(2026, 11, 23, 2, 0, 0));
  tiltTo(0, -50);
  std::string got;
  lockedDo([&] { got = hubStatusJson(64); });
  std::string fix = readFile(wireDir + "/push.json");
  CHECK(ok && topKeys(got) == topKeys(fix) && !topKeys(fix).empty(), "hubStatusJson: wire/push.json's keys, in its order");
  bool same = true;
  walkTop(fix, [&](const std::string &k, size_t) {
    if (k == "fw" || k == "boot" || k == "cv") return;
    if (rawOf(got, k.c_str()) != rawOf(fix, k.c_str())) { same = false; printf("  %s: %s, push.json %s\n", k.c_str(), rawOf(got, k.c_str()).c_str(), rawOf(fix, k.c_str()).c_str()); }
  });
  CHECK(same, "and its values, but fw, boot and cv");
  CHECK(jsonStr(got, "fw") == FW_VERSION && jsonStr(got, "boot") == hexOf(bootId, 4), "fw and boot: this firmware's and this start's");
  endsBy(60000);
  asV2();
}

// ---- which Ports the board has, on the wire (#386): /api/cfg, the push and /api/s say so, and a Port that is not
// there takes no settings
static void testPortsOnTheWire() {
  Room r;
  v3Start(0, 0);                                 // a v3 board with its end section sawn off: Port 1 only
  host::advanceMs(1000);
  blind(0, 290);
  CHECK(pairFirst(r.o), "an Owner of a one-port board");
  std::string cfgOut = send(r.o, "/api/cfg").out, push;
  lockedDo([&] { push = hubStatusJson(64); });
  CHECK(num(cfgOut, "there") == 1 && num(cfgOut, "ports") == 3 && items(rawOf(cfgOut, "b")).size() == 3, "one-port board: /api/cfg says there 1, and keeps 3 Ports");
  CHECK(num(push, "there") == 1 && items(rawOf(push, "b")).size() == 3, "one-port board: the push says there 1");
  std::vector<std::string> b = items(rawOf(send(r.o, "/api/s").out, "b"));
  CHECK(b.size() == 3 && rawOf(b[0], "there") == "?" && rawOf(b[1], "there") == "0" && rawOf(b[2], "there") == "0", "one-port board: /api/s has there 0 on blinds 2 and 3 only");
  std::vector<std::string> dev = items(rawOf(send(r.o, "/api/dev").out, "p"));
  CHECK(dev.size() == 3 && num(dev[0], "there") == 1 && num(dev[1], "there") == 0 && num(dev[2], "there") == 0, "one-port board: /api/dev says there per Port");
  std::string name = cfg.b[1].name;
  CHECK(jsonStr(send(r.o, "/api/set?k=b1.name&v=Hall").out, "err") == "no such blind" && cfg.b[1].name == name, "one-port board: a setting for Port 2: no such blind");
  CHECK(jsonStr(send(r.o, "/api/watch?b=1").out, "err") == "no such blind", "one-port board: watching Port 2: no such blind");
  restartSoon = false;
  CHECK(send(r.o, "/api/set?k=b0.name&v=Hall").out == OK && !strcmp(cfg.b[0].name, "Hall") && send(r.o, "/api/watch?b=0").out == OK, "one-port board: Port 1 still takes both");
  restartSoon = false;
  hkSeparate = 1;
  CHECK(passBegin() == 1 && pass.epPort[0] == 0, "one-port board, one covering per blind: one covering, for Port 1");
  hkSeparate = 0;
  endsBy(60000);
  asV2();
  Room v2;
  roomStart(v2);
  cfgOut = send(v2.o, "/api/cfg").out;
  lockedDo([&] { push = hubStatusJson(64); });
  std::string st = rawOf(send(v2.o, "/api/s").out, "b");
  CHECK(num(cfgOut, "there") == 7 && num(push, "there") == 7, "v2.2 board: /api/cfg and the push say there 7");
  CHECK(items(st).size() == 3 && st.find("\"there\"") == std::string::npos, "v2.2 board: no blind in /api/s has a there key");
  endsBy(60000);
}

// ---- every route has a test: each path in routes[] was sent to its handler by a phone that may send it
static void checkEveryRoute() {
  std::string left;
  for (int i = 0; i < routeCount; i++) if (!reached.count(routes[i].uri)) left += std::string(" ") + routes[i].uri;
  if (!left.empty()) printf("  routes no test sent to their handler:%s\n", left.c_str());
  CHECK(left.empty(), "every route in routes[] was sent to its handler by a test");
}


// ---- one pass of the blinds task (blinds_pass.h), on the fake HomeChip
// A pass as the blinds task runs it: the controller lock taken, blindsPass, the lock given. Gives back the wait.
static uint32_t passOnce() {
  xSemaphoreTake(mx, portMAX_DELAY);
  uint32_t w = blindsPass();
  xSemaphoreGive(mx);
  return w;
}
// The blinds task for ms milliseconds of the board's clock: a pass, then the wait it gave back (at most what is left).
static void passFor(uint32_t ms) {
  uint32_t end = millis() + ms;
  while ((int32_t)(millis() - end) < 0) {
    uint32_t w = passOnce(), left = end - millis();
    host::advanceMs(std::min(w, left));
  }
}
static bool passUntil(const std::function<bool()> &done, uint32_t maxMs) {
  uint32_t end = millis() + maxMs;
  while (!done() && (int32_t)(millis() - end) < 0) host::advanceMs(passOnce());
  return done();
}
static std::vector<HomeCall> callsOf(char what) {
  std::vector<HomeCall> r;
  for (const HomeCall &c : home().calls) if (c.what == what) r.push_back(c);
  return r;
}
// A start with the motion code, every port empty, the cell at 3.9 V (70 %) at its pin, "close up" on.
static void passStart() {
  motionStart();
  host::setMilliVolts(PIN_VBAT, 1950);
  cfg.closeUp = 1;
  home().calls.clear();
}

static void testHomeCoverings() {
  passStart();
  CHECK(pass.nEp == 1 && pass.epPort[0] == -1, "one covering for all: 1 covering, for every blind");
  hkSeparate = 1;
  cfg.b[1].hidden = 1;
  CHECK(passBegin() == 2 && pass.epPort[0] == 0 && pass.epPort[1] == 2, "one per blind, blind 2 hidden: 2 coverings, for blinds 1 and 3");
  for (int p = 0; p < PORTS; p++) cfg.b[p].hidden = 1;
  blind(0, 245);
  CHECK(passBegin() == 0, "one per blind, all hidden: 0 coverings");
  home().calls.clear();
  passFor(12000);
  CHECK(home().calls.empty(), "and a pass tells Matter nothing");
}

static void testHomeAsk() {
  passStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  int before = pokes;
  uint32_t seq = logSeq;
  homeAsk(0, 10000);
  CHECK(pass.pend[0] == 10000 && pokes == before + 1, "a Target from Matter: kept for the next pass, the blinds task woken once");
  passOnce();
  bool all = true;
  for (int p = 0; p < PORTS; p++) all = all && bs[p].target == 100;
  CHECK(all && count(logFrom(seq), "Home: 100 % closed (3 blinds)") == 1, "lift 10000, close up: every movable blind's Target +100, one log line");
  passFor(1000);
  CHECK(pass.pend[0] == -1 && count(logFrom(seq), "Home:") == 1, "an ask is used once: the next passes start nothing");

  passStart();
  cfg.closeUp = 0;
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  homeAsk(0, 10000);
  passOnce();
  all = true;
  for (int p = 0; p < PORTS; p++) all = all && bs[p].target == -100;
  CHECK(all, "the same with close up off: Target -100");

  passStart();
  for (int p = 0; p < PORTS; p++) blind(p, 290);
  hkSeparate = 1;
  passBegin();
  homeAsk(1, 5000);
  passOnce();
  CHECK(blindNow(1).busy && bs[1].target == 50 && !blindNow(0).busy && !blindNow(2).busy, "a covering for blind 2 only: only blind 2 starts");

  passStart();
  blind(0, 290);
  before = pokes;
  homeAsk(0, 10001);
  homeAsk(0, HOME_LIFT_NULL);
  homeAsk(1, 5000);                                // there is one covering
  CHECK(pass.pend[0] == -1 && pokes == before, "lift 10001, the null value, a covering that is not there: nothing kept, no wake");
  passOnce();
  CHECK(settled(), "and no move");

  passStart();
  blind(0, 290);
  seq = logSeq;
  homeAsk(0, 10000);
  passFor(2500);
  CHECK(moving() && pass.lastLift[0] > 0, "a move from Home, its lift sent while it moves");
  homeAsk(0, (uint32_t)pass.lastLift[0] + 50);
  passOnce();
  int duty;
  CHECK(host::motorDir(0, &duty) == 0 && passUntil(settled, 5000) && !strcmp(bs[0].last, "stopped") && count(logFrom(seq), "Home:") == 1,
        "while moving, an ask within 1 % of the lift last sent: every motor stopped, no new move");

  passStart();
  blind(0, 290);
  homeAsk(0, 10000);
  passFor(2500);
  seq = logSeq;
  homeAsk(0, 2000);
  passOnce();
  CHECK(moving() && bs[0].target == 20 && count(logFrom(seq), "Home: 20 % closed (1 blind)") == 1, "while moving, an ask 1 % or more away: a new Target");

  passStart();
  blind(0, 290);
  host::setMilliVolts(PIN_VBAT, 1650);
  vbat = vbatRest = 3.3f;                          // under the Motor cut-off
  seq = logSeq;
  homeAsk(0, 10000);
  passOnce();
  CHECK(has(logFrom(seq), "Home: 100 % closed (0 blinds)") && settled() && !host::enHigh(0), "a resting cell under the Motor cut-off: 0 blinds, no motor on");
}

static void testHomeReport() {
  passStart();
  blind(0, 245);                                   // tilt 50
  passFor(5100);
  std::vector<HomeCall> t = callsOf('t'), g = callsOf('g'), m = callsOf('m');
  CHECK(t.size() == 1 && t[0].a == 5000 && g.size() == 1 && g[0].a == 5000 && m.size() == 1 && m[0].a == 0,
        "the first report with Marks set: tilt, Target and still, once each, Current tilt as percent closed");
  bool locked = true;
  for (const HomeCall &c : home().calls) locked = locked && c.locked;
  CHECK(locked && !host::held(mx), "the controller lock held for every call to Matter, and free after the pass");

  passStart();
  blind(0, 245);
  blind(1, 290);
  setMarks(1, 0, 0, 0);                            // blind 2 has no Marks; blind 3 no tilter
  passFor(5100);
  t = callsOf('t');
  CHECK(t.size() == 1 && t[0].a == 5000, "a blind with no Marks or no tilter: left out of the average");

  passStart();
  blind(0, 290);
  setMarks(0, 0, 0, 0);
  passFor(12000);
  CHECK(callsOf('t').empty() && callsOf('g').empty() && callsOf('m').empty() && callsOf('b').size() == 1,
        "no movable blind at all: no tilt, Target or moving state sent (the Battery level is)");

  passStart();
  blind(0, 290);
  passFor(5100);
  home().calls.clear();
  homeAsk(0, 10000);
  passOnce();
  m = callsOf('m');
  t = callsOf('t');
  CHECK(m.size() == 1 && m[0].a == 10 && t.size() == 1 && callsOf('g').empty(), "a move starts: closing at once (lift and global bits), tilt without Target");
  CHECK(passUntil(settled, 30000), "the move ends");
  t = callsOf('t');
  g = callsOf('g');
  m = callsOf('m');
  bool gaps = t.size() >= 4;
  for (size_t i = 1; i + 1 < t.size(); i++) gaps = gaps && t[i].at - t[i - 1].at >= 1000 && t[i].at - t[i - 1].at < 1100;
  CHECK(gaps, "while moving: the tilt every second");
  CHECK(g.size() == 1 && g[0].at == t.back().at && m.size() == 2 && m[1].a == 0 && m[1].at == t.back().at,
        "when it ends: tilt, Target and still, once");
  CHECK(fabsf(bs[0].tilt) < 100 && fabsf(bs[0].tilt) >= 94 && t.back().a == 10000 && g[0].a == 10000, "at rest within 6 of the end: 10000 sent");

  passStart();
  blind(0, 245);
  nobodyLooking();
  passFor(5100);
  home().calls.clear();
  lockedDo([] { bs[0].tilt = 50.4f; });
  passFor(10000);
  CHECK(callsOf('t').empty(), "a change under 1 %: nothing sent");
  uint32_t last = pass.lastR;
  lockedDo([] { bs[0].tilt = 52; });
  passFor(6000);
  t = callsOf('t');
  CHECK(t.size() == 1 && t[0].a == 5200 && t[0].at >= last + 5000 && t[0].at < last + 5100, "at rest the check runs every 5 s");
}

static void testHomeBattery() {
  passStart();
  passOnce();
  std::vector<HomeCall> b = callsOf('b');
  CHECK(b.size() == 1 && b[0].a == 140 && b[0].b == 0, "the first pass: the Battery level in half percents (70 % = 140), level OK");
  passFor(301000);                                 // (a pass waits up to 500 ms at rest)
  CHECK(callsOf('b').size() == 1, "the same Battery level 5 minutes later: nothing sent");
  host::setMilliVolts(PIN_VBAT, 1775);
  vbat = vbatRest = 3.55f;                         // 11 %
  passFor(60000);
  CHECK(callsOf('b').size() == 1, "a drop a minute after the last check: nothing yet (every 5 minutes at most)");
  passFor(241000);
  b = callsOf('b');
  CHECK(b.size() == 2 && b[1].a == 22 && b[1].b == 1, "under 20 %: Low");
  host::setMilliVolts(PIN_VBAT, 1655);
  vbat = vbatRest = 3.31f;                         // 2 %
  passFor(300000);
  b = callsOf('b');
  CHECK(b.size() == 3 && b[2].a == 4 && b[2].b == 2, "under 10 %: Critical");
}

static void testPassTimers() {
  passStart();
  host::setMilliVolts(PIN_VBAT, 2000);             // 4.0 V: each power sample moves vbat toward it
  // (A pass itself takes time on the board: each step goes from when the timer last ran.)
  passFor(1000);
  float v = vbat;
  host::advanceMs(pass.lastP + 199 - millis());
  passOnce();
  bool none = vbat == v;
  host::advanceMs(pass.lastP + 200 - millis());
  passOnce();
  CHECK(none && vbat != v, "a power sample every 200 ms: none at 199 ms, one at 200 ms");

  host::setWallClock(1795370000);
  passOnce();
  lastSched = 0;
  host::advanceMs(pass.lastW + 999 - millis());
  passOnce();
  none = lastSched == 0;
  host::advanceMs(pass.lastW + 1000 - millis());
  passOnce();
  CHECK(none && lastSched != 0, "webTick every second (seen by the start of a Schedule check): none at 999 ms, one at 1 s");

  host::board().lastLog.clear();
  host::advanceMs(pass.lastS + 9999 - millis());
  passOnce();
  none = host::lastLog().find("battery") == std::string::npos;
  host::advanceMs(pass.lastS + 10000 - millis());
  passOnce();
  CHECK(none && host::lastLog().rfind("I blinds: battery ", 0) == 0 && has(host::lastLog(), "| 1: empty"), "the status line every 10 s");
}

static void testPassWaits() {
  passStart();
  blind(0, 290);
  CHECK(passOnce() == 20 && host::pmLockHeld(awakeLock), "at rest in the first minute after a start: awake, 20 ms");
  homeAsk(0, 10000);
  CHECK(passOnce() == 2 && host::pmLockHeld(awakeLock), "a blind moving: awake, 2 ms");
  CHECK(passUntil(settled, 30000), "the move ends");
  host::PmLock &l = host::pmLock(awakeLock);
  CHECK(l.releases == 0, "the first minute: never let go");
  passFor(61000 - millis());
  int acq = l.acquires, rel = l.releases;
  CHECK(!host::pmLockHeld(awakeLock) && rel >= 1 && acq == rel, "a minute after the start with nothing to do: the lock let go (each take let go once)");
  CHECK(passOnce() == 500 && l.acquires == acq + 1 && l.releases == rel + 1, "a pass then: it takes the lock first, lets it go once, 500 ms");
  host::setUsb(true);
  CHECK(passOnce() == 20 && host::pmLockHeld(awakeLock), "a computer on USB: awake");
  host::setUsb(false);
  CHECK(passOnce() == 500, "the computer gone: dozing again");
  keepAwake.openFor(uptimeMs(), 5000);
  CHECK(passOnce() == 20, "asked to stay awake (keepAwake): awake");
  host::advanceMs(5000);
  CHECK(passOnce() == 500, "until then");
  // A request: awake for 15 s; uiActive for 8 s, so the motion code reads the blind once a second. The lock is taken
  // before the sensor is switched on.
  std::function<void(int)> was = host::board().levelHook;
  int ens = 0;
  bool heldAtEn = true;
  host::onLevel([&](int pin) {
    if (was) was(pin);
    if (pin == P_EN[0] && host::pinLevel(pin) == 1) { ens++; heldAtEn = heldAtEn && host::pmLockHeld(awakeLock); }
  });
  lastWeb = millis();
  host::advanceMs(1000);
  CHECK(passOnce() == 20, "a request: awake");
  passFor(13000);
  CHECK(ens > 0 && heldAtEn, "the stay-awake lock held whenever a sensor is switched on");
  host::onLevel(was);
  CHECK(passOnce() == 20, "14 s after a request: awake");
  host::advanceMs(1000);
  CHECK(passOnce() == 500 && host::takeFaults() == 0, "15 s after: dozing; no board fault (no release without an acquire)");
}

// Long uptime (issue #215): a stay-awake that was never asked for, or that ran out, stays out. The old 32-bit compare
// read it as asked for again from day 24.9 to day 49.7.
static void testPassWaitsLongUptime() {
  const int64_t B31 = 1LL << 31, B32 = 1LL << 32;
  passStart();
  blind(0, 290);
  passFor(61000 - millis());
  lastWeb = 0;                                     // no web request: only the stay-awake ask is under test
  host::advanceMs(B31 + 1000 - (int64_t)uptimeMs());
  CHECK(passOnce() == 500, "never asked to stay awake, 2^31 ms + 1 s up: dozing");
  host::advanceMs(B32 + 1000 - (int64_t)uptimeMs());
  CHECK(passOnce() == 500, "never asked to stay awake, 2^32 ms + 1 s up: dozing");
  host::advanceMs(B32 + 120000 - (int64_t)uptimeMs());
  CHECK(passOnce() == 500, "2^32 ms + 2 min up: no first-minute stay-awake again");
  Room r;
  roomStart(r);
  host::setMilliVolts(PIN_VBAT, 1950);
  lastWeb = 0;
  passFor(61000 - millis());
  CHECK(send(r.o, "/api/awake?min=5").out == OK, "asked to stay awake for 5 minutes");
  lastWeb = 0;
  CHECK(passOnce() == 20, "asked: awake");
  host::advanceMs(300000 + B31);
  CHECK(passOnce() == 500, "5 minutes + 2^31 ms later: dozing");
}

static void testUiActive() {
  passStart();
  nobodyLooking();
  CHECK(!uiActive(), "no request, past the first 3.5 s of the minute: nobody looking");
  lastWeb = millis();
  host::advanceMs(7999);
  CHECK(uiActive(), "7.999 s after a request: looking");
  host::advanceMs(1);
  CHECK(!uiActive(), "8 s after: not");
  host::advanceMs(60000 - millis() % 60000);
  CHECK(uiActive(), "the start of a minute: looking");
  host::advanceMs(3499);
  CHECK(uiActive(), "3.499 s into it: looking");
  host::advanceMs(1);
  CHECK(!uiActive(), "3.5 s into it: not");
}

static void testPassRestart() {
  passStart();
  blind(0, 245);
  cfgSave();
  passFor(5100);
  CHECK(callsOf('t').size() == 1 && callsOf('b').size() == 1, "before the restart: tilt and Battery level sent");
  motionRestart();
  host::setMilliVolts(PIN_VBAT, 1950);
  passFor(5100);
  std::vector<HomeCall> t = callsOf('t'), b = callsOf('b');
  CHECK(t.size() == 1 && t[0].a == 5000 && b.size() == 1 && b[0].a == 140, "after a restart: the first passes send tilt and Battery level again");
}

// ---- request letters (letters.h), by both ways in
static const std::string UNKNOWN = "{\"err\":\"unknown request\"}";
static void testLetters() {
  secStart();
  blind(1, 290);                                   // for a Recovery
  std::string out;
  CHECK(!strcmp(letterDo('H', "", out, VIA_BLE), "200") && out == helloJson(), "H over Bluetooth: the hello, 200");
  out.clear();
  CHECK(letterDo('H', "", out, VIA_HUB)[0] == '2' && out == helloJson(), "H through the hub: the same");
  SimPhone a, b, g, r;
  CHECK(letterDo('P', a.body("Ann"), out, VIA_HUB)[0] == '4' && out == UNKNOWN && !owned(), "P through the hub: unknown request, nobody paired");
  CHECK(letterDo('A', a.body("Ann"), out, VIA_BLE)[0] == '4' && out == UNKNOWN, "A over Bluetooth: unknown request");
  CHECK(atoi(letterDo('P', a.body("Ann"), out, VIA_BLE)) == 200 && a.finish(out) && keys[slotOf(a)].role == 1, "P over Bluetooth, no Owner: Pairing done, the phone an Owner");
  CHECK(atoi(letterDo('P', b.body("Bea"), out, VIA_BLE)) == 403 && slotOf(b) < 0, "P with an Owner: refused");
  host::advanceMs(10001);
  CHECK(atoi(letterDo('A', g.body("Gus"), out, VIA_HUB)) == 200 && g.finish(out) && keys[slotOf(g)].used == 2, "A through the hub with an Owner: a Join request, waiting");
  std::string frame = a.seal("/api/s", bootId);
  bool fromHub = false;
  CHECK(atoi(letterDo('X', frame, out, VIA_HUB, &fromHub)) == 200 && !fromHub && a.open(frame, out).find("\"name\"") != std::string::npos,
        "X: the sealed command runs, the sealed answer (not from the hub)");
  std::string o2;
  int bad = atoi(letterDo('X', "short", out, VIA_BLE));
  CHECK(bad == atoi(secDo("short", o2, nullptr)) && bad == 400 && out == o2, "a bad X: the status secDo gave");
  host::advanceMs(10001);
  CHECK(atoi(letterDo('R', r.body("Lost"), out, VIA_BLE)) == 200 && num(out, "recover") == 1, "R starts a Recovery");
  CHECK(atoi(letterDo('Q', "", out, VIA_HUB)) == 200 && out == "{\"on\":1,\"step\":0,\"left\":120}", "Q gives its progress");
  CHECK(letterDo('Z', "x", out, VIA_BLE)[0] == '4' && out == UNKNOWN && letterDo(0, "", out, VIA_HUB)[0] == '4' && out == UNKNOWN,
        "any other letter, and an empty one: 4, unknown request");
  CHECK(locksFree() && host::takeFaults() == 0, "the locks free, no board fault");
}

static void testBleAnswers() {
  secStart();
  const std::string NONE = "4{\"err\":\"no answer for you\"}";
  BleAnswers ble;
  CHECK(ble.answer == "2{}" && ble.read(0) == NONE, "before any request: the answer is 2{}, which no connection owns");
  CHECK(!ble.write(1, "") && !ble.write(1, "H" + std::string(2300, ' ')) && ble.answer == "2{}", "0 bytes and 2301 bytes: refused, the last answer left alone");
  CHECK(ble.write(1, "H" + std::string(2299, ' ')) && ble.read(1) == "2" + helloJson(), "the connection that asked reads its answer: the status digit, then the JSON");
  CHECK(ble.read(2) == NONE, "another connection: no answer for you");
  CHECK(ble.write(2, "Z") && ble.read(2) == "4" + UNKNOWN && ble.read(1) == NONE, "an unknown letter: 4, unknown request, and it belongs to the new asker");
  // The scan response: B11D0001-7A3C-4F52-9E0D-6C2A91D4E5F0 (the app's service), last byte first.
  const char *uuid = "B11D00017A3C4F529E0D6C2A91D4E5F0";
  std::vector<uint8_t> want;
  for (int i = 15; i >= 0; i--) want.push_back((uint8_t)strtol(std::string(uuid + 2 * i, 2).c_str(), nullptr, 16));
  std::vector<uint8_t> n = bleScanResponse(false), o = bleScanResponse(true);
  CHECK(n.size() == 28 && n[0] == 17 && n[1] == 0x07 && std::vector<uint8_t>(n.begin() + 2, n.begin() + 18) == want, "the scan response: the service's UUID");
  CHECK(n[18] == 9 && n[19] == 0x09 && std::string(n.end() - 8, n.end()) == "Tilt new", "no Owner: 28 bytes, the name Tilt new");
  CHECK(o.size() == 24 && o[18] == 5 && std::string(o.end() - 4, o.end()) == "Tilt" && std::vector<uint8_t>(o.begin(), o.begin() + 18) == std::vector<uint8_t>(n.begin(), n.begin() + 18),
        "an Owner: 24 bytes, the name Tilt");
}

// A firmware file coming in through the hub keeps the controller awake.
static void testPassAwakeForUpdate() {
  Linked l;
  linkStart(l);
  host::setWallClock(1795370000);
  passFor(61000 - millis());
  CHECK(send(l.o, "/api/otaopen").out == OK, "the owner allows updates");
  CHECK(l.hub.begin("1000@1795370100").st == 200 && hubOtaBusy(), "a firmware file begins");
  host::advanceMs(16000);
  CHECK(l.hub.piece(0, std::string(100, 'x')).st == 200, "a piece 16 s later");
  CHECK(millis() - lastWeb >= 15000 && passOnce() == 20 && host::pmLockHeld(awakeLock), "while it comes in: awake");
  hubOtaRx.stopIfStalled(millis() + 60000);
  CHECK(!hubOtaBusy() && passOnce() == 500, "stopped: dozing");
}

int main(int argc, char **argv) {
  // The wire folder: the first argument, else test/wire next to this file (the compile and the run share one folder).
  std::string here = __FILE__;
  wireDir = argc > 1 ? argv[1] : here.substr(0, here.find_last_of('/') + 1) + "wire";
  host::onRestart(firmwareStartValues);
  setenv("TZ", "CST6CDT,M3.2.0,M11.1.0", 1);
  tzset();
  testFirstStart();
  testSettingsKept();
  testSettingsOfAnotherKind();
  testCountersOfAnotherKind();
  testResetReasons();
  testMarksRescale();
  testTune();
  testFollowModes();
  testBatteryHistory();
  testCleanText();
  testEventLog();
  testPowerLog();
  testLightLog();
  testPowerSamples();
  testInputPower();
  testProbeVdd();
  testChargeAndLimits();
  testClock();
  testPins();
  testPwm();
  testPreferences();
  testUnlocked();
  testStopAtStart();
  testMotionBegin();
  testBoardKind();
  testV3Ports();
  testV3Sensor();
  testV3Power();
  testEmptyPort();
  testAnalogRead();
  testPwmRead();
  testPwmResting();
  testPwmBackToAnalog();
  testOddResults();
  testAnalogDropout();
  testPwmFramesLost();
  testRailDips();
  testCaptureTimer();
  testCaptureFails();
  testCaptureFrames();
  testWholeMove();
  testAlreadyThere();
  testStall();
  testEndStop();
  testWiredRound();
  testNoReadingMidMove();
  testUnpluggedBeforeMove();
  testTimeLimit();
  testOneAtATime();
  testTogether();
  testWaitingUnplugged();
  testNewTarget();
  testStartAngle();
  testRefusals();
  testJog();
  testJogLearns();
  testSeek();
  testStopWithWaiting();
  testStopEndsGentle();
  testRecording();
  testBlindNow();
  testRequests();
  testNewMarksWhileMoving();
  testNewMarksWaitingAndGentle();
  testNameOnly();
  testDirectionChange();
  testNewZone();
  testMarksNeverRead();
  testIdleQuiet();
  testIdleLooking();
  testFollowPace();
  testFollowHand();
  testHandNoFollow();
  testAppMoveNoFollow();
  testSetupQuiet();
  testWatchMoves();
  testWholeSetup();
  testMarkUpResetsDirection();
  testMarksClear();
  testMarkRefusals();
  testMarkUnsteady();
  testMarkInterrupted();
  testMarkLock();
  testKeysEmptyFlash();
  testKeysKept();
  testJsonStr();
  testFirstPairing();
  testJoinRequests();
  testPairedMeanwhile();
  testLinkVector();
  testSealedRefused();
  testWhoMayDoWhat();
  testStaleAfterLetIn();
  testHubProofs();
  testApiHelpers();
  testPeopleList();
  testRevoke();
  testKeyName();
  testApprove();
  testHubLetsIn();
  testStrictIds();
  testMakeOwner();
  testRecoverRefused();
  testRecoverWhole();
  testRecoverEnds();
  testRecoverPlaceTaken();
  testRecoverFull();
  testOnTrial();
  testReleaseSignature();
  testBoardClockBeforeSet();
  testRebootDoesNotReturn();
  testGuestCommands();
  testStatus();
  testDevPage();
  testResetReasonWords();
  testCfgAsTheAppWrites();
  testSetEachKey();
  testSetRefusals();
  testResetCommand();
  testGo();
  testJogAngleWatch();
  testTraceAndAwake();
  testLogs();
  testHello();
  testRestartFromTheApp();
  testKeepCommand();
  testTrial();
  testHistTick();
  testDevlogAndPowerTicks();
  testSchedBegin();
  testClockSchedule();
  testSunSchedules();
  testCriticalBattery();
  testGentleSchedule();
  testLightTrigger();
  testLightFallBack();
  testSchedSlotLatch();
  testSchedSlotHeld();
  testPowerSourceAndPanel();
  testScenes();
  testHubTime();
  testHubHello();
  testHubJoinAndRecovery();
  testHubPushes();
  testHubPushProofs();
  testHubWhere();
  testHubTick();
  testHubSearch();
  testHubSearchWakes();
  testHubPushPace();
  testHubSearchTrial();
  testHubThreadFacts();
  testHubUpdate();
  testHomeCommand();
  testHubNetwork();
  testHubKeyCommand();
  testBackupRestore();
  testRestoreRanges();
  testStartRanges();
  testFactory();
  testSwapFw();
  testLongAnswers();
  testPushFixture();
  testPortsOnTheWire();
  testHomeCoverings();
  testHomeAsk();
  testHomeReport();
  testHomeBattery();
  testPassTimers();
  testPassWaits();
  testPassWaitsLongUptime();
  testUiActive();
  testPassRestart();
  testLetters();
  testBleAnswers();
  testPassAwakeForUpdate();
  checkEveryRoute();
  failed += host::takeFaults();
  printf("%d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
