// What comes in by request letter, over Bluetooth (ble.h) and through the Tilt Hub (hub_link.h hubHeard): the one
// place that says which letter gets which answer. Tested on the Mac (test/controller_test.cpp).
//
//   'H' hello                                        both ways in
//   'P' + pairing JSON: Pairing as the first Owner   Bluetooth only (never over Thread)
//   'A' + pairing JSON: a Join request               through the hub only
//   'R' + the same JSON: a Recovery (people.h)       both
//   'Q' the Recovery's progress                      both
//   'X' + a sealed command (sec.h)                   both
//   anything else: 400 {"err":"unknown request"}
//
// And the Bluetooth service's own rules: how long a request may be, whose answer a read gets, the scan response.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "sec.h"
#include "people.h"                              // recoverDo, recoverStateJson
#include "tilt_link.h"                           // the letters (DG_...)

std::string helloJson();                         // web.h
enum Via { VIA_BLE, VIA_HUB };                   // the way a request came in

// The status ("200", "400 Bad Request", ...: the first digit is what counts) and the JSON answer in out. fromHub, for
// 'X': set when the command was sealed with the hub's key (secDo).
const char *letterDo(char letter, const std::string &body, std::string &out, Via via, bool *fromHub = nullptr) {
  if (letter == DG_HELLO) { out = helloJson(); return "200"; }
  if (letter == DG_PAIR && via == VIA_BLE) return pairDo(body, out);
  if (letter == DG_ASK && via == VIA_HUB) return pairDo(body, out, true);
  if (letter == DG_RECOVER) return recoverDo(body, out);
  if (letter == DG_RECOVER_STATE) { out = recoverStateJson(); return "200"; }
  if (letter == DG_COMMAND) return secDo(body, out, nullptr, fromHub);
  out = "{\"err\":\"unknown request\"}";
  return "400";
}

// ---- Bluetooth: the app writes a request (the letter, then its body) and reads the answer: the status digit and
// the JSON. The answer belongs to the connection that asked: nobody else can read it.
const uint16_t BLE_NO_CONN = 0xFFFF;
inline bool bleRequestSizeOk(size_t n) { return n >= 1 && n <= 2300; }
struct BleAnswers {
  std::string answer = "2{}";                    // the last answer (none asked yet: "2{}", which no connection owns)
  uint16_t conn = BLE_NO_CONN;                   // the connection it belongs to
  // A request from connection c. False when its size is refused: the last answer stays.
  bool write(uint16_t c, const std::string &in) {
    if (!bleRequestSizeOk(in.size())) return false;
    std::string out;
    const char *st = letterDo(in[0], in.substr(1), out, VIA_BLE);
    answer = std::string(1, st[0]) + out;
    conn = c;
    return true;
  }
  std::string read(uint16_t c) const { return c == conn ? answer : "4{\"err\":\"no answer for you\"}"; }
};

// The service's UUID, B11D0001-7A3C-4F52-9E0D-6C2A91D4E5F0, in the byte order Bluetooth sends it (last byte first).
#define BLINDS_SVC_BYTES 0xF0, 0xE5, 0xD4, 0x91, 0x2A, 0x6C, 0x0D, 0x9E, 0x52, 0x4F, 0x3C, 0x7A, 0x01, 0x00, 0x1D, 0xB1
// Scan response: the service's UUID (so the app can scan for it) and a short name: "Tilt new" while nobody owns it
// (a Tilt Hub nearby looks for that to tell the app a new controller is waiting), else "Tilt".
inline std::vector<uint8_t> bleScanResponse(bool owned) {
  const char *name = owned ? "Tilt" : "Tilt new";
  std::vector<uint8_t> r = {17, 0x07, BLINDS_SVC_BYTES};
  r.push_back((uint8_t)(strlen(name) + 1));
  r.push_back(0x09);
  r.insert(r.end(), name, name + strlen(name));
  return r;
}
