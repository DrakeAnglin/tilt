// What the Tilt Hub adds to the host board (firmware/blinds_matter/test/host_esp/host_board.h): the headers in this
// folder are the SDK ones only the hub includes (lwip/sockets.h, app/server/Server.h for the one Matter call
// hub_store.h makes, and esp_tls.h, esp_crt_bundle.h, esp_heap_caps.h for push alerts: main/cloud.h), and their state
// is here. Random bytes, the MAC and the free memory (heapFree, heapMin) are the shared board's.
// This folder comes first on the include path of firmware/tilt_hub/test/hub_board_test.cpp. Tests only.
//
// What a test can do (namespace hubhost):
//   Matter         setFailSafe: a home app is adding the hub right now (off after a restart)
//   a fake iCloud  answer / answerWith: what happens to each next request (esp_tls.h), in order: an answer with a
//                  status and a body, given whole or `piece` bytes at a time with "try again" between; no connection;
//                  esp_tls_init fails; the write stops halfway; a write that says "try again" once; no answer at all;
//                  a connection that goes quiet (every read says "try again" and moves the board's clock 100 ms).
//                  A request with nothing set is a fault (and gets no connection). requests(): every request as sent
//                  (host, port, the full text). duringRequest(fn): fn runs once while the next request is out (what
//                  another task does meanwhile). No socket is ever opened
//   memory         setLargestBlock: the largest free block (esp_heap_caps.h); watchStarts / watchStops: how many
//                  times the low-point watch was started and stopped
// A restart puts all of these back.
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <vector>
#include "host_board.h"

namespace hubhost {

// What happens to one request (esp_tls.h).
enum TlsKind { TLS_ANSWER, TLS_NO_CONNECTION, TLS_INIT_FAILS, TLS_WRITE_STOPS, TLS_NO_ANSWER, TLS_QUIET };
struct TlsPlan {
  TlsKind kind = TLS_ANSWER;
  std::string text;                              // the whole answer, as it comes over the wire
  size_t piece = 0;                              // 0: given whole (up to each read's room); else bytes per read
  size_t writePiece = 0;                         // 0: the request taken whole; else bytes per write
  bool writeAgainOnce = false;                   // the first write says "try again"
};
struct TlsRequest { std::string host; int port = 0; std::string text; size_t read = 0; };   // read: answer bytes taken

struct HubBoard {
  bool failSafeArmed = false;
  std::deque<TlsPlan> plans;
  std::vector<TlsRequest> requests;
  std::function<void()> duringRequest;
  size_t largestBlock = 100000;
  int watchStarts = 0, watchStops = 0;
  int open = 0;                                  // connections made and not destroyed
};
inline HubBoard &hubBoard() { static HubBoard b; return b; }

inline void setFailSafe(bool armed) { hubBoard().failSafeArmed = armed; }

// An HTTP answer with this status and body (as iCloud sends it).
inline std::string httpText(int status, const std::string &body) {
  return "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
         std::to_string(body.size()) + "\r\n\r\n" + body;
}
inline void answerWith(const TlsPlan &p) { hubBoard().plans.push_back(p); }
inline void answer(int status, const std::string &body, size_t piece = 0) {
  TlsPlan p;
  p.text = httpText(status, body);
  p.piece = piece;
  answerWith(p);
}
inline void answerKind(TlsKind k) { TlsPlan p; p.kind = k; answerWith(p); }
inline const std::vector<TlsRequest> &requests() { return hubBoard().requests; }
inline size_t plansLeft() { return hubBoard().plans.size(); }
inline void duringRequest(std::function<void()> fn) { hubBoard().duringRequest = fn; }
inline void setLargestBlock(size_t n) { hubBoard().largestBlock = n; }

inline void hubRestart() { hubBoard() = HubBoard(); }
// Put back by the shared board's restart(), before the test program's own hook (this one is added first).
inline const bool hooked = (host::onRestart(hubRestart), true);

}  // namespace hubhost
