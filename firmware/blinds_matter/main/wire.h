// The wire contract for config and Schedule slots, as pure functions: no ESP-IDF, no shared state. web.h's hCfg and
// hSched call these. The shared fixture (test/wire/) is checked against them on the Mac (test/logic_test.cpp) and
// against the app's client (app/Tilt/Tests), so both sides read and write the same fields.
#pragma once
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// ---- small JSON helpers
inline void ap(std::string &j, const char *fmt, ...) {
  char b[256];
  va_list a;
  va_start(a, fmt);
  vsnprintf(b, sizeof b, fmt, a);
  va_end(a);
  j += b;
}
inline std::string jq(const char *s) {
  std::string o = "\"";
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
    else if ((unsigned char)*s >= 32) o += *s;
  }
  return o + "\"";
}
inline std::string jn(float v, int dp) {
  if (std::isnan(v)) return "null";
  char b[24];
  snprintf(b, sizeof b, "%.*f", dp, v);
  return b;
}
inline int wireClamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---- a command's query (the part after "?": a=b&c=d): the value of `key`, decoded ("+" and %20 a space, %XX a
// byte), "" when it is missing. The app sends every name percent-encoded (Api.swift urlQuery). The controller's arg()
// (api.h) and the Tilt Hub's qv() (hub_api.h) both read through it.
inline std::string queryDecode(const std::string &v) {
  auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
  std::string o;
  for (size_t i = 0; i < v.size(); i++) {
    if (v[i] == '+') o += ' ';
    else if (v[i] == '%' && i + 2 < v.size() && hex(v[i + 1]) >= 0 && hex(v[i + 2]) >= 0) { o += (char)(hex(v[i + 1]) * 16 + hex(v[i + 2])); i += 2; }
    else o += v[i];
  }
  return o;
}
inline std::string queryValue(const std::string &q, const char *key) {
  size_t k = strlen(key);
  for (size_t i = 0; i <= q.size();) {
    size_t e = q.find('&', i);
    if (e == std::string::npos) e = q.size();
    if (e - i > k && !q.compare(i, k, key) && q[i + k] == '=') return queryDecode(q.substr(i + k + 1, e - i - k - 1));
    i = e + 1;
  }
  return "";
}

// ---- what /api/cfg reports
struct WireBlind { const char *name; int hid, speed, fav; };
// kind: 0 clock, 1 sunrise, 2 sunset, 3 when it gets light, 4 when it gets dark (logic.h). fat: when a light slot last
// fired (epoch, 0 never); fwhy: why (1 by light, 2 fell back, 3 sun time: no panel seen; 0 never).
struct WireSlot { int on, days, mask, min, tilt, kind, off, ramp; uint32_t gid, fat; int fwhy; };
struct WireCfg {
  const char *name; int closeUp, sync, par, tx; const char *tz, *tzn; int hksep;
  const WireBlind *b; int ports;              // one per Port
  int there;                                  // the Ports the board has: bit 0 = Port 1 (store.h portsThere)
  const WireSlot *s; int slots;               // one per Schedule slot
  float lat, lon; uint32_t rise, set;
  int panel;                                  // 1: a solar panel seen (logic.h panelSeenRule)
};
// "ports" and "slots" are the controller's limits (added in 2.2.1; an app that does not know them ignores them).
// "there": the Ports the board has, a bit each (bit 0 = Port 1; 7 all three, 1 Port 1 only: a v3 board with its end
// section sawn off). "ports" stays 3 and "b" keeps one entry per Port, so a Port's number never shifts. Added in
// 2.3.1 (#386): older apps ignore it, older firmware never sends it (then every Port is there).
// "panel", "fat" and "fwhy" came with the Light trigger (2.3.0): older apps ignore them, older firmware never sends them.
inline std::string cfgJson(const WireCfg &c) {
  std::string j;
  j.reserve(1400);
  ap(j, "{\"name\":%s,\"ports\":%d,\"there\":%d,\"slots\":%d,\"panel\":%d,\"closeUp\":%d,\"sync\":%d,\"par\":%d,\"battMode\":1,\"checkin\":0,\"tx\":%d",
     jq(c.name).c_str(), c.ports, c.there, c.slots, c.panel, c.closeUp, c.sync, c.par, c.tx);
  ap(j, ",\"tz\":%s,\"tzn\":%s,\"hksep\":%d,\"b\":[", jq(c.tz).c_str(), jq(c.tzn).c_str(), c.hksep);      // two parts: each must fit ap's buffer
  for (int i = 0; i < c.ports; i++) ap(j, "%s{\"name\":%s,\"hid\":%d,\"speed\":%d,\"fav\":%d}", i ? "," : "", jq(c.b[i].name).c_str(), c.b[i].hid, c.b[i].speed, c.b[i].fav);
  j += "],\"sched\":[";
  for (int i = 0; i < c.slots; i++) {
    const WireSlot &s = c.s[i];
    ap(j, "%s{\"on\":%d,\"days\":%d,\"mask\":%d,\"min\":%d,\"tilt\":%d,\"kind\":%d,\"off\":%d,\"ramp\":%d,\"gid\":%lu,\"fat\":%lu,\"fwhy\":%d}", i ? "," : "", s.on, s.days, s.mask, s.min, s.tilt, s.kind, s.off, s.ramp, (unsigned long)s.gid, (unsigned long)s.fat, s.fwhy);
  }
  ap(j, "],\"lat\":%s,\"lon\":%s,\"sun\":[%lu,%lu]}", jn(c.lat, 3).c_str(), jn(c.lon, 3).c_str(), (unsigned long)c.rise, (unsigned long)c.set);
  return j;
}

// ---- the two bodies the Tilt Hub takes apart (test/wire/push.json and hello.json; the hub's reading tests: #275)
// The status push (hub_link.h hubStatusJson): what the hub needs to show the blinds in Apple Home, whole numbers so it
// only changes when a blind really moves. bn: the start count; sep: one covering per blind; low: under the Motor
// cut-off; chg: on input power; src: Power source (logic.h); mv: the first blind moving (-1 none); cv: the backup's
// checksum (the hub fetches a new backup when it changes); own: owned; there: the Ports the board has (as in /api/cfg;
// 2.3.1, #386: an older hub ignores it, and reads every Port as there). Per blind: n name, h hidden, ok movable,
// t Current tilt, g Target, m moving, st stalls since this start (for the hub's alerts).
struct WirePushBlind { const char *name; int hid, ok; float tilt, tgt; int mov; unsigned st; };
struct WirePush {
  const char *id, *name, *fw, *boot; uint32_t bn; int sep, pct, low, chg, src, closeUp, mv; uint32_t cv; int own;
  int there;                                  // the Ports the board has: bit 0 = Port 1
  const WirePushBlind *b; int ports;
};
inline std::string statusPushJson(const WirePush &p) {
  std::string j;                              // two parts and one per blind: each must fit ap's buffer
  ap(j, "{\"id\":\"%s\",\"name\":%s,\"fw\":\"%s\",\"boot\":\"%s\",\"bn\":%lu", p.id, jq(p.name).c_str(), p.fw, p.boot, (unsigned long)p.bn);
  ap(j, ",\"sep\":%d,\"pct\":%d,\"low\":%d,\"chg\":%d,\"src\":%d,\"closeUp\":%d,\"mv\":%d,\"cv\":%lu,\"own\":%d,\"there\":%d,\"b\":[", p.sep, p.pct, p.low, p.chg,
     p.src, p.closeUp, p.mv, (unsigned long)p.cv, p.own, p.there);
  for (int i = 0; i < p.ports; i++) {
    const WirePushBlind &b = p.b[i];
    ap(j, "%s{\"n\":%s,\"h\":%d,\"ok\":%d,\"t\":%s,\"g\":%s,\"m\":%d,\"st\":%u}", i ? "," : "", jq(b.name).c_str(), b.hid, b.ok, jn(b.tilt, 0).c_str(),
       jn(b.tgt, 0).c_str(), b.mov, b.st);
  }
  return j + "]}";
}
// The controller's hello (web.h helloJson), read by the hub (ctrl_link.h, hub_ctrl.h) and the app (Secure.swift
// Hello). img: the running firmware's SHA-256, so an update can be a patch made from exactly it.
struct WireHello { const char *id, *name, *fw, *img, *boot; int owned, home, hub, proto; };
inline std::string ctrlHelloJson(const WireHello &h) {
  std::string j;                              // two parts: each must fit ap's buffer
  ap(j, "{\"id\":\"%s\",\"name\":%s,\"fw\":\"%s\"", h.id, jq(h.name).c_str(), h.fw);
  ap(j, ",\"img\":\"%s\",\"boot\":\"%s\",\"owned\":%d,\"home\":%d,\"net\":\"thread\",\"hub\":%d,\"proto\":%d}", h.img, h.boot, h.owned, h.home, h.hub, h.proto);
  return j;
}

// "there" as the Tilt Hub reads it from a push (hub_ctrl.h udpTake). said: the push has it as a number. Not said (a
// controller older than 2.3.1), not a number or 0 is every Port: every board has Port 1, so 0 can only be a fault, and
// showing too much is the safe side. Otherwise the value cut to the Ports' bits.
const int WIRE_PORTS = 3;
inline int thereOfWire(bool said, double value) {
  const int all = (1 << WIRE_PORTS) - 1;
  if (!said || !std::isfinite(value) || std::fabs(value) > 1e9) return all;   // past any int: not a number of Ports
  int v = (int)((long long)value & all);
  return v ? v : all;
}

// ---- one blind in the status the app polls (/api/s: web.h hState; the keys are listed there). pwm: the port's sensor
// sends PWM (seen now or last time). "an":1 is sent only for a sensor on the analog fallback (sensorAnalogRule):
// a PWM or empty port has no "an", the same as older firmware, and older apps ignore it. "there":0 is sent only for a
// Port the board does not have (2.3.1, #386): a Port that is there has no "there", so a v2.2 board's /api/s is what it
// always was. An older app shows such a Port as an empty one.
// Analog: a tilter plugged in and checked whose sensor was never burned to PWM with the sensor bench tool
// (firmware/as5600_setup). It still works on the analog fallback, but noisily near the motor, so the app warns (#256).
inline bool sensorAnalogRule(int present, int seen, int pwm) { return present && seen && !pwm; }
struct WireBlindState { const char *name; int hid, pres, seen, cal; float tilt, tgt; int mov, q, fav; float ang; const char *last; int pwm; int there = 1; };
inline std::string blindStateJson(const WireBlindState &b) {
  std::string j;                              // three parts: each must fit ap's buffer
  ap(j, "{\"name\":%s,\"hid\":%d,\"pres\":%d,\"seen\":%d,\"cal\":%d", jq(b.name).c_str(), b.hid, b.pres, b.seen, b.cal);
  ap(j, ",\"tilt\":%s,\"tgt\":%s,\"mov\":%d,\"q\":%d,\"fav\":%d", jn(b.tilt, 1).c_str(), jn(b.tgt, 0).c_str(), b.mov, b.q, b.fav);
  ap(j, ",\"ang\":%s,\"last\":%s", jn(b.ang, 1).c_str(), jq(b.last).c_str());
  if (sensorAnalogRule(b.pres, b.seen, b.pwm)) j += ",\"an\":1";
  if (!b.there) j += ",\"there\":0";
  return j + "}";
}

// ---- a Schedule slot write: /api/sched?i=N&on=&days=&mask=&min=&tilt=&kind=&off=&ramp=&gid=&wgid=&wmask=
// wgid and wmask: what the slot held when the phone last read it (its id and blinds; heldOfArgs). The controller
// refuses the write with SLOT_REFUSED when the slot holds something else now (logic.h slotWriteAllowed). Left out by
// apps before this change (#372): then nothing is checked.
// A Schedule slot's fields in range: the one rule, for a slot written from the app (slotOfArgs) and for one restored
// or read from flash (schedules.h storedInRange). gid and the rest are kept.
inline WireSlot slotInRange(WireSlot s, int ports) {
  s.on = s.on ? 1 : 0;
  s.days &= 0x7F;
  s.mask &= (1 << ports) - 1;
  s.min = wireClamp(s.min, 0, 1439);
  s.tilt = wireClamp(s.tilt, -100, 100);
  s.kind = wireClamp(s.kind, 0, 4);                   // 4: when it gets dark, the highest (logic.h)
  s.off = wireClamp(s.off, -180, 180);
  s.ramp = wireClamp(s.ramp, 0, 60);
  return s;
}
// `arg(key)` gives one value of the query ("" when missing). Out-of-range values are brought into range (slotInRange).
template <class Arg> WireSlot slotOfArgs(Arg arg, int ports) {
  auto n = [&](const char *k) { return atoi(arg(k).c_str()); };
  WireSlot s{};
  s.on = n("on");
  s.days = n("days");
  s.mask = n("mask");
  s.min = n("min");
  s.tilt = n("tilt");
  s.kind = n("kind");
  s.off = n("off");
  s.ramp = n("ramp");
  s.gid = strtoul(arg("gid").c_str(), nullptr, 10);
  return slotInRange(s, ports);
}
// What the phone says the slot held. given: wmask is in the query (an app from before #372 sends neither).
struct WireHeld { bool given; uint32_t gid; int mask; };
template <class Arg> WireHeld heldOfArgs(Arg arg) {
  std::string m = arg("wmask");
  return {!m.empty(), (uint32_t)strtoul(arg("wgid").c_str(), nullptr, 10), atoi(m.c_str())};
}
// The answer's text when the slot holds something else now (test/wire/slot_refused.json; the app's Api.scheduleChanged).
const char *const SLOT_REFUSED = "schedule changed";

// ---- Scenes: /api/scenes lists them, /api/scene?gid=&ver=&name=&sym=&mask=&t=a,b,c writes one (mask 0 deletes it)
// A Scene may cover blinds on several controllers: each keeps its own part (its Ports' tilts), under the same gid, with
// the name, icon and edit time (ver, seconds) beside it, so any phone with a key can put the whole Scene back together.
struct WireScene { uint32_t gid, ver; std::string name, sym; int mask; int t[8]; };
inline std::string scenesJson(const WireScene *s, int n, int max, int ports) {
  std::string j;
  j.reserve(120 * n + 24);
  ap(j, "{\"max\":%d,\"sc\":[", max);
  for (int i = 0; i < n; i++) {
    ap(j, "%s{\"gid\":%lu,\"ver\":%lu,\"name\":%s,\"sym\":%s,\"mask\":%d,\"t\":[", i ? "," : "", (unsigned long)s[i].gid, (unsigned long)s[i].ver,
       jq(s[i].name.c_str()).c_str(), jq(s[i].sym.c_str()).c_str(), s[i].mask);
    for (int p = 0; p < ports; p++) ap(j, "%s%d", p ? "," : "", s[i].t[p]);
    j += "]}";
  }
  j += "]}";
  return j;
}
// A name as the controller keeps it (a Scene, a blind, the controller): UTF-8 as typed (quotes, accents, emoji), without
// control characters or bytes that are not valid UTF-8, at most `maxBytes` bytes, never cut inside a character, no
// trailing spaces. The app's twin is NameRule.fit (app/Tilt/Shared/NameRule.swift), so what was typed is what every
// phone, the Tilt Hub and Apple Home read back. Both firmwares use it.
inline size_t utf8Len(const std::string &s, size_t i) {          // bytes in the valid character at s[i], or 0
  unsigned char c = s[i];
  if (c < 0x80) return 1;
  size_t n = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
  if (!n || i + n > s.size()) return 0;
  for (size_t k = 1; k < n; k++) if (((unsigned char)s[i + k] & 0xC0) != 0x80) return 0;
  unsigned char d = s[i + 1];
  if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d >= 0xA0) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d >= 0x90)) return 0;   // overlong, surrogate, past U+10FFFF
  return n;
}
inline std::string keptName(const std::string &in, size_t maxBytes) {
  std::string o;
  for (size_t i = 0; i < in.size();) {
    size_t n = utf8Len(in, i);
    if (!n) { i++; continue; }                                    // not valid UTF-8: dropped
    unsigned char c = in[i];
    if (n == 1 && (c < 32 || c == 127)) { i++; continue; }        // a control character
    if (o.size() + n > maxBytes) break;                           // never cut inside a character
    o.append(in, i, n);
    i += n;
  }
  while (!o.empty() && o.back() == ' ') o.pop_back();
  return o;
}
// ---- the People list: one phone's row of /api/keys, on a controller and on the Tilt Hub. The name goes through
// keptName (19 bytes: ClientKey and HubKey name[20]), so a name kept before this rule (an old hub's, cut inside a
// character) still reads as valid UTF-8. code: the join code of a phone that waits ("" for the rest, and for a Guest).
inline std::string keyJson(const std::string &cidHex, const std::string &name, int owner, int me, int wait, const std::string &code) {
  return "{\"cid\":\"" + cidHex + "\",\"name\":" + jq(keptName(name, 19).c_str()) + ",\"owner\":" + std::to_string(owner) + ",\"me\":" + std::to_string(me) +
         ",\"wait\":" + std::to_string(wait) + ",\"code\":\"" + code + "\"}";
}
// A Scene write, from the query. Out-of-range values are brought into range; the icon keeps only a-z, 0-9 and dots
// (an SF Symbol name). The name is kept as typed (keptName, by the caller).
template <class Arg> WireScene sceneOfArgs(Arg arg, int ports) {
  WireScene s{};
  s.gid = strtoul(arg("gid").c_str(), nullptr, 10);
  s.ver = strtoul(arg("ver").c_str(), nullptr, 10);
  s.name = arg("name");
  for (char c : arg("sym")) if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.') s.sym += c;
  s.mask = atoi(arg("mask").c_str()) & ((1 << ports) - 1);
  std::string t = arg("t");
  const char *p = t.c_str();
  for (int i = 0; i < ports; i++) {
    char *end;
    long v = strtol(p, &end, 10);
    s.t[i] = end == p ? 0 : wireClamp((int)v, -100, 100);
    p = *end == ',' ? end + 1 : end;
  }
  for (int i = 0; i < ports; i++) if (!((s.mask >> i) & 1)) s.t[i] = 0;
  return s;
}
