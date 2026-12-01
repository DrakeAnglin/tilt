// Tests for the Tilt Hub's people rules (main/hub_people.h), update-file checks (main/hub_file.h) and its rule for new
// firmware on trial (blinds_matter/main/trial.h, as main/hub_care.h runs it), run on the Mac:
// tools/firmware_tests.sh. No hardware, no ESP-IDF. The update files in files/ were made by tools/release_firmware.py
// with a test key (make_files.sh).
#include "../main/hub_people.h"
#include "../main/hub_file.h"
#include "trial.h"                               // the trial rule both firmwares share (blinds_matter/main)
#include "../../blinds_matter/main/fwkey.h"     // FW_SIGN_PUB: the release key, here only as "another key"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int passed = 0, failed = 0;
#define CHECK(cond, what) do { if (cond) passed++; else { failed++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)
static bool same(const char *a, const char *b) { return (!a && !b) || (a && b && !strcmp(a, b)); }

// ---- people
static uint64_t fakeNow = 1000;
static uint64_t fakeClock() { return fakeNow; }
static int saves = 0;
static void countSave(const HubPeople &) { saves++; }

static HubPeople fresh() { HubPeople p; p.clock = fakeClock; p.save = countSave; return p; }
static void idOf(uint8_t n, uint8_t id[8]) { memset(id, 0, 8); id[0] = n; }
// A phone that is in (role 1: an owner), as the hub keeps it.
static int addIn(HubPeople &p, uint8_t n, bool owner) {
  uint8_t id[8], key[32] = {0};
  idOf(n, id);
  int s = -1, st = 0; const char *err = nullptr;
  s = p.pairPlace(false, st, err);
  p.pairTake(s, false, owner, id, key, "phone");
  p.keys[s].used = HK_IN;
  return s;
}
// A phone that asked to join and waits.
static int addAsked(HubPeople &p, uint8_t n) {
  uint8_t id[8], key[32] = {0};
  idOf(n, id);
  int st = 0; const char *err = nullptr;
  int s = p.pairPlace(true, st, err);
  if (s >= 0) p.pairTake(s, true, false, id, key, "asker");
  return s;
}
static int owners(const HubPeople &p) { int n = 0; for (auto &k : p.keys) if (k.used == HK_IN && k.role == 1) n++; return n; }

static void permitTests() {
  CHECK(!hubPermit("/api/net", HUB_OWNER) && !hubPermit("/api/resetpeople", HUB_OWNER), "owner: anything");
  for (const char *ok : {"/api/info", "/api/keys", "/api/leave"}) CHECK(!hubPermit(ok, HUB_GUEST), "Guest: see the hub and its people, leave");
  for (const char *no : {"/api/approve", "/api/revoke", "/api/makeowner", "/api/resetpeople", "/api/net", "/api/hubupdate", "/api/upload", "/api/homecode", "/api/backup", "/nope"})
    CHECK(same(hubPermit(no, HUB_GUEST), "only the hub's owner can do that"), "Guest: not the owner's commands");
  CHECK(!hubPermit("/api/leave", HUB_WAITING), "waiting: may leave");
  for (const char *no : {"/api/info", "/api/keys", "/api/net", "/api/leave?x=1"}) CHECK(same(hubPermit(no, HUB_WAITING), "waiting"), "waiting: nothing but leave");
  CHECK(!hubPermit("/api/keyname", HUB_OWNER) && !hubPermit("/api/keyname", HUB_GUEST), "owner and Guest: may rename their own phone");
  CHECK(same(hubPermit("/api/keyname", HUB_WAITING), "waiting"), "waiting: may not rename");
  CHECK(HUB_WAITING == 0 && HUB_GUEST == 1 && HUB_OWNER == 2, "roles keep their order: waiting, Guest, owner");
  // The hub's people rules say Guest, never "user" (CONTEXT.md). A substring check, so HUB_USER is caught too;
  // "Matter user" (someone using Apple Home or Alexa) is a glossary term and is let through.
  for (const char *path : {"../main/hub_people.h", "../main/hub_pair.h", "../main/hub_api.h", "../main/hub_care.h"}) {
    std::ifstream f(path);
    std::stringstream b; b << f.rdbuf();
    std::string s = b.str();
    for (char &c : s) c = (char)tolower((unsigned char)c);
    for (size_t at; (at = s.find("matter user")) != std::string::npos;) s.erase(at, 11);
    CHECK(!s.empty() && s.find("user") == std::string::npos, "the hub's people rules never say \"user\": a Guest");
    if (s.empty() || s.find("user") != std::string::npos) printf("  in %s\n", path);
  }
}

// ---- phone names: kept as typed (wire.h keptName), 19 bytes at most
static std::string fakeCode(const uint8_t key[32]) { return std::string("c") + std::to_string(key[0]); }
static void nameTests() {
  const char *mom = "Mom\xE2\x80\x99s \"caf\xC3\xA9\"";
  // A rename as the app sends it (HubApi.rename: percent-encoded), read the way hubCommand reads it (wire.h queryValue).
  { HubPeople p = fresh(); int a = addIn(p, 1, true);
    for (auto c : {std::make_pair("name=O%E2%80%99Brien", "O\xE2\x80\x99" "Brien"), std::make_pair("name=John%20Smith", "John Smith"),
                   std::make_pair("name=Mom%E2%80%99s%20%22caf%C3%A9%22", "Mom\xE2\x80\x99s \"caf\xC3\xA9\"")}) {
      CHECK(!p.rename(a, queryValue(c.first, "name").c_str()) && !strcmp(p.keys[a].name, c.second), "a rename from the app's command is kept decoded");
      if (strcmp(p.keys[a].name, c.second)) printf("  got: %s\n", p.keys[a].name);
    } }
  { HubPeople p = fresh(); uint8_t id[8], key[32] = {0}; idOf(1, id);
    p.pairTake(0, false, true, id, key, mom);
    CHECK(!strcmp(p.keys[0].name, mom), "a name with a curly apostrophe, quotes and an accent is kept byte for byte");
    // 15 letters and a 4-byte emoji, then more: 30 bytes in all
    p.pairTake(1, true, false, id, key, "aaaaaaaaaaaaaaa\xF0\x9F\x8E\xAC" "bbbbbbbbbbb");
    CHECK(!strcmp(p.keys[1].name, "aaaaaaaaaaaaaaa\xF0\x9F\x8E\xAC"), "a long name: 19 bytes, the emoji whole");
    p.pairTake(2, true, false, id, key, "aaaaaaaaaaaaaaaaa\xF0\x9F\x8E\xAC");
    CHECK(!strcmp(p.keys[2].name, "aaaaaaaaaaaaaaaaa"), "a name one emoji too long: cut before the emoji, never inside it");
    p.pairTake(3, true, false, id, key, "");
    CHECK(!strcmp(p.keys[3].name, "iPhone"), "no name: iPhone");
    p.pairTake(3, true, false, id, key, "\x01\x02");
    CHECK(!strcmp(p.keys[3].name, "iPhone"), "only control characters: iPhone"); }

  { HubPeople p = fresh(); int a = addIn(p, 1, true), b = addIn(p, 2, false);
    saves = 0;
    CHECK(!p.rename(b, "O\xE2\x80\x99" "Brien") && !strcmp(p.keys[b].name, "O\xE2\x80\x99" "Brien"), "a Guest renames itself, as typed");
    CHECK(!strcmp(p.keys[a].name, "phone") && saves == 1, "only the caller's name changes, saved once");
    saves = 0;
    CHECK(same(p.rename(b, "\x01\n\t"), "a name is needed") && !strcmp(p.keys[b].name, "O\xE2\x80\x99" "Brien") && saves == 0,
          "a name of only control characters: refused, nothing changed"); }

  { HubPeople p = fresh(); int a = addIn(p, 1, true);
    p.rename(a, mom);
    uint8_t wid[8], wkey[32] = {7}; idOf(2, wid);
    int st = 0; const char *err = nullptr;
    int w = p.pairPlace(true, st, err);
    p.pairTake(w, true, false, wid, wkey, "Den\\Kid");          // a Join request
    std::string want = "{\"ok\":1,\"keys\":[{\"cid\":\"0100000000000000\",\"name\":\"Mom\xE2\x80\x99s \\\"caf\xC3\xA9\\\"\",\"owner\":1,\"me\":1,\"wait\":0,\"code\":\"\",\"all\":1},"
                       "{\"cid\":\"0200000000000000\",\"name\":\"Den\\\\Kid\",\"owner\":0,\"me\":0,\"wait\":1,\"code\":\"c7\"}]}";
    std::string got = p.listJson(a, true, fakeCode);
    CHECK(got == want, "the people list: quotes and \\ escaped, me marked, the join code for an owner");
    if (got != want) printf("  got: %s\n", got.c_str());
    int g = addIn(p, 3, false);
    std::string guest = p.listJson(g, false, fakeCode);
    CHECK(guest.find("\"code\":\"\"},{\"cid\":\"0300000000000000\",\"name\":\"phone\",\"owner\":0,\"me\":1") != std::string::npos &&
          guest.find("c7") == std::string::npos, "a Guest: no join code; its own row marked me");
    memcpy(p.keys[a].name, "Lin\xC3\xA9" "aaaaaaaaaaaaaa", 19);   // an old hub name, cut at 19 bytes inside a character
    p.keys[a].name[18] = '\xC3';
    CHECK(p.listJson(a, true, fakeCode).find("\"name\":\"Lin\xC3\xA9" "aaaaaaaaaaaaa\"") != std::string::npos, "a name cut inside a character: the broken byte is not written"); }
}

static void pairTests() {
  { HubPeople p = fresh(); bool first; const char *err;
    CHECK(p.pairGate(true, first, err) == 403 && first && same(err, "this hub has no owner yet: connect to it"), "no owner: no asking to join");
    CHECK(p.pairGate(false, first, err) == 0 && first, "no owner: the first phone may connect"); }
  { HubPeople p = fresh(); addIn(p, 1, true); bool first; const char *err;
    CHECK(p.pairGate(false, first, err) == 403 && !first && same(err, "this hub has an owner. Ask to join from the app."), "an owner: nobody else claims it");
    CHECK(p.pairGate(true, first, err) == 0, "an owner: others may ask");
    fakeNow += 5000;
    CHECK(p.pairGate(true, first, err) == 429 && same(err, "try again in a few seconds"), "asks: one per 10 s");
    fakeNow += 6000;
    CHECK(p.pairGate(true, first, err) == 0, "asks: again after 10 s"); }
  // A claim (the first owner, until its setup code proves right) holds the hub for 60 s.
  { HubPeople p = fresh(); bool first; const char *err; int st;
    uint8_t id[8], key[32] = {0}; idOf(7, id);
    int s = p.pairPlace(false, st, err);
    p.pairTake(s, false, true, id, key, "");
    CHECK(p.keys[s].used == HK_CLAIM && p.keys[s].role == 1 && !strcmp(p.keys[s].name, "iPhone") && !p.owned(), "claim: held, named iPhone, not the owner yet");
    fakeNow += 59999;
    CHECK(p.pairGate(false, first, err) == 409 && same(err, "someone else is connecting to this hub: try again in a minute"), "claim: others wait within 60 s");
    fakeNow += 1;
    CHECK(p.pairGate(false, first, err) == 0 && !p.keys[s].used, "claim: expires after 60 s, the place goes"); }
  // A claim left for 2^32 ms + 1 s: gone, not "someone else is connecting" (a 32-bit age read it as 1 s old).
  { HubPeople p = fresh(); bool first; const char *err; int st;
    uint8_t id[8], key[32] = {0}; idOf(7, id);
    int s = p.pairPlace(false, st, err);
    p.pairTake(s, false, true, id, key, "");
    fakeNow += (1ULL << 32) + 1000;
    CHECK(p.pairGate(false, first, err) == 0 && !p.keys[s].used, "a claim left for 2^32 ms + 1 s: expired, the place goes"); }
  // A Join request 2^32 ms + 5 s after the last: not "try again in a few seconds".
  { HubPeople p = fresh(); addIn(p, 1, true); bool first; const char *err;
    CHECK(p.pairGate(true, first, err) == 0, "an ask");
    fakeNow += (1ULL << 32) + 5000;
    CHECK(p.pairGate(true, first, err) == 0, "an ask 2^32 ms + 5 s after the last: may go on"); }
  // The right code: the owner. Saved.
  { HubPeople p = fresh(); int st; const char *err; uint8_t id[8], key[32] = {0}; idOf(7, id);
    int s = p.pairPlace(false, st, err); p.pairTake(s, false, true, id, key, "Ann");
    p.pinFails = 3; saves = 0;
    CHECK(p.opened(s, 42) && p.owned() && p.last[s] == 42 && p.pinFails == 0 && saves == 1, "claim: the right code makes the owner");
    CHECK(!p.opened(s, 43) && p.last[s] == 43, "in: a command just moves the counter on");
    CHECK(p.find(id) == s, "find: by id"); }
}

static void lockoutTests() {
  HubPeople p = fresh(); bool first; const char *err; int st;
  uint8_t key[32] = {0};
  for (int n = 1; n <= 5; n++) {
    CHECK(p.pairGate(false, first, err) == 0, "wrong codes: may try again");
    uint8_t id[8]; idOf(n, id);
    int s = p.pairPlace(false, st, err); p.pairTake(s, false, true, id, key, "x");
    CHECK(p.openFailed(s) && !p.keys[s].used, "wrong code: the place goes");
  }
  CHECK(p.pinLock.open(fakeNow) && p.pinFails == 0, "five wrong codes: locked");
  CHECK(p.pairGate(false, first, err) == 429 && same(err, "too many wrong codes: try again in a few minutes"), "locked: no connecting");
  fakeNow += 299999;
  CHECK(p.pairGate(false, first, err) == 429, "locked: still within 5 minutes");
  fakeNow += 1;
  CHECK(p.pairGate(false, first, err) == 0, "locked: open again at 5 minutes");
  fakeNow += 1ULL << 31;
  CHECK(p.pairGate(false, first, err) == 0, "the lock that ran out stays out 2^31 ms later");
  fakeNow += 1ULL << 31;
  CHECK(p.pairGate(false, first, err) == 0, "and 2^32 ms later");
  // Not a claim: a bad key is just refused.
  HubPeople q = fresh(); int s = addIn(q, 1, true);
  CHECK(!q.openFailed(s) && q.keys[s].used == HK_IN && q.pinFails == 0, "a phone that is in with a bad message stays");
  // Four wrong codes then the right one: the count starts again.
  HubPeople r = fresh();
  for (int n = 1; n <= 4; n++) { uint8_t id[8]; idOf(n, id); int t = r.pairPlace(false, st, err); r.pairTake(t, false, true, id, key, "x"); r.openFailed(t); }
  { uint8_t id[8]; idOf(9, id); int t = r.pairPlace(false, st, err); r.pairTake(t, false, true, id, key, "x"); r.opened(t, 1); }
  CHECK(r.pinFails == 0 && !r.pinLock.open(fakeNow), "the right code: wrong codes forgotten");
  // Long uptime: a hub that never locked lets a first phone in.
  for (uint64_t at : {1ULL << 31, 1ULL << 32}) {
    fakeNow = at;
    HubPeople n = fresh();
    CHECK(n.pairGate(false, first, err) == 0 && first, at == 1ULL << 31 ? "never locked, 2^31 ms up: a first phone may connect" : "never locked, 2^32 ms up: a first phone may connect");
  }
  fakeNow = 1000;
}

static void waitingTests() {
  HubPeople p = fresh(); addIn(p, 1, true);
  int st; const char *err;
  int a = addAsked(p, 2);
  fakeNow += 1000;
  int b = addAsked(p, 3);
  CHECK(a >= 0 && b >= 0 && p.role(a) == HUB_WAITING && p.keys[a].used == HK_ASKED, "two may wait");
  CHECK(p.pairPlace(true, st, err) < 0 && st == 429 && same(err, "two requests are waiting already. Try again later."), "a third waits for room");
  fakeNow += 600001;
  CHECK(p.pairPlace(true, st, err) == a, "after 10 minutes a new ask takes the oldest place");
  { HubPeople q = fresh(); addIn(q, 1, true);
    int c = addAsked(q, 2);
    addAsked(q, 3);
    fakeNow += (1ULL << 32) + 1000;
    CHECK(q.pairPlace(true, st, err) == c, "two asks waiting for 2^32 ms + 1 s: a new ask takes an old place, not 429"); }
  saves = 0;
  p.forget(b);
  CHECK(!p.keys[b].used && saves == 1, "a waiting phone that leaves is forgotten");
  // No room: eight places.
  HubPeople f = fresh();
  for (int n = 1; n <= HUB_KEYS; n++) addIn(f, n, n == 1);
  CHECK(f.pairPlace(false, st, err) < 0 && st == 403 && same(err, "no room for another phone"), "no room for a ninth");
}

static void peopleOpTests() {
  uint8_t id[8];
  // The only owner can't leave while others remain.
  { HubPeople p = fresh(); int o = addIn(p, 1, true); int u = addIn(p, 2, false);
    PeopleResult r = p.apply(PO_LEAVE, o);
    CHECK(same(r.err, "you are the hub's only owner: make someone else an owner first, or reset its people") && p.keys[o].used, "the only owner can't leave others behind");
    int w = addAsked(p, 3); (void)w;
    CHECK(!p.apply(PO_LEAVE, u).err && !p.keys[u].used, "a Guest may leave");
    CHECK(p.apply(PO_LEAVE, o).err, "a waiting phone counts as someone left behind");
    idOf(3, id); p.apply(PO_DENY, o, id);
    saves = 0;
    CHECK(!p.apply(PO_LEAVE, o).err && !p.owned() && saves == 1, "the last phone may leave: no owner, saved"); }
  { HubPeople p = fresh(); int o = addIn(p, 1, true); addIn(p, 2, true);
    CHECK(!p.apply(PO_LEAVE, o).err && p.owned(), "one of two owners may leave"); }
  // Revoke and makeowner never leave zero owners.
  { HubPeople p = fresh(); int o = addIn(p, 1, true); int u = addIn(p, 2, false);
    idOf(1, id);
    CHECK(same(p.apply(PO_UNOWNER, o, id).err, "the hub needs an owner: make someone else an owner first") && p.keys[o].role == 1, "the last owner stays an owner");
    CHECK(same(p.apply(PO_REVOKE, o, id).err, "you cannot remove yourself") && p.keys[o].used, "you cannot remove yourself");
    idOf(2, id);
    CHECK(!p.apply(PO_MAKEOWNER, o, id).err && p.keys[u].role == 1 && owners(p) == 2, "make a second owner");
    idOf(1, id);
    CHECK(!p.apply(PO_REVOKE, u, id).err && !p.keys[o].used && owners(p) == 1, "an owner removes another");
    idOf(2, id);
    CHECK(p.apply(PO_UNOWNER, u, id).err && owners(p) == 1, "still never zero owners");
    idOf(9, id);
    CHECK(same(p.apply(PO_REVOKE, u, id).err, "no such phone"), "revoke: no such phone"); }
  // Approve and deny: only a phone that waits.
  { HubPeople p = fresh(); int o = addIn(p, 1, true); int u = addIn(p, 2, false);
    int a = addAsked(p, 3);
    p.last[a] = 99;
    idOf(2, id);
    CHECK(same(p.apply(PO_APPROVE, o, id).err, "no such phone") && p.keys[u].role == 0, "approve: only one that waits");
    idOf(3, id);
    PeopleResult r = p.apply(PO_APPROVE, o, id, true);
    CHECK(!r.err && !strcmp(r.name, "asker") && p.role(a) == HUB_OWNER && p.last[a] == 99,
          "approve as an owner, its counter kept (a frame it sent while waiting stays stale)");
    fakeNow += 20000;
    int b = addAsked(p, 4); idOf(4, id);
    CHECK(!p.apply(PO_APPROVE, o, id, false).err && p.role(b) == HUB_GUEST, "approve as a Guest");
    fakeNow += 20000;
    int c = addAsked(p, 5); idOf(5, id);
    CHECK(!p.apply(PO_DENY, o, id).err && !p.keys[c].used, "deny: the place goes"); }
  // Reset: everyone goes, the next phone becomes the owner.
  { HubPeople p = fresh(); int o = addIn(p, 1, true); addIn(p, 2, false); bool first; const char *err;
    CHECK(!p.apply(PO_RESET, o).err && !p.owned(), "reset: nobody left");
    fakeNow += 70000;
    CHECK(p.pairGate(false, first, err) == 0 && first, "reset: a new first owner may connect"); }
}

// ---- Hub access: a fake hub with 3 controllers (A, B, C; D comes later), each a scripted controller behind the seam
struct FakeCtrl {
  CtrlReach reach = CR_IN;
  bool answers = true;                           // false: asleep (no answer at all)
  bool oldFw = false;                            // older firmware: the hub's key is refused /api/approve
  bool full = false;                             // no room for another phone
  std::vector<std::string> waiting, in, owners;  // phone ids (hex) asked, in, and in as Owners
  std::string lastName;                          // the name on the last Join request
};
struct FakeHub : PeopleSeam {
  std::vector<std::pair<std::string, FakeCtrl>> ctrls;
  std::vector<std::string> sent;                 // "<ctrl> <command>", in order
  int locks = 0, held = 0, nextCid = 0x10;
  bool heldWhileAsking = false;
  FakeHub() { for (const char *c : {"aaaaaaaaaaaa", "bbbbbbbbbbbb", "cccccccccccc"}) ctrls.push_back({c, FakeCtrl()}); }
  FakeCtrl *find(const std::string &id) { for (auto &c : ctrls) if (c.first == id) return &c.second; return nullptr; }
  void lock() override { locks++; held++; }
  void unlock() override { held--; }
  CtrlReach reach(const std::string &id) override { FakeCtrl *c = find(id); return c ? c->reach : CR_UNKNOWN; }
  int ask(const std::string &id, const std::string &body, std::string &ans) override {
    heldWhileAsking = heldWhileAsking || held;
    FakeCtrl *c = find(id);
    sent.push_back(id + " ask");
    if (!c || !c->answers) return 0;
    if (c->full) { ans = "{\"err\":\"no room for another phone\"}"; return 403; }
    char cid[17]; snprintf(cid, sizeof cid, "00000000000000%02x", nextCid++);
    c->waiting.push_back(cid);
    c->lastName = flatStr(body, "name");
    ans = std::string("{\"pub\":\"PUB\",\"cid\":\"") + cid + "\",\"check\":\"0011\",\"owner\":0,\"wait\":1,\"topic\":\"t\"}";
    return 200;
  }
  std::string command(const std::string &id, const std::string &cmd) override {
    heldWhileAsking = heldWhileAsking || held;
    FakeCtrl *c = find(id);
    sent.push_back(id + " " + cmd);
    if (!c || !c->answers) return "";
    size_t q = cmd.find('?');
    std::string path = cmd.substr(0, q), query = cmd.substr(q + 1), cid = queryValue(query, "cid");
    auto drop = [](std::vector<std::string> &v, const std::string &x) { size_t n = v.size(); v.erase(std::remove(v.begin(), v.end(), x), v.end()); return n != v.size(); };
    if (path == "/api/approve") {
      if (c->oldFw) return "{\"ok\":0,\"err\":\"only the owner can do that\"}";
      if (!drop(c->waiting, cid)) return "{\"ok\":0,\"err\":\"no such request\"}";
      c->in.push_back(cid);
      if (queryValue(query, "owner") == "1") c->owners.push_back(cid);
      return "{\"ok\":1}";
    }
    if (path == "/api/revoke") { bool had = drop(c->in, cid); had = drop(c->waiting, cid) || had; drop(c->owners, cid); return had ? "{\"ok\":1,\"proof\":\"\"}" : "{\"ok\":0,\"err\":\"no such phone\"}"; }
    if (path == "/api/makeowner") {
      if (std::find(c->in.begin(), c->in.end(), cid) == c->in.end()) return "{\"ok\":0,\"err\":\"no such phone\"}";
      drop(c->owners, cid);
      if (queryValue(query, "on") == "1") c->owners.push_back(cid);
      return "{\"ok\":1}";
    }
    return "{\"ok\":0,\"err\":\"unknown command\"}";
  }
  int sentCount(const std::string &what) const { int n = 0; for (auto &s : sent) if (s.find(what) != std::string::npos) n++; return n; }
};
static const char *A = "aaaaaaaaaaaa", *B = "bbbbbbbbbbbb", *C = "cccccccccccc", *D = "dddddddddddd";
static std::string cmdOf(HubPeople &p, FakeHub &h, int slot, const std::string &cmd, bool *announce = nullptr) {
  size_t q = cmd.find('?');
  PeopleAnswer a = peopleCommand(p, h, slot, cmd.substr(0, q), q == std::string::npos ? "" : cmd.substr(q + 1), fakeCode);
  if (announce) *announce = a.announce;
  CHECK(a.handled && h.held == 0, "a people command: handled, the lock given back");
  return a.json;
}
static std::string hex8(uint8_t n) { uint8_t id[8]; idOf(n, id); return hexOf(id, 8); }
// The Owner (phone 1) lets phone `n` in: as an Owner, or a Guest with the rooms in `rooms` ("all=1" or "ids=...").
static int letIn(HubPeople &p, FakeHub &h, uint8_t n, bool asOwner, const std::string &rooms) {
  fakeNow += 20000;
  int s = addAsked(p, n);
  CHECK(cmdOf(p, h, 0, "/api/approve?cid=" + hex8(n) + "&ok=1&owner=" + (asOwner ? "1" : "0") + "&" + rooms) == "{\"ok\":1}", "let in");
  return s;
}
static bool joined(const std::string &ans) { return ans.find("\"cid\":\"") != std::string::npos && ans.find("\"wait\":0") != std::string::npos; }
static std::string why(const std::string &ans) { return flatStr(ans, "why"); }
static int grantsOf(const HubPeople &p, uint8_t n, uint8_t pend = 255) {
  uint8_t id[8]; idOf(n, id);
  int k = 0;
  for (auto &g : p.access.grants) if (g.used && !memcmp(g.phone, id, 8) && (pend == 255 || g.pend == pend)) k++;
  return k;
}

static void accessTests() {
  CHECK(sizeof(HubKey) * HUB_KEYS == 8 * 62, "hkeys keeps its size: keysBegin would forget every phone otherwise");
  // Rooms in a command.
  { Rooms r = roomsOf("all=1&ids=aaaaaaaaaaaa"); CHECK(r.all, "all=1: all, ids ignored");
    r = roomsOf("ids=aaaaaaaaaaaa,bbbbbbbbbbbb,short");
    CHECK(!r.all && r.n == 2 && !strcmp(r.ids[1], B), "ids=a,b: those two, a bad id left out");
    CHECK(roomsOf("").all, "neither: all (an older app)"); }

  // Join as Owner: every controller, the ids ignored.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, true, "ids=" + std::string(A));
    CHECK(p.role(s) == HUB_OWNER && p.mayUse(s, A) && p.mayUse(s, B) && p.mayUse(s, C) && p.mayUse(s, D), "an Owner may use all 3, and one added later");
    std::string ans = cmdOf(p, h, s, "/api/join?id=" + std::string(B) + "&pub=KEY");
    CHECK(joined(ans) && ans.find("\"owner\":1") != std::string::npos, "an Owner joins B: the controller's answer, in, an Owner");
    CHECK(h.find(B)->owners.size() == 1 && h.sentCount("&owner=1") == 1 && !h.heldWhileAsking, "let in as an Owner there, never asked with the lock held");
    CHECK(h.find(B)->lastName == "asker", "the name sent is the one the hub holds for that phone");
    CHECK(p.roomsJson(s) == ",\"all\":1", "an Owner's access reads all"); }

  // Join as Guest with all.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    CHECK(p.role(s) == HUB_GUEST && p.mayUse(s, A) && p.mayUse(s, B) && p.mayUse(s, C) && p.mayUse(s, D), "a Guest with all: all 3, and a 4th later");
    for (const char *c : {A, B, C}) CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY")), "a Guest joins each");
    CHECK(grantsOf(p, 2) == 3 && h.find(A)->owners.empty() && h.find(A)->in.size() == 1, "3 grants, a Guest on each");
    h.ctrls.push_back({D, FakeCtrl()});
    CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(D) + "&pub=KEY")), "a controller added later: joined too");
    CHECK(cmdOf(p, h, s, "/api/keys").find("\"all\":1") != std::string::npos, "its own row carries all"); }

  // Guest limited to one controller.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "ids=" + std::string(B));
    CHECK(p.mayUse(s, B) && !p.mayUse(s, A) && !p.mayUse(s, C) && !p.mayUse(s, D), "B only: not A, C, nor one added later");
    CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(B) + "&pub=KEY")), "joins B");
    std::string no = cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY");
    CHECK(why(no) == "access" && h.sentCount(std::string(A) + " ask") == 0, "A: refused (access), the controller never asked");
    std::string list = cmdOf(p, h, 0, "/api/keys");
    CHECK(list.find("\"all\":0,\"ids\":[\"bbbbbbbbbbbb\"]") != std::string::npos, "the Owner sees its rooms");
    CHECK(cmdOf(p, h, s, "/api/keys").find("\"all\":1") == std::string::npos, "the Guest sees its own (not the Owner's)"); }

  // Remove a person with grants on 3 controllers; one does not answer.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    for (const char *c : {A, B, C}) cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY");
    std::vector<std::string> ids;
    for (const char *c : {A, B, C}) ids.push_back(h.find(c)->in[0]);
    h.find(C)->answers = false;
    h.sent.clear();
    CHECK(cmdOf(p, h, 0, "/api/revoke?cid=" + hex8(2)) == "{\"ok\":1}" && !p.keys[s].used, "removed from the hub");
    CHECK(h.sentCount(std::string(A) + " /api/revoke?cid=" + ids[0]) == 1 && h.sentCount(std::string(B) + " /api/revoke?cid=" + ids[1]) == 1 &&
          h.sentCount(std::string(C) + " /api/revoke?cid=" + ids[2]) == 1, "3 revoke jobs, each with that controller's id");
    CHECK(h.find(A)->in.empty() && h.find(B)->in.empty() && grantsOf(p, 2) == 1 && grantsOf(p, 2, GP_REVOKE) == 1, "C did not answer: its job stays");
    std::vector<Job> js = p.jobs(C);
    CHECK(js.size() == 1 && js[0].cmd == "/api/revoke?cid=" + ids[2] && p.jobs(A).empty(), "it comes back for C, and only C");
    h.find(C)->answers = true;
    runJobs(p, h, C);
    CHECK(h.find(C)->in.empty() && grantsOf(p, 2) == 0 && p.jobs().empty(), "C checks in: confirmed, nothing left");
    h.find(A)->reach = CR_QUIET;
    p.grantAdd(p.keys[0].id, A, p.keys[0].id, 1, GP_ROLE);
    h.sent.clear();
    runJobs(p, h);
    CHECK(h.sent.empty() && p.jobs(A).size() == 1, "a controller not heard from lately is not asked: it gets the job when it checks in"); }

  // Make Guest, then Make Owner: role jobs on each grant.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, true, "all=1");
    for (const char *c : {A, B}) cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY");
    h.sent.clear();
    CHECK(cmdOf(p, h, 0, "/api/makeowner?cid=" + hex8(2) + "&on=0") == "{\"ok\":1}" && p.role(s) == HUB_GUEST, "Make Guest");
    CHECK(h.sentCount("&on=0") == 2 && h.find(A)->owners.empty() && h.find(B)->owners.empty() && p.jobs().empty(), "a Guest on both controllers");
    CHECK(p.roomsJson(s) == ",\"all\":1", "made a Guest, it keeps every room");
    CHECK(cmdOf(p, h, 0, "/api/makeowner?cid=" + hex8(2) + "&on=1") == "{\"ok\":1}" && h.sentCount("&on=1") == 2 && h.find(A)->owners.size() == 1,
          "Make Owner: an Owner on both");
    cmdOf(p, h, 0, "/api/makeowner?cid=" + hex8(2) + "&on=1");
    CHECK(h.sentCount("&on=1") == 2, "already an Owner: no new jobs"); }

  // Untick a room for a Guest.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    for (const char *c : {A, B, C}) cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY");
    h.sent.clear();
    CHECK(cmdOf(p, h, 0, "/api/access?cid=" + hex8(2) + "&ids=" + A + "," + C) == "{\"ok\":1}", "B unticked");
    CHECK(h.sent.size() == 1 && h.sentCount(std::string(B) + " /api/revoke") == 1 && grantsOf(p, 2) == 2, "one revoke job, for B only");
    CHECK(!p.mayUse(s, B) && p.mayUse(s, A), "B is no longer its");
    CHECK(cmdOf(p, h, 0, "/api/access?cid=" + hex8(1) + "&ids=" + A) == "{\"ok\":0,\"err\":\"an owner can use every room\"}", "an Owner's rooms cannot be cut");
    CHECK(cmdOf(p, h, 0, "/api/access?cid=" + hex8(9) + "&all=1").find("no such phone") != std::string::npos, "an unknown phone");
    CHECK(cmdOf(p, h, 0, "/api/access?cid=zz&all=1").find("bad id") != std::string::npos, "a bad id"); }

  // Leave and reset people.
  { HubPeople p = fresh(); FakeHub h; int o = addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1"), t = letIn(p, h, 3, false, "all=1");
    for (const char *c : {A, B}) { cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY"); cmdOf(p, h, t, "/api/join?id=" + std::string(c) + "&pub=KEY"); }
    p.grantAdd(p.keys[o].id, A, p.keys[o].id, 1, GP_NONE);
    h.find(A)->in.push_back(hex8(1));
    h.sent.clear();
    bool announce = false;
    CHECK(cmdOf(p, h, s, "/api/leave", &announce) == "{\"ok\":1}" && announce && h.sentCount("/api/revoke") == 2 && grantsOf(p, 2) == 0, "leave: its 2 keys go");
    h.sent.clear();
    CHECK(cmdOf(p, h, o, "/api/resetpeople", &announce) == "{\"ok\":1}" && announce && h.sentCount("/api/revoke") == 3 && grantsOf(p, 3) == 0 && grantsOf(p, 1) == 0,
          "reset people: every key of every phone that goes");
    CHECK(h.find(A)->in.empty() && h.find(B)->in.empty() && !p.owned(), "nothing left on the controllers"); }

  // A second join by the same phone on one controller: its old key goes first.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY");
    std::string first = h.find(A)->in[0];
    h.sent.clear();
    CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY2")), "joined again");
    CHECK(h.sent.size() >= 2 && h.sent[0] == std::string(A) + " /api/revoke?cid=" + first && h.sent[1] == std::string(A) + " ask", "the old id revoked first");
    CHECK(grantsOf(p, 2) == 1 && h.find(A)->in.size() == 1 && h.find(A)->in[0] != first, "one key left there: the new one");
    h.find(A)->answers = false;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY3")) == "asleep" && grantsOf(p, 2) == 1, "the old one not answered: asleep, kept"); }

  // Why not: asleep, update, full, access.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    h.find(A)->answers = false;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY")) == "asleep" && grantsOf(p, 2) == 0, "no answer: asleep");
    h.find(B)->oldFw = true;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(B) + "&pub=KEY")) == "update" && grantsOf(p, 2) == 0, "older firmware: update");
    h.find(C)->full = true;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(C) + "&pub=KEY")) == "full", "a full controller: full");
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(D) + "&pub=KEY")) == "access", "not on this hub: access");
    h.ctrls.push_back({D, FakeCtrl()}); h.find(D)->reach = CR_NOT_IN;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(D) + "&pub=KEY")) == "asleep", "the hub not let in there yet: asleep (it will be)");
    CHECK(why(cmdOf(p, h, s, "/api/join?id=short&pub=KEY")) == "access" && why(cmdOf(p, h, s, "/api/join?id=" + std::string(A))) == "access", "a bad request");
    h.find(A)->answers = true;
    // Let in at the controller, but its approve answer lost: that key is to go (a job), and the phone tries again.
    struct Lost : FakeHub { std::string command(const std::string &id, const std::string &cmd) override {
      std::string a = FakeHub::command(id, cmd); return cmd.rfind("/api/approve", 0) == 0 ? "" : a; } } lost;
    lost.ctrls = h.ctrls;
    CHECK(why(cmdOf(p, lost, s, "/api/join?id=" + std::string(A) + "&pub=KEY")) == "asleep" && grantsOf(p, 2, GP_REVOKE) == 1, "approve not answered: asleep, the key a job");
    for (int g = 0; g < HUB_GRANTS; g++) if (!p.access.grants[g].used) p.access.grants[g].used = 9;
    CHECK(why(cmdOf(p, h, s, "/api/join?id=" + std::string(B) + "&pub=KEY")) == "full", "no room for another grant: full");
    CHECK(!p.grantAdd(p.keys[s].id, B, p.keys[s].id, 0, GP_NONE), "and grantAdd says so"); }

  // /api/have: an Owner's own key, noted and made an Owner there.
  { HubPeople p = fresh(); FakeHub h; int o = addIn(p, 1, true);
    h.find(A)->in.push_back("00000000000000ee");
    CHECK(!hubPermit("/api/have", HUB_OWNER) && same(hubPermit("/api/have", HUB_GUEST), "only the hub's owner can do that"), "a Guest may not say which key is whose");
    CHECK(cmdOf(p, h, o, "/api/have?id=" + std::string(A) + "&cid=00000000000000ee") == "{\"ok\":1}" && grantsOf(p, 1) == 1, "noted");
    CHECK(h.sentCount("/api/makeowner?cid=00000000000000ee&on=1") == 1 && h.find(A)->owners.size() == 1 && p.jobs().empty(), "and an Owner there");
    h.sent.clear();
    CHECK(cmdOf(p, h, o, "/api/have?id=" + std::string(A) + "&cid=00000000000000ee") == "{\"ok\":1}" && h.sent.empty(), "said again: nothing new");
    h.find(A)->in.push_back("00000000000000ef");
    CHECK(cmdOf(p, h, o, "/api/have?id=" + std::string(A) + "&cid=00000000000000ef") == "{\"ok\":1}" && h.sentCount("/api/revoke?cid=00000000000000ee") == 1 &&
          grantsOf(p, 1) == 1, "another key there: the old one goes");
    CHECK(cmdOf(p, h, o, "/api/have?id=x&cid=00000000000000ef").find("bad id") != std::string::npos &&
          cmdOf(p, h, o, "/api/have?id=" + std::string(A) + "&cid=zz").find("bad id") != std::string::npos, "bad ids"); }

  // A hub updated from 0.3.20: hkeys, no hacc. Every phone in, each with all, no grants.
  { HubPeople p = fresh(); addIn(p, 1, true); int g = addIn(p, 2, false);
    CHECK(p.mayUse(g, A) && p.mayUse(g, D) && p.roomsJson(g) == ",\"all\":1" && p.jobs().empty(), "no hacc: all, no grants");
    memcpy(p.access.acc[g].id, p.keys[g].id, 8);
    strncpy(p.access.acc[g].ids[0], A, 12);
    CHECK(!p.mayUse(g, B) && p.mayUse(g, A), "with its own access: as kept");
    p.keys[g].id[1] = 7;
    CHECK(p.mayUse(g, B), "access kept for another phone in that place: read as all"); }

  // A job settled while the grant changed under it is left alone; a role job for a phone gone there drops the grant.
  { HubPeople p = fresh(); addIn(p, 1, true); uint8_t cid[8]; idOf(0x40, cid);
    p.grantAdd(p.keys[0].id, A, cid, 1, GP_ROLE);
    std::vector<Job> js = p.jobs();
    p.access.grants[js[0].g].role = 0;
    p.jobDone(js[0], "{\"ok\":1}");
    CHECK(p.access.grants[js[0].g].pend == GP_ROLE, "changed meanwhile: the job stays");
    js = p.jobs();
    p.jobDone(js[0], "{\"ok\":0,\"err\":\"no such phone\"}");
    CHECK(!p.access.grants[js[0].g].used, "no such phone there: the grant goes"); }
  // A refused removal is kept, never taken as done (#305 review M2): the removed phone's key may still work there.
  { HubPeople p = fresh(); addIn(p, 1, true); uint8_t phone[8], cid[8]; idOf(2, phone); idOf(0x41, cid);
    p.grantAdd(phone, A, cid, 0, GP_REVOKE);
    for (const char *refusal : {"{\"ok\":0,\"err\":\"not paired\"}", "{\"ok\":0,\"err\":\"only the owner can do that\"}",
                                "{\"ok\":0,\"err\":\"the Tilt Hub cannot do that\"}", "{\"ok\":0,\"err\":\"that is the only owner\"}", ""}) {
      std::vector<Job> js = p.jobs(A);
      p.jobDone(js[0], refusal);
      CHECK(p.jobs(A).size() == 1 && p.access.grants[js[0].g].pend == GP_REVOKE, refusal[0] ? refusal : "no answer: the job stays");
    }
    std::vector<Job> js = p.jobs(A);
    p.jobDone(js[0], "{\"ok\":1,\"proof\":\"\"}");
    CHECK(p.jobs().empty() && !p.access.grants[js[0].g].used, "done (ok 1): settled"); }

  // hubPermit: a Guest may join; not change access or keys; a waiting phone neither.
  CHECK(!hubPermit("/api/join", HUB_GUEST) && same(hubPermit("/api/access", HUB_GUEST), "only the hub's owner can do that"), "a Guest may join, not change access");
  CHECK(same(hubPermit("/api/join", HUB_WAITING), "waiting") && same(hubPermit("/api/have", HUB_WAITING), "waiting"), "a waiting phone: neither");
  // Not a people command: handed back.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    PeopleAnswer a = peopleCommand(p, h, 0, "/api/net", "", fakeCode);
    CHECK(!a.handled && h.held == 0, "not a people command: not handled, the lock given back");
    CHECK(cmdOf(p, h, 0, "/api/keyname?name=Ann") == "{\"ok\":1}" && cmdOf(p, h, 0, "/api/keyname?name=").find("a name is needed") != std::string::npos, "rename");
    CHECK(cmdOf(p, h, 0, "/api/approve?cid=zz&ok=1").find("bad id") != std::string::npos, "approve: a bad id");
    addIn(p, 2, false);
    CHECK(cmdOf(p, h, 0, "/api/leave").find("you are the hub's only owner") != std::string::npos, "the only owner may not leave others behind"); }
}

// ---- a new controller replaces an old one (#353): it takes the old one's place in each Guest's chosen rooms
static void replaceTests() {
  // A Guest with rooms A and B: D in A's place, the save hook once.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "ids=" + std::string(A) + "," + B);
    saves = 0;
    p.ctrlReplaced(A, D);
    CHECK(cmdOf(p, h, 0, "/api/keys").find("\"all\":0,\"ids\":[\"dddddddddddd\",\"bbbbbbbbbbbb\"]") != std::string::npos, "its row lists D and B");
    CHECK(p.mayUse(s, D) && !p.mayUse(s, A) && p.mayUse(s, B), "it may use D, not A");
    CHECK(saves == 1, "saved once"); }
  // A Guest that has D ticked already: D once, A gone.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "ids=" + std::string(A) + "," + D);
    p.ctrlReplaced(A, D);
    CHECK(p.roomsJson(s) == ",\"all\":0,\"ids\":[\"dddddddddddd\"]" && !p.mayUse(s, A), "D once, not A"); }
  // A Guest with a grant on A and on B: the one on A becomes a removal job, B's stays; A comes back and it is settled.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "ids=" + std::string(A) + "," + B);
    for (const char *c : {A, B}) CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(c) + "&pub=KEY")), "joins A and B");
    std::string onA = h.find(A)->in[0];
    h.find(A)->answers = false;                  // the old one is away
    p.ctrlReplaced(A, D);
    std::vector<Job> js = p.jobs(A);
    CHECK(js.size() == 1 && js[0].cmd == "/api/revoke?cid=" + onA, "its grant on A: a removal job with its cid");
    CHECK(p.jobs(B).empty() && grantsOf(p, 2, GP_NONE) == 1, "its grant on B as before");
    runJobs(p, h);
    CHECK(p.jobs(A).size() == 1, "A not answering: the job is kept");
    h.find(A)->answers = true;                   // the old controller comes back
    runJobs(p, h, A);
    CHECK(h.find(A)->in.empty() && p.jobs().empty() && grantsOf(p, 2) == 1, "A back: the revoke sent and settled"); }
  // A Guest with all rooms, an Owner (each with a grant on A) and a waiting phone: nothing changes, no save.
  { HubPeople p = fresh(); FakeHub h; int o = addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "all=1");
    CHECK(joined(cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY")), "the Guest with all joins A");
    p.grantAdd(p.keys[o].id, A, p.keys[o].id, 1, GP_NONE);
    addAsked(p, 3);
    HubAccessFile before = p.access;
    saves = 0;
    p.ctrlReplaced(A, D);
    CHECK(!memcmp(&before, &p.access, sizeof before) && saves == 0, "rooms and grants as they were, no save");
    CHECK(p.mayUse(s, A) && p.mayUse(s, D) && p.mayUse(o, A), "all rooms: A and D both"); }
  // A removal job already waiting for A (a person removed earlier): still there.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    int s = letIn(p, h, 2, false, "ids=" + std::string(A));
    letIn(p, h, 3, false, "ids=" + std::string(A));
    uint8_t gone[8], cid[8]; idOf(9, gone); idOf(0x50, cid);
    p.grantAdd(gone, A, cid, 0, GP_REVOKE);
    p.ctrlReplaced(A, D);
    std::vector<Job> js = p.jobs(A);
    CHECK(js.size() == 1 && js[0].cmd == "/api/revoke?cid=" + hexOf(cid, 8), "the earlier removal still waits for A");
    CHECK(p.mayUse(s, D) && !p.mayUse(s, A), "and the Guest moved"); }
  // An id nobody has: nothing changes, no save.
  { HubPeople p = fresh(); FakeHub h; addIn(p, 1, true);
    letIn(p, h, 2, false, "ids=" + std::string(A));
    HubAccessFile before = p.access;
    saves = 0;
    p.ctrlReplaced(C, D);
    CHECK(!memcmp(&before, &p.access, sizeof before) && saves == 0, "nobody had C: nothing changes"); }
}

// ---- an id has one spelling (#349): lower-case hex, as hexOf writes it; any other spelling is "bad id"
static void strictIdTests() {
  { HubPeople p = fresh(); FakeHub h; int o = addIn(p, 1, true); addIn(p, 0xab, false); addAsked(p, 0xac);
    std::string up = hex8(0xab), waits = hex8(0xac);
    for (char &c : up) c = (char)toupper((unsigned char)c);
    for (char &c : waits) c = (char)toupper((unsigned char)c);
    CHECK(up == "AB00000000000000", "the id in upper case");
    HubKey keys[HUB_KEYS]; HubAccessFile access;
    memcpy(keys, p.keys, sizeof keys); memcpy(&access, &p.access, sizeof access);
    int before = saves;
    for (const std::string &cmd : {"/api/approve?ok=1&cid=" + waits, "/api/approve?ok=0&cid=" + waits, "/api/revoke?cid=" + up,
                                   "/api/makeowner?on=1&cid=" + up, "/api/access?all=1&cid=" + up, "/api/have?id=" + std::string(A) + "&cid=" + up,
                                   "/api/revoke?cid=+" + up.substr(1), "/api/revoke?cid=%20" + hex8(0xab).substr(1)})
      CHECK(cmdOf(p, h, o, cmd) == "{\"ok\":0,\"err\":\"bad id\"}", (cmd + ": bad id").c_str());
    CHECK(!memcmp(keys, p.keys, sizeof keys) && !memcmp(&access, &p.access, sizeof access) && saves == before && h.sent.empty(),
          "nothing changed, saved or sent"); }
  // A controller that answers a join with its cid in upper case: a bad answer, nothing let in.
  { HubPeople p = fresh(); addIn(p, 1, true);
    struct Upper : FakeHub { int ask(const std::string &id, const std::string &body, std::string &ans) override {
      int st = FakeHub::ask(id, body, ans);
      size_t at = ans.find("\"cid\":\"");
      if (at != std::string::npos) ans.replace(at + 7, 16, "AB000000000000CD");
      return st; } } h;
    int s = letIn(p, h, 2, false, "all=1");
    h.sent.clear();
    std::string ans = cmdOf(p, h, s, "/api/join?id=" + std::string(A) + "&pub=KEY");
    CHECK(ans.find("a bad answer") != std::string::npos && why(ans) == "asleep", "an upper-case cid: a bad answer");
    CHECK(h.sentCount("/api/approve") == 0 && grantsOf(p, 2) == 0, "no approve sent, nothing noted"); }
}

// ---- update files
static std::vector<uint8_t> readBin(const std::string &name) {
  std::ifstream f("files/" + name, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static uint8_t PUB[65];
static void loadPub() {
  std::ifstream f("files/test-key.pub.hex");
  std::string h; f >> h;
  CHECK(unhex(h, PUB, 65), "the test key is 65 bytes of lower-case hex");
}
static const char *stage(const std::vector<uint8_t> &f, const char *running, bool &delta) { MemReader r(f.data(), f.size()); return stageCheck(r, f.size(), running, PUB, delta); }
static int hubFile(const std::vector<uint8_t> &f, const char *running, const char *&err, char *ver) { MemReader r(f.data(), f.size()); return hubFileCheck(r, f.size(), running, PUB, err, ver); }

static void fileTests() {
  loadPub();
  std::vector<uint8_t> full = readBin("tilt-2.3.0.bin.signed"), older = readBin("tilt-2.2.0.bin.signed"), patch = readBin("tilt-2.3.0.bin.patch");
  std::vector<uint8_t> hub = readBin("hub-0.3.5.bin.signed"), hubOld = readBin("hub-0.3.4.bin.signed");
  CHECK(full.size() > 3000 && patch.size() > 1000 && hub.size() > 3000 && PUB[0] == 4, "the test files are there (make_files.sh)");
  bool delta = true;
  { MemReader r(full.data(), full.size()); CHECK(checkSignedFile(r, full.size(), SIG_MAGIC, PUB), "a file release_firmware.py signed checks"); }
  { MemReader r(full.data(), full.size()); CHECK(!checkSignedFile(r, full.size(), SIG_MAGIC, FW_SIGN_PUB), "not with another key"); }
  CHECK(!stage(full, "2.2.0", delta) && !delta, "full file: newer than it runs");
  CHECK(!stage(full, "2.3.0", delta), "full file: the same version");
  CHECK(!stage(full, "", delta), "full file: what it runs is not known");
  CHECK(same(stage(older, "2.3.0", delta), "that firmware is older than the one it runs"), "full file: older");
  CHECK(!stage(patch, "2.2.0", delta) && delta, "patch: signed, taken (the controller checks its version)");
  CHECK(!stage(patch, "9.0.0", delta) && delta, "patch: no version check here");
  // Truncated.
  { std::vector<uint8_t> t(full.begin(), full.end() - 1);
    CHECK(same(stage(t, "2.2.0", delta), "the file's signature is not valid"), "truncated: one byte short");
    std::vector<uint8_t> h(full.begin(), full.begin() + 999);
    CHECK(same(stage(h, "2.2.0", delta), "that is not a firmware file"), "truncated: under 1000 bytes"); }
  // Wrong magic: a full file named a patch, a patch named a full file, a changed magic.
  { std::vector<uint8_t> m = full; m[m.size() - 1] = '2';
    CHECK(same(stage(m, "2.2.0", delta), "the file's signature is not valid"), "wrong magic");
    std::vector<uint8_t> asDelta = full; memcpy(&asDelta[asDelta.size() - 8], DLT_MAGIC, 8);
    CHECK(same(stage(asDelta, "2.2.0", delta), "the file's signature is not valid"), "a full file with the patch magic");
    std::vector<uint8_t> noHead = patch; noHead[0] = 0xE9;
    CHECK(same(stage(noHead, "2.2.0", delta), "the file's signature is not valid") && !delta, "a patch without its header is checked as a full file");
    MemReader r(patch.data(), patch.size()); CHECK(!checkSignedFile(r, patch.size(), SIG_MAGIC, PUB), "a patch is not a full file"); }
  // One bit flipped anywhere: in the image, in the signature.
  for (size_t at : {(size_t)0x40, full.size() / 2, full.size() - 80, full.size() - 72, full.size() - 40}) {
    std::vector<uint8_t> b = full; b[at] ^= 0x01;
    CHECK(same(stage(b, "2.2.0", delta), "the file's signature is not valid"), "one bit flipped: refused");
  }
  { std::vector<uint8_t> b = patch; b[patch.size() / 2] ^= 0x80;
    CHECK(same(stage(b, "2.2.0", delta), "the file's signature is not valid"), "patch: one bit flipped"); }
  // The hub's own update.
  const char *err = nullptr; char ver[32];
  CHECK(hubFile(hub, "0.3.4", err, ver) == 0 && !strcmp(ver, "0.3.5"), "hub file: newer, taken");
  CHECK(hubFile(hub, "0.3.5", err, ver) == 0, "hub file: the same version");
  CHECK(hubFile(hubOld, "0.3.5", err, ver) == 403 && same(err, "that firmware is older than the one the hub runs"), "hub file: older");
  CHECK(hubFile(full, "0.3.4", err, ver) == 400 && same(err, "that is not a hub firmware file"), "hub file: a controller's file");
  CHECK(hubFile(patch, "0.3.4", err, ver) == 403 && same(err, "the file's signature is not valid"), "hub file: a patch");
  { std::vector<uint8_t> b = hub; b[hub.size() / 2] ^= 0x04;
    CHECK(hubFile(b, "0.3.4", err, ver) == 403 && same(err, "the file's signature is not valid"), "hub file: one bit flipped"); }
  { std::vector<uint8_t> t(hub.begin(), hub.begin() + 500);
    CHECK(hubFile(t, "0.3.4", err, ver) == 403 && same(err, "the file's signature is not valid"), "hub file: truncated"); }
}

// ---- new hub firmware on trial, as the care task runs it (hub_care.h): its first pass 20 s after the start, then every
// 5 s until 90 s, then every 15 s; the link is Wi-Fi and Apple Home; a hub always counts as joined.
struct TrialPass { uint32_t t; TrialVerdict v; };
// up(t): whether Wi-Fi and Apple Home are up at t. refuse: the bootloader refuses every rollback asked for. It stops at
// the first TRIAL_KEEP (the hub is then no longer on trial) or after an hour.
template <class Up> static std::vector<TrialPass> trialRun(Up up, bool refuse) {
  std::vector<TrialPass> out;
  Trial tr;
  for (uint32_t t = 20000; t <= 3600000; t += t < 90000 ? 5000 : 15000) {
    TrialVerdict v = tr.tick(t, up(t), true);
    out.push_back({t, v});
    if (v == TRIAL_ROLLBACK && refuse) tr.rollbackRefused();
    if (v == TRIAL_KEEP) break;
  }
  return out;
}
static int countOf(const std::vector<TrialPass> &r, TrialVerdict v) { int n = 0; for (auto &p : r) if (p.v == v) n++; return n; }
static uint32_t firstOf(const std::vector<TrialPass> &r, TrialVerdict v) { for (auto &p : r) if (p.v == v) return p.t; return 0; }

static void hubTrialTests() {
  { auto r = trialRun([](uint32_t) { return false; }, true);
    bool waitAfter = true;
    for (auto &p : r) if (p.t > 315000 && p.v != TRIAL_WAIT) waitAfter = false;
    CHECK(countOf(r, TRIAL_ROLLBACK) == 1 && firstOf(r, TRIAL_ROLLBACK) == 315000 && waitAfter && r.back().t == 3600000,
          "hub trial: never up, rollback refused: asked once, on the first pass after 5 minutes, then wait for good"); }
  { auto r = trialRun([](uint32_t t) { return t >= 600000; }, true);
    CHECK(countOf(r, TRIAL_ROLLBACK) == 1 && firstOf(r, TRIAL_ROLLBACK) == 315000 && countOf(r, TRIAL_KEEP) == 1 && r.back().t == 675000,
          "hub trial: rollback refused, then up from 10 minutes: kept on the first pass more than a minute later"); }
  { auto r = trialRun([](uint32_t) { return false; }, false);
    bool every = true;
    for (auto &p : r) if (p.t > 300000 && p.v != TRIAL_ROLLBACK) every = false;
    CHECK(every && firstOf(r, TRIAL_ROLLBACK) == 315000 && countOf(r, TRIAL_ROLLBACK) == (int)((3600000 - 315000) / 15000 + 1),
          "hub trial: never up, never refused: rollback asked on every pass after 5 minutes"); }
  { auto r = trialRun([](uint32_t t) { return t >= 20000; }, true);
    CHECK(countOf(r, TRIAL_ROLLBACK) == 0 && r.back().v == TRIAL_KEEP && r.back().t == 85000,
          "hub trial: up from 20 s: kept on the first pass after 80 s"); }
  { auto r = trialRun([](uint32_t t) { return t >= 290000; }, true);   // first seen up on the 300 s pass
    CHECK(countOf(r, TRIAL_ROLLBACK) == 0 && r.back().v == TRIAL_KEEP && r.back().t == 375000,
          "hub trial: up late (290 s) and staying up: no rollback, kept once up for a minute"); }
  { auto r = trialRun([](uint32_t t) { return t >= 20000 && t < 50000; }, false);
    CHECK(countOf(r, TRIAL_KEEP) == 0 && firstOf(r, TRIAL_ROLLBACK) == 315000,
          "hub trial: up at 20 s, down at 50 s for good: rollback on the first pass after 5 minutes"); }
}

int main() {
  permitTests();
  pairTests();
  nameTests();
  lockoutTests();
  waitingTests();
  peopleOpTests();
  accessTests();
  replaceTests();
  strictIdTests();
  fileTests();
  hubTrialTests();
  printf("%d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
