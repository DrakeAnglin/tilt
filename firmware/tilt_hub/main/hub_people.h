// The Tilt Hub's people: who is in, who waits, who owns it, and what each may do. Plain state with an injected clock
// and a save hook, so the rules run on the Mac (firmware/tilt_hub/test/hub_test.cpp). hub_pair.h holds the lock, does the
// crypto and the logging, keeps the flash copy (the save hook) and asks these rules.
//
// The same scheme as a controller's (blinds_matter/main/sec.h), so the app pairs with the hub the same way (its address
// "<hub>/hub"). The first phone is the owner; others ask to join and an owner lets them in. Owners can add controllers
// (the network), add the hub to Apple Home (its code), use backups and let people in.
//
// Hub access (CONTEXT.md): the controllers each person may use, all of them or a chosen few; an Owner always has all.
// A phone that is in asks the hub to join each controller it may use (/api/join): the hub passes its Join request on
// and lets it in there with the hub's own key (docs/adr/0008-the-tilt-hub-lets-people-in.md). The hub notes the
// phone's id on that controller and the role it set (a grant), so a later change (remove, leave, reset, Make Owner,
// Make Guest, a room unticked) reaches every controller: each becomes a job, kept until the controller confirms it.
// A controller that replaces another (/api/replace) takes its place in each person's Hub access (ctrlReplaced).
//
// The first owner (a new hub, or after its people were reset) must know the setup code on the hub's label: it is
// mixed into the key, so a phone with the wrong code makes a key the hub does not share, and its first command fails.
// Until then the place is held for a minute; five wrong codes close connecting for five minutes.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "tilt_hex.h"                            // hexOf, unhex: the one hex writer and reader (blinds_matter/main)
#include "deadline.h"                            // Deadline: the setup code lock (blinds_matter/main)
#include "wire.h"                                // keptName, keyJson, queryValue, jq: a phone's name as typed (blinds_matter/main)

const int HUB_KEYS = 8;
struct HubKey { uint8_t used, role; uint8_t id[8]; uint8_t key[32]; char name[20]; };   // used 1 in, 2 asked, 3 first owner not yet proven; role 1 owner
enum HubKeyUse : uint8_t { HK_FREE = 0, HK_IN = 1, HK_ASKED = 2, HK_CLAIM = 3 };

// ---- Hub access and grants (flash "hacc", apart from "hkeys": keysBegin forgets every phone when that size changes)
const int HUB_CTRLS = 4;                         // controllers on one hub (hub_store.h MAX_CTRL)
const int HUB_GRANTS = 40;                       // 8 phones on 4 controllers, and room for removals not yet confirmed
// Which controllers a person may use. Read only when `id` is the person's own (HubKey id): any other (a hub updated
// from before Hub access, a new place) reads as all.
struct HubAccess { uint8_t id[8]; uint8_t all; char ids[HUB_CTRLS][13]; };
// A phone's key on one controller that the hub made for it (or an Owner said it holds: /api/have), with the role last
// set there. pend: a job the controller has not confirmed yet.
enum GrantPend : uint8_t { GP_NONE = 0, GP_REVOKE = 1, GP_ROLE = 2 };
struct Grant { uint8_t used, role, pend; uint8_t phone[8]; char ctrl[13]; uint8_t cid[8]; };
struct HubAccessFile { HubAccess acc[HUB_KEYS]; Grant grants[HUB_GRANTS]; };
// The rooms in a command: all=1, or ids=a,b (controller ids). Neither: all (as an app from before Hub access sends it).
struct Rooms { bool all = true; int n = 0; char ids[HUB_CTRLS][13] = {}; };
inline Rooms roomsOf(const std::string &query) {
  Rooms r;
  std::string ids = queryValue(query, "ids");
  if (queryValue(query, "all") == "1" || ids.empty()) return r;
  r.all = false;
  for (size_t at = 0; at <= ids.size() && r.n < HUB_CTRLS;) {
    size_t comma = ids.find(',', at);
    std::string one = ids.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
    if (one.size() == 12) strncpy(r.ids[r.n++], one.c_str(), 12);
    if (comma == std::string::npos) break;
    at = comma + 1;
  }
  return r;
}
// A job for one controller: what to send it with the hub's key (ctrlCommand), and which grant it is for.
struct Job { int g; uint8_t pend, role; char ctrl[13]; uint8_t cid[8]; std::string cmd; };

// Who the caller is, for hubPermit.
enum HubRole { HUB_WAITING, HUB_GUEST, HUB_OWNER };
// What a phone may ask the hub. nullptr: allowed. Otherwise the reason it is refused. A phone that waits for an owner
// may only leave (the whole command, as it came); one that is in may see the hub and its people, rename itself, join
// the controllers it may use and leave; an owner may do anything.
inline const char *hubPermit(const std::string &cmd, HubRole role) {
  if (role == HUB_OWNER) return nullptr;
  if (role == HUB_WAITING) return cmd == "/api/leave" ? nullptr : "waiting";
  for (const char *ok : {"/api/info", "/api/keys", "/api/keyname", "/api/leave", "/api/join"}) if (cmd == ok) return nullptr;
  return "only the hub's owner can do that";
}

// What the people commands do (hubCommand).
enum PeopleOp { PO_LEAVE, PO_RESET, PO_APPROVE, PO_DENY, PO_REVOKE, PO_MAKEOWNER, PO_UNOWNER, PO_ACCESS };
struct PeopleResult {
  const char *err;                               // nullptr: done. Otherwise why not (as the app shows it)
  char name[20];                                 // the phone it was about (for the log)
};

struct HubPeople {
  HubKey keys[HUB_KEYS];
  HubAccessFile access;                          // Hub access and grants (flash "hacc", saved with the keys)
  uint64_t claimAt[HUB_KEYS], askAt[HUB_KEYS], lastAsk = 0;   // ms since start (now())
  Deadline pinLock;                              // five wrong setup codes: connecting closed until then
  int pinFails = 0;
  uint64_t last[HUB_KEYS];                       // the newest counter taken from each phone (this start)
  uint64_t (*clock)() = nullptr;                 // ms since start (uptimeMs: 64 bits, never wraps)
  void (*save)(const HubPeople &) = nullptr;     // write keys and access to flash

  HubPeople() { memset(keys, 0, sizeof keys); memset(&access, 0, sizeof access); memset(claimAt, 0, sizeof claimAt); memset(askAt, 0, sizeof askAt); memset(last, 0, sizeof last); }
  uint64_t now() const { return clock(); }
  void saved() { if (save) save(*this); }
  bool owned() const { for (auto &k : keys) if (k.used == HK_IN && k.role == 1) return true; return false; }
  int find(const uint8_t id[8]) const { int s = -1; for (int i = 0; i < HUB_KEYS; i++) if (keys[i].used && !memcmp(keys[i].id, id, 8)) s = i; return s; }
  HubRole role(int slot) const { return keys[slot].used != HK_IN ? HUB_WAITING : keys[slot].role == 1 ? HUB_OWNER : HUB_GUEST; }

  // A phone asks to pair (ask false: the first phone, it becomes the owner) or to join (ask true: it waits for an
  // owner). Before the key exchange: 0 if it may go on (first: no owner yet), else the HTTP status and why not.
  int pairGate(bool ask, bool &first, const char *&err) {
    first = !owned();
    if (ask && first) { err = "this hub has no owner yet: connect to it"; return 403; }
    if (!ask && !first) { err = "this hub has an owner. Ask to join from the app."; return 403; }
    if (!ask) {
      if (pinLock.open(now())) { err = "too many wrong codes: try again in a few minutes"; return 429; }
      bool busy = false;
      for (int i = 0; i < HUB_KEYS; i++) if (keys[i].used == HK_CLAIM) { if (now() - claimAt[i] < 60000) busy = true; else memset(&keys[i], 0, sizeof keys[i]); }
      if (busy) { err = "someone else is connecting to this hub: try again in a minute"; return 409; }
    }
    if (ask && lastAsk && now() - lastAsk < 10000) { err = "try again in a few seconds"; return 429; }
    if (ask) lastAsk = now();
    return 0;
  }
  // After the key exchange: the place for the new phone, or -1 with the HTTP status and why not. At most two wait: a
  // new ask takes the place of one older than 10 minutes.
  int pairPlace(bool ask, int &status, const char *&err) const {
    int slot = -1, waiting = 0;
    for (auto &k : keys) if (k.used == HK_ASKED) waiting++;
    if (ask && waiting >= 2) {
      for (int i = 0; i < HUB_KEYS; i++) if (keys[i].used == HK_ASKED && (!askAt[i] || now() - askAt[i] > 600000)) { slot = i; break; }
      if (slot < 0) { status = 429; err = "two requests are waiting already. Try again later."; return -1; }
    }
    else for (int i = 0; i < HUB_KEYS; i++) if (!keys[i].used) { slot = i; break; }
    if (slot < 0) { status = 403; err = "no room for another phone"; return -1; }
    return slot;
  }
  // The new phone takes the place: waiting (ask), or holding it for a minute until its setup code proves right.
  void pairTake(int slot, bool ask, bool first, const uint8_t id[8], const uint8_t key[32], const char *name) {
    HubKey &k = keys[slot];
    memset(&k, 0, sizeof k);
    k.used = ask ? HK_ASKED : HK_CLAIM; k.role = first ? 1 : 0;
    askAt[slot] = ask ? (now() ? now() : 1) : 0;
    claimAt[slot] = ask ? 0 : now();
    memcpy(k.id, id, 8);
    memcpy(k.key, key, 32);
    std::string nm = keptName(name, sizeof k.name - 1);         // as typed (UTF-8): wire.h
    strncpy(k.name, nm.empty() ? "iPhone" : nm.c_str(), sizeof k.name - 1);
    last[slot] = 0;
    saved();
  }
  // Its first command could not be opened. A phone claiming the hub had the wrong setup code: its place goes, and the
  // fifth wrong code closes connecting for 5 minutes. True if it was a claim.
  bool openFailed(int slot) {
    if (keys[slot].used != HK_CLAIM) return false;
    memset(&keys[slot], 0, sizeof keys[slot]);
    if (++pinFails >= 5) { pinFails = 0; pinLock.openFor(now(), 300000); }
    return true;
  }
  // Its command opened (counter ctr). A claim with the right code makes the owner: true then.
  bool opened(int slot, uint64_t ctr) {
    last[slot] = ctr;
    if (keys[slot].used != HK_CLAIM) return false;
    keys[slot].used = HK_IN; pinFails = 0;
    saved();
    return true;
  }
  // A phone that waits for an owner gives up (its /api/leave): it is forgotten.
  void forget(int slot) { memset(&keys[slot], 0, sizeof keys[slot]); saved(); }

  // The phone in `slot` renames itself (its /api/keyname). nullptr: saved; otherwise why not. On the hub a phone renames
  // only itself.
  const char *rename(int slot, const char *name) {
    std::string nm = keptName(name, sizeof keys[slot].name - 1);
    if (nm.empty()) return "a name is needed";
    memset(keys[slot].name, 0, sizeof keys[slot].name);
    memcpy(keys[slot].name, nm.data(), nm.size());
    saved();
    return nullptr;
  }
  // The hub's people, as /api/keys answers the phone in `me` (owner: it may see the join codes). codeOf: a waiting
  // phone's join code from its key (tilt_pair.h askCode; passed in so the crypto stays in hub_pair.h).
  std::string listJson(int me, bool owner, std::string (*codeOf)(const uint8_t key[32])) const {
    std::string j = "{\"ok\":1,\"keys\":[";
    bool first = true;
    for (int i = 0; i < HUB_KEYS; i++) {
      const HubKey &k = keys[i];
      if (!k.used) continue;
      std::string name(k.name, strnlen(k.name, sizeof k.name));
      std::string row = keyJson(hexOf(k.id, 8), name, k.role ? 1 : 0, i == me ? 1 : 0, k.used == HK_ASKED ? 1 : 0,
                                k.used == HK_ASKED && owner ? codeOf(k.key) : std::string());
      if (k.used == HK_IN && (owner || i == me)) { row.pop_back(); row += roomsJson(i) + "}"; }   // Hub access: to Owners; a Guest sees its own
      j += (first ? "" : ",") + row;
      first = false;
    }
    return j + "]}";
  }
  // ",\"all\":1" or ",\"all\":0,\"ids\":[...]": the person in `slot`'s Hub access.
  std::string roomsJson(int slot) const {
    if (allRooms(slot)) return ",\"all\":1";
    std::string j = ",\"all\":0,\"ids\":[";
    bool first = true;
    for (auto &id : access.acc[slot].ids) if (id[0]) { j += std::string(first ? "\"" : ",\"") + std::string(id, strnlen(id, 12)) + "\""; first = false; }
    return j + "]";
  }

  // ---- Hub access
  bool allRooms(int slot) const {
    const HubAccess &a = access.acc[slot];
    return keys[slot].role == 1 || memcmp(a.id, keys[slot].id, 8) || a.all;
  }
  // May the person in `slot` use this controller? An Owner: every one. A Guest: all, or the ones ticked.
  bool mayUse(int slot, const char *ctrl) const {
    if (slot < 0 || role(slot) == HUB_WAITING) return false;
    if (allRooms(slot)) return true;
    for (auto &id : access.acc[slot].ids) if (id[0] && !strncmp(id, ctrl, 12) && strlen(ctrl) == 12) return true;
    return false;
  }
  void setRooms(int slot, const Rooms &r) {
    HubAccess &a = access.acc[slot];
    memset(&a, 0, sizeof a);
    memcpy(a.id, keys[slot].id, 8);
    a.all = r.all || keys[slot].role == 1;
    if (!a.all) for (int i = 0; i < r.n; i++) memcpy(a.ids[i], r.ids[i], 12);
  }

  // ---- grants: each phone's key on each controller, and the jobs that keep them right
  int grantOf(const uint8_t phone[8], const char *ctrl) const {
    for (int g = 0; g < HUB_GRANTS; g++) {
      const Grant &x = access.grants[g];
      if (x.used && x.pend != GP_REVOKE && !memcmp(x.phone, phone, 8) && !strncmp(x.ctrl, ctrl, 12)) return g;
    }
    return -1;
  }
  bool grantRoom() const { for (auto &x : access.grants) if (!x.used) return true; return false; }
  // Note a key on a controller. False: no room left (the caller checks grantRoom() before it makes one).
  bool grantAdd(const uint8_t phone[8], const char *ctrl, const uint8_t cid[8], uint8_t role, uint8_t pend) {
    for (auto &x : access.grants) if (!x.used) {
      memset(&x, 0, sizeof x);
      x.used = 1; x.role = role; x.pend = pend;
      memcpy(x.phone, phone, 8); strncpy(x.ctrl, ctrl, 12); memcpy(x.cid, cid, 8);
      saved();
      return true;
    }
    return false;
  }
  // Every key of this phone is to go (it left, or was removed); with ctrl, only the one on that controller.
  void revokeGrants(const uint8_t phone[8], const char *ctrl = nullptr) {
    for (auto &x : access.grants) if (x.used && !memcmp(x.phone, phone, 8) && (!ctrl || !strncmp(x.ctrl, ctrl, 12))) x.pend = GP_REVOKE;
  }
  // Its role on every controller follows its role on the hub.
  void roleGrants(const uint8_t phone[8], uint8_t role) {
    for (auto &x : access.grants) if (x.used && x.pend != GP_REVOKE && !memcmp(x.phone, phone, 8) && x.role != role) { x.role = role; x.pend = GP_ROLE; }
  }
  // The jobs not confirmed yet: for one controller, or every one (ctrl nullptr).
  std::vector<Job> jobs(const char *ctrl = nullptr) const {
    std::vector<Job> out;
    for (int g = 0; g < HUB_GRANTS; g++) {
      const Grant &x = access.grants[g];
      if (!x.used || !x.pend || (ctrl && strncmp(x.ctrl, ctrl, 12))) continue;
      Job j;
      j.g = g; j.pend = x.pend; j.role = x.role;
      memcpy(j.ctrl, x.ctrl, 13); memcpy(j.cid, x.cid, 8);
      j.cmd = x.pend == GP_REVOKE ? "/api/revoke?cid=" + hexOf(x.cid, 8) : "/api/makeowner?cid=" + hexOf(x.cid, 8) + "&on=" + (x.role ? "1" : "0");
      out.push_back(j);
    }
    return out;
  }
  // The controller's answer to a job. Only done ("ok":1) or already so ("no such phone") settles it. Anything else (no
  // answer, a refusal: the hub's key gone there, older firmware, an only owner that stays) keeps it, tried again when
  // that controller next checks in: a removed phone's key is never forgotten while it may still work.
  void jobDone(const Job &j, const std::string &answer) {
    if (answer.find("\"ok\":1") == std::string::npos && answer.find("no such phone") == std::string::npos) return;
    Grant &x = access.grants[j.g];
    if (!x.used || x.pend != j.pend || memcmp(x.cid, j.cid, 8) || strncmp(x.ctrl, j.ctrl, 12) || x.role != j.role) return;   // changed meanwhile
    if (j.pend == GP_REVOKE || answer.find("no such phone") != std::string::npos) memset(&x, 0, sizeof x);
    else x.pend = GP_NONE;
    saved();
  }
  // An Owner says which key it holds on a controller (made before Hub access, or over Bluetooth at setup). The hub
  // notes it and makes it an Owner there. Another key it noted for that phone there goes.
  const char *have(int slot, const char *ctrl, const uint8_t cid[8]) {
    if (strlen(ctrl) != 12) return "bad id";
    int g = grantOf(keys[slot].id, ctrl);
    if (g >= 0 && !memcmp(access.grants[g].cid, cid, 8)) return nullptr;
    if (!grantRoom()) return "the Tilt Hub cannot keep another key";
    if (g >= 0) access.grants[g].pend = GP_REVOKE;
    grantAdd(keys[slot].id, ctrl, cid, 0, GP_NONE);
    roleGrants(keys[slot].id, 1);
    saved();
    return nullptr;
  }
  // A people command from the phone in `slot` (one that is in). cid: the phone it is about (approve, deny, revoke,
  // makeowner, access). rooms: its Hub access (approve, access). A change that would leave the hub with no owner is
  // put back. What must reach the controllers becomes jobs (jobs()), run by the caller after this.
  PeopleResult apply(PeopleOp op, int slot, const uint8_t *cid = nullptr, bool asOwner = false, const Rooms &rooms = Rooms()) {
    PeopleResult r = {"no such phone", ""};
    if (op == PO_LEAVE) {                        // this phone leaves the hub (everywhere, not just on the phone)
      int owners = 0, others = 0;
      for (int i = 0; i < HUB_KEYS; i++) if (i != slot && keys[i].used) { others++; if (keys[i].used == HK_IN && keys[i].role == 1) owners++; }
      if (keys[slot].role == 1 && owners == 0 && others > 0) { r.err = "you are the hub's only owner: make someone else an owner first, or reset its people"; return r; }
      memcpy(r.name, keys[slot].name, sizeof r.name);
      revokeGrants(keys[slot].id);
      memset(&keys[slot], 0, sizeof keys[slot]);
      saved();
      r.err = nullptr;
      return r;
    }
    if (op == PO_RESET) {                        // forget every phone: the next one to connect becomes the owner
      for (auto &k : keys) if (k.used) revokeGrants(k.id);
      memset(keys, 0, sizeof keys);
      memset(access.acc, 0, sizeof access.acc);
      saved();
      r.err = nullptr;
      return r;
    }
    for (int i = 0; i < HUB_KEYS; i++) {
      HubKey &k = keys[i];
      if (!k.used || memcmp(k.id, cid, 8)) continue;
      HubKey before = k;
      memcpy(r.name, k.name, sizeof r.name);
      if (op == PO_APPROVE || op == PO_DENY) {
        if (k.used != HK_ASKED) break;
        if (op == PO_APPROVE) { k.used = HK_IN; k.role = asOwner; setRooms(i, rooms); }   // its counter stays: a frame sent while waiting is not taken again
        else memset(&k, 0, sizeof k);
      } else if (op == PO_ACCESS) {
        if (k.used != HK_IN) break;
        if (k.role == 1) { r.err = "an owner can use every room"; break; }
        setRooms(i, rooms);
        for (auto &x : access.grants) if (x.used && !memcmp(x.phone, k.id, 8) && !mayUse(i, x.ctrl)) x.pend = GP_REVOKE;
      } else if (op == PO_MAKEOWNER || op == PO_UNOWNER) k.role = op == PO_MAKEOWNER;
      else { if (i == slot) { r.err = "you cannot remove yourself"; break; } memset(&k, 0, sizeof k); }
      if (!owned()) { k = before; r.err = "the hub needs an owner: make someone else an owner first"; break; }
      if (op == PO_REVOKE) revokeGrants(before.id);                        // its keys on the controllers go too
      if (op == PO_MAKEOWNER || op == PO_UNOWNER) {                         // its role there follows; an Owner has every room
        roleGrants(k.id, k.role);
        if (k.role) setRooms(i, Rooms());
      }
      saved();
      r.err = nullptr;
      break;
    }
    return r;
  }
  // A new controller replaced an old one (/api/replace): it is the same room, so it takes the old one's place in each
  // Guest's chosen rooms (D once, if it was ticked already). That Guest's key on the old one becomes a removal job, as
  // for a room unticked, kept until the old one confirms it. All rooms, Owners and waiting phones: nothing changes.
  // No grant is dropped. Saves once, only if something changed.
  void ctrlReplaced(const char *old, const char *neu) {
    bool changed = false;
    for (int i = 0; i < HUB_KEYS; i++) {
      if (role(i) == HUB_WAITING || allRooms(i)) continue;
      HubAccess &a = access.acc[i];
      bool had = false, hasNew = false;
      for (auto &id : a.ids) { had = had || (id[0] && !strncmp(id, old, 12)); hasNew = hasNew || (id[0] && !strncmp(id, neu, 12)); }
      if (!had) continue;
      for (auto &id : a.ids) if (id[0] && !strncmp(id, old, 12)) {
        memset(id, 0, sizeof id);
        if (!hasNew) { strncpy(id, neu, 12); hasNew = true; }
      }
      for (auto &x : access.grants) if (x.used && !memcmp(x.phone, keys[i].id, 8) && !mayUse(i, x.ctrl)) x.pend = GP_REVOKE;
      changed = true;
    }
    if (changed) saved();
  }
  void grantDrop(int g) { memset(&access.grants[g], 0, sizeof access.grants[g]); saved(); }
};

// ---- the controllers, as the people commands reach them. hub_api.h gives the real way (ask and ctrlCommand, with the
// hub's locks); the Mac tests a scripted one.
enum CtrlReach { CR_UNKNOWN, CR_NOT_IN, CR_QUIET, CR_IN };   // not on the hub; the hub not let in there; not heard from lately; ready
struct PeopleSeam {
  virtual void lock() = 0;                       // keyMx: held while the people change, never while a controller is asked
  virtual void unlock() = 0;
  virtual CtrlReach reach(const std::string &ctrl) = 0;
  virtual int ask(const std::string &ctrl, const std::string &body, std::string &ans) = 0;   // a Join request ('A'): status, 0 none
  virtual std::string command(const std::string &ctrl, const std::string &cmd) = 0;          // with the hub's key: the answer, "" none
  virtual void told(const char *what, const char *name) { (void)what; (void)name; }          // a line for the log
  virtual ~PeopleSeam() {}
};
// A string value in a flat JSON answer (a controller's), "" when it is not there.
inline std::string flatStr(const std::string &j, const char *key) {
  std::string k = std::string("\"") + key + "\":\"";
  size_t at = j.find(k);
  if (at == std::string::npos) return "";
  at += k.size();
  size_t end = j.find('"', at);
  return end == std::string::npos ? "" : j.substr(at, end - at);
}
// The jobs for one controller (or all, ctrl nullptr), sent now. Only to controllers heard from lately: a sleeping one
// gets them when it next checks in (hub_care.h), so a person's change never waits on it.
inline void runJobs(HubPeople &p, PeopleSeam &s, const char *ctrl = nullptr) {
  s.lock();
  std::vector<Job> js = p.jobs(ctrl);
  s.unlock();
  for (const Job &j : js) {
    if (s.reach(j.ctrl) != CR_IN) continue;
    std::string ans = s.command(j.ctrl, j.cmd);
    s.lock();
    p.jobDone(j, ans);
    s.unlock();
  }
}
inline std::string joinRefused(const char *err, const char *why) { return std::string("{\"ok\":0,\"err\":\"") + err + "\",\"why\":\"" + why + "\"}"; }
// /api/join?id=<controller>&pub=<key>: the phone in `slot` joins one controller it may use. The hub passes its key on as
// a Join request under the name it holds for that phone, lets it in there with the hub's own key (as an Owner for a
// hub Owner) and notes the grant. The answer is the controller's Pairing answer (the key is made between phone and
// controller; the hub never holds it), or why not: asleep (try again), update (older firmware), access, full.
inline std::string hubJoin(HubPeople &p, PeopleSeam &s, int slot, const std::string &query) {
  std::string ctrl = queryValue(query, "id"), pub = queryValue(query, "pub");
  if (ctrl.size() != 12 || pub.empty()) return joinRefused("bad request", "access");
  s.lock();
  bool may = p.mayUse(slot, ctrl.c_str()), room = p.grantRoom(), owner = p.keys[slot].role == 1;
  uint8_t phone[8], old[8];
  memcpy(phone, p.keys[slot].id, 8);
  std::string name(p.keys[slot].name, strnlen(p.keys[slot].name, sizeof p.keys[slot].name));
  int g = p.grantOf(phone, ctrl.c_str());
  if (g >= 0) memcpy(old, p.access.grants[g].cid, 8);
  s.unlock();
  if (!may) return joinRefused("you cannot use that room", "access");
  CtrlReach r = s.reach(ctrl);
  if (r == CR_UNKNOWN) return joinRefused("not on this hub", "access");
  if (r == CR_NOT_IN) return joinRefused("the Tilt Hub is not let in there yet", "asleep");
  if (g < 0 && !room) return joinRefused("the Tilt Hub cannot keep another key", "full");
  if (g >= 0) {                                  // a second join there: its old key goes first
    if (s.command(ctrl, "/api/revoke?cid=" + hexOf(old, 8)).empty()) return joinRefused("no answer", "asleep");
    s.lock();
    if (p.access.grants[g].used && !memcmp(p.access.grants[g].cid, old, 8)) p.grantDrop(g);
    s.unlock();
  }
  std::string ans, body = "{\"pub\":" + jq(pub.c_str()) + ",\"name\":" + jq(name.c_str()) + "}";
  int st = s.ask(ctrl, body, ans);
  if (st != 200) {
    if (!st) return joinRefused("no answer", "asleep");
    std::string err = flatStr(ans, "err");
    return joinRefused(err.empty() ? "refused" : err.c_str(), err.find("no room") != std::string::npos ? "full" : "asleep");
  }
  uint8_t cid[8];
  std::string cidHex = flatStr(ans, "cid");
  if (!unhex(cidHex, cid, 8)) return joinRefused("a bad answer", "asleep");
  std::string ok = s.command(ctrl, "/api/approve?cid=" + cidHex + "&ok=1" + (owner ? "&owner=1" : ""));
  bool in = ok.find("\"ok\":1") != std::string::npos, old_fw = ok.find("only the owner") != std::string::npos;
  s.lock();
  bool still = p.find(phone) == slot && p.role(slot) != HUB_WAITING;
  if (in && still) p.grantAdd(phone, ctrl.c_str(), cid, owner ? 1 : 0, GP_NONE);
  else if (!old_fw) p.grantAdd(phone, ctrl.c_str(), cid, 0, GP_REVOKE);   // not let in, or the person went meanwhile: that key is to go
  s.unlock();
  if (old_fw) return joinRefused("this controller needs an update", "update");   // its firmware is older than the hub's key rights
  if (!in || !still) return joinRefused("not let in yet", "asleep");
  s.told("let into a controller", name.c_str());
  // The answer as the controller gives it once the key is in: not waiting, and an Owner there for a hub Owner.
  size_t w = ans.find("\"wait\":1");
  if (w != std::string::npos) ans[w + 7] = '0';
  size_t o = ans.find("\"owner\":0");
  if (owner && o != std::string::npos) ans[o + 8] = '1';
  return ans;
}

// The people commands (hubCommand hands each here first). handled false: not one of them. announce: the hub may have
// no owner now (it says so on the network).
struct PeopleAnswer { bool handled = false, announce = false; std::string json; };
inline PeopleAnswer peopleCommand(HubPeople &p, PeopleSeam &s, int slot, const std::string &path, const std::string &q,
                                  std::string (*codeOf)(const uint8_t key[32])) {
  PeopleAnswer a;
  a.handled = true;
  auto err = [](const char *e) { return std::string("{\"ok\":0,\"err\":\"") + e + "\"}"; };
  s.lock();
  bool owner = p.keys[slot].role == 1;
  if (path == "/api/keys") { a.json = p.listJson(slot, owner, codeOf); s.unlock(); return a; }   // as a controller lists its phones (wire.h keyJson)
  if (path == "/api/keyname") {                  // this phone renames itself (only itself: no cid here)
    const char *e = p.rename(slot, queryValue(q, "name").c_str());
    s.unlock();
    a.json = e ? err(e) : "{\"ok\":1}";
    return a;
  }
  if (path == "/api/join") { s.unlock(); a.json = hubJoin(p, s, slot, q); return a; }
  PeopleResult res = {nullptr, ""};
  if (path == "/api/leave") res = p.apply(PO_LEAVE, slot);   // this phone leaves the hub (everywhere, not just on the phone)
  else if (path == "/api/resetpeople") res = p.apply(PO_RESET, slot);   // forget every phone (its controllers, their Home tiles and Apple Home stay)
  else if (path == "/api/have") {
    uint8_t cid[8];
    res.err = unhex(queryValue(q, "cid"), cid, 8) ? p.have(slot, queryValue(q, "id").c_str(), cid) : "bad id";
  } else if (path == "/api/approve" || path == "/api/revoke" || path == "/api/makeowner" || path == "/api/access") {
    uint8_t id[8];
    PeopleOp op = path == "/api/approve" ? (queryValue(q, "ok") == "1" ? PO_APPROVE : PO_DENY)
                : path == "/api/makeowner" ? (queryValue(q, "on") == "1" ? PO_MAKEOWNER : PO_UNOWNER)
                : path == "/api/access" ? PO_ACCESS : PO_REVOKE;
    res = unhex(queryValue(q, "cid"), id, 8) ? p.apply(op, slot, id, queryValue(q, "owner") == "1", roomsOf(q)) : PeopleResult{"bad id", ""};
    if (!res.err && op == PO_APPROVE) s.told("let into the hub", res.name);
  } else { s.unlock(); a.handled = false; return a; }
  s.unlock();
  if (res.err) { a.json = err(res.err); return a; }
  if (path == "/api/leave") s.told("left the hub", res.name);
  if (path == "/api/resetpeople") s.told("people reset: waiting for a new owner", "");
  a.announce = path == "/api/leave" || path == "/api/resetpeople";
  runJobs(p, s);                                 // the change reaches the controllers that are awake; the rest later
  a.json = "{\"ok\":1}";
  return a;
}
