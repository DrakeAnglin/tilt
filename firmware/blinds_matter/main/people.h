// The phones on this controller: the list, rename, remove, approve, owner rights, and getting back in by turning a blind.
// Its state (recover) is under the controller lock (lock.h); recoverTick runs in the blinds task.
#pragma once
#include "motion.h"                              // bs, movable, moving, movesEver, the watch, rampCancel, stats, event
#include "sec.h"                                 // keys, pairing, KeysLock
#include "api.h"                                 // Lock, arg, ok, fail, sendJson

esp_err_t hKeys(httpd_req_t *r) {
  Lock l;
  std::string j = "{\"keys\":[";
  bool any = false;
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used) {
    bool showCode = keys[i].used == 2 && (secClient < 0 || keys[secClient].role);   // the code: owners only
    j += (any ? "," : "") + keyJson(hexOf(keys[i].id, 8), keys[i].name, keys[i].role, i == secClient ? 1 : 0, keys[i].used == 2 ? 1 : 0, showCode ? askCode(keys[i].key) : "");
    any = true;
  }
  j += "]}";
  return sendJson(r, j);
}
esp_err_t hRevoke(httpd_req_t *r) {              // owner: remove a phone. "all" removes every phone (back to unpaired).
  Lock l;
  std::string c = arg(r, "cid");
  uint8_t id[8];
  int n = 0;
  std::string proof;
  if (c != "all" && !unhex(c, id, 8)) return fail(r, "bad id");
  if (c != "all" && secClient >= 0 && !memcmp(keys[secClient].id, id, 8)) return fail(r, "you cannot remove yourself");
  if (c != "all") {                              // never remove the last owner: nobody could manage the controller
    int others = 0;
    for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used == 1 && keys[i].role && memcmp(keys[i].id, id, 8)) others++;
    if (!others) return fail(r, "that is the only owner");
  }
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used && (c == "all" || !memcmp(keys[i].id, id, 8))) {
    uint8_t h[32];                               // proof for the removed phone (made with its own key) that it really was removed here
    hmac256(keys[i].key, 32, (const uint8_t *)"removed", 7, h);
    proof = hexOf(h, 16);
    event("%s removed", keys[i].name); memset(&keys[i], 0, sizeof keys[i]); n++;
  }
  if (!n) return fail(r, "no such phone");
  keysSave();
  return sendJson(r, std::string("{\"ok\":1,\"proof\":\"") + proof + "\"}");
}
esp_err_t hKeyName(httpd_req_t *r) {             // rename a phone in the People list (who may: permit() in sec.h)
  Lock l;
  uint8_t id[8];
  if (!unhex(arg(r, "cid"), id, 8)) return fail(r, "bad id");
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used && !memcmp(keys[i].id, id, 8)) {
    std::string nm = keptName(arg(r, "name"), sizeof keys[i].name - 1);   // as typed (UTF-8): wire.h
    if (nm.empty()) return fail(r, "a name is needed");
    strlcpy(keys[i].name, nm.c_str(), sizeof keys[i].name);
    keysSave();
    return ok(r);
  }
  return fail(r, "no such phone");
}
esp_err_t hApprove(httpd_req_t *r) {             // owner: answer a phone that asked to join. ok=1 lets it in (owner=1: as an owner), ok=0 removes it.
  Lock l;
  uint8_t id[8];
  if (!unhex(arg(r, "cid"), id, 8)) return fail(r, "bad id");
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used == 2 && !memcmp(keys[i].id, id, 8)) {
    if (arg(r, "ok") == "1") { keys[i].used = 1; keys[i].role = arg(r, "owner") == "1" ? 1 : 0; event("%s approved (%s)", keys[i].name, roleWord(keys[i].role)); }
    else { event("%s turned down", keys[i].name); memset(&keys[i], 0, sizeof keys[i]); }
    keysSave();
    return ok(r);
  }
  return fail(r, "no such request");
}
// ---- getting back in when no owner's phone is left
// Physical proof instead of a reset button: whoever asks must turn one blind's wand fully closed up, then fully closed
// down, then level (open), within two minutes. Only someone at the window can do that. The phone that asked becomes
// an owner; the blinds' settings and the other phones are left as they are.
// The key place is kept with the phone's id: once that place holds anything else (the request was turned down, and
// another phone's Join request took the place), the recovery ends and the place is left alone.
struct Recover { int slot = -1, port = 0, step = 0; uint32_t until = 0, moves = 0; uint8_t id[8] = {0}; } recover;
void recoverTick() {                             // from webTick, once a second
  if (recover.slot < 0) return;
  uint32_t now = millis();
  ClientKey &k = keys[recover.slot];
  if (k.used != 2 || memcmp(k.id, recover.id, 8)) { recover.slot = -1; return; }   // not the phone that asked
  if ((int32_t)(recover.until - now) <= 0) {
    memset(&k, 0, sizeof k); keysSave(); event("recovery timed out");
    recover.slot = -1;
    return;
  }
  // The turning has to be by hand. If a motor runs at all (a paired phone could send a blind to these positions), the
  // attempt is over: otherwise a Guest could make themself an owner without touching the blind.
  if (moving() || movesEver() != recover.moves) {
    memset(&k, 0, sizeof k); keysSave(); recover.slot = -1;
    event("recovery stopped: a motor ran");
    return;
  }
  int p = recover.port;
  hand.setupOpen(p, now);                        // keep this blind's sensor read, as a setup screen does, and the
                                                 // other blinds do not follow these twists
  float t = bs[p].tilt;
  if (isnan(t)) return;
  bool hit = recover.step == 0 ? t >= 85 : recover.step == 1 ? t <= -85 : fabsf(t) <= 20;
  if (!hit || ++recover.step < 3) return;
  k.used = 1; k.role = 1;                         // its counter stays: a frame sent while waiting is not taken again
  keysSave();
  event("%s recovered access by turning blind %d", k.name, p + 1);
  recover.slot = -1;
}
// Start getting back in ('R', over Bluetooth or through the hub): the same JSON as an ask ('A'). Returns the status
// ("200 OK", ...) and the answer, which is the ask's with the blind to turn.
const char *recoverDo(const std::string &b, std::string &out) {
  int p = -1;
  bool busy;
  {
    KeysLock kl;                                 // the controller lock: bs, cfg and recover are shared with the blinds task
    for (int i = 0; i < PORTS && p < 0; i++) if (movable(i)) p = i;
    busy = recover.slot >= 0;
  }
  if (p < 0) { out = "{\"err\":\"no blind is set up, so there is nothing to turn\"}"; return "409 Conflict"; }
  if (busy) { out = "{\"err\":\"a recovery is already under way. Try again in two minutes.\"}"; return "429 Too Many Requests"; }
  const char *st = pairDo(b, out, true, true);
  if (strcmp(st, "200 OK")) return st;
  uint8_t id[8];
  unhex(jsonStr(out, "cid"), id, 8);
  std::string name;
  int slot = -1;
  {
    KeysLock kl;                                 // recover, ramps and keys[] are also used by the main loop (recoverTick)
    for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used == 2 && !memcmp(keys[i].id, id, 8)) slot = i;
    if (slot >= 0) {                             // gone already (taken by a newer request): no recovery
      recover.slot = slot; memcpy(recover.id, id, 8);
      rampCancel();                              // a gentle move would run the motor and end the attempt
      recover.port = p; recover.step = 0; recover.until = millis() + 120000; recover.moves = movesEver();
      name = cfg.b[p].name;
    }
  }
  if (slot < 0) { out = "{\"err\":\"the request is gone: try again\"}"; return "409 Conflict"; }
  event("recovery started: turn blind %d", p + 1);
  out.pop_back();                                // the closing brace
  out += std::string(",\"recover\":1,\"blind\":") + std::to_string(p) + ",\"blindName\":" + jq(name.c_str()) + "}";
  return st;
}
std::string recoverStateJson() {                 // 'Q': how far the turning has got (0..3), seconds left
  std::string j;
  Recover now;
  { KeysLock kl; now = recover; }                // a copy under the lock: recoverTick changes it in the blinds task
  bool on = now.slot >= 0;
  ap(j, "{\"on\":%d,\"step\":%d,\"left\":%d}", on ? 1 : 0, on ? now.step : 0, on ? (int)((int32_t)(now.until - millis()) / 1000) : 0);
  return j;
}
esp_err_t hMakeOwner(httpd_req_t *r) {           // owner: give another phone the owner's rights too
  Lock l;
  uint8_t id[8];
  if (!unhex(arg(r, "cid"), id, 8)) return fail(r, "bad id");
  bool on = arg(r, "on") != "0";                 // on=0: back to a Guest
  for (int i = 0; i < MAX_KEYS; i++) if (keys[i].used == 1 && !memcmp(keys[i].id, id, 8)) {
    if (!on && i == secClient) return fail(r, "you cannot change yourself");
    if (on && i == hubSlot()) return fail(r, "the Tilt Hub cannot do that");   // the hub's key stays a Guest (ADR 0008)
    keys[i].role = on ? 1 : 0; keysSave(); event("%s is now %s %s", keys[i].name, on ? "an" : "a", roleWord(on)); return ok(r);
  }
  return fail(r, "no such phone");
}
