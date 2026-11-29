// What the Tilt Hub adds to the host board (firmware/blinds_matter/test/host_esp/host_board.h): the headers in this
// folder are the SDK ones only the hub includes (lwip/sockets.h: the UDP socket to the controllers; esp_tls.h, esp_crt_bundle.h, esp_heap_caps.h for push
// alerts: main/cloud.h; mdns.h and bootloader_random.h for main/hub_matter.h; esp_partition.h, esp_ota_ops.h,
// esp_app_desc.h and esp_http_server.h for main/hub_update.h; esp_wifi.h for main/hub_care.h; esp_netif.h, and more of
// esp_http_server.h, esp_wifi.h and esp_heap_caps.h, for main/hub_api.h), and their state is here. Matter,
// OpenThread and the Bluetooth scan are not stood in for: each is behind the hub's own seam (hub_matter.h MatterChip,
// hub_care.h ThreadChip and BleChip), faked in the test program. Random bytes, the MAC and the free memory (heapFree, heapMin) are the shared board's.
// This folder comes first on the include path of firmware/tilt_hub/test/hub_board_test.cpp. Tests only.
//
// What a test can do (namespace hubhost):
//   Bonjour        services: each one announced (mdns.h), by "<instance>.<type>.<proto>": its port, its text
//                  record, and how many times it was added and its text set; removed: each one taken off, in order
//   the UDP socket sent(): every datagram the hub sent (lwip/sockets.h), with the address it went to; onSend(fn):
//                  fn gets each one as it is sent (the controllers on Thread: they may answer with arrive());
//                  arrive(from, bytes): a datagram for the hub's next recvfrom, in order
//   random source  randomSourceOn: bootloader_random_enable was called and not yet disabled
//   a fake iCloud  answer / answerWith: what happens to each next request (esp_tls.h), in order: an answer with a
//                  status and a body, given whole or `piece` bytes at a time with "try again" between; no connection;
//                  esp_tls_init fails; the write stops halfway; a write that says "try again" once; no answer at all;
//                  a connection that goes quiet (every read says "try again" and moves the board's clock 100 ms).
//                  A request with nothing set is a fault (and gets no connection). requests(): every request as sent
//                  (host, port, the full text). duringRequest(fn): fn runs once while the next request is out (what
//                  another task does meanwhile). No socket is ever opened
//   memory         setLargestBlock: the largest free block (esp_heap_caps.h); watchStarts / watchStops: how many
//                  times the low-point watch was started and stopped; heap: what heap_caps_get_info gives
//   Wi-Fi          aps: the networks a scan finds (esp_wifi.h); scanFails: a scan does not start; scanHidden: the
//                  last scan asked for hidden networks; wifiDisconnects / wifiConnects: how many times each was asked;
//                  joined and apRssi: on a network, and its signal (esp_wifi_sta_get_ap_info, which apAsks counts);
//                  setIp: the hub's address on it (esp_netif.h; "0.0.0.0" for none), noStation: no Wi-Fi interface
//   the web server server (esp_http_server.h): started, its settings and its routes in order; startFails: it does
//                  not start. serve(r): a request through the routes, as the server hands it on
// A restart puts all of these back. The chip's own, which a restart keeps:
//   the spare slot spare(): its bytes (esp_partition.h: erased bytes are 0xFF), and how many writes and erases it
//                  had; wipeSpare() erases it and puts the counts back
//   the firmware   appVersion(): the version the running firmware says it is (esp_app_desc.h); rollbackAsks(): how
//                  many times going back to the other slot was asked for (esp_ota_ops.h)
#pragma once
#include <netinet/in.h>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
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

struct Dgram { sockaddr_in6 peer = {}; std::string bytes; };   // a datagram, and where it came from or went to
struct Service { int port = 0; std::map<std::string, std::string> txt; int adds = 0, sets = 0; };   // on Bonjour (mdns.h)
struct WifiAp { std::string ssid; int channel = 1, rssi = -50; };   // a Wi-Fi network in range (esp_wifi.h)
struct Route { std::string uri; int method = 0; void *handler = nullptr; };   // a route of the web server (esp_http_server.h)
struct Server {
  bool started = false, startFails = false;
  unsigned stack = 0;
  int sockets = 0, maxRoutes = 0, recvWait = 0;
  bool lru = false, wildcard = false;            // wildcard: its URI matching is ESP-IDF's wildcard rule
  std::vector<Route> routes;
};
struct HeapInfo { size_t free = 120000, largest = 60000, used = 90000, low = 70000, blocks = 400; };   // esp_heap_caps.h

struct HubBoard {
  std::map<std::string, Service> services;
  std::vector<std::string> removed;
  std::deque<Dgram> inbox;
  std::vector<Dgram> sent;
  std::function<void(const Dgram &)> onSend;
  bool randomSourceOn = false;
  std::deque<TlsPlan> plans;
  std::vector<TlsRequest> requests;
  std::function<void()> duringRequest;
  size_t largestBlock = 100000;
  int watchStarts = 0, watchStops = 0;
  int open = 0;                                  // connections made and not destroyed
  std::vector<WifiAp> aps;                       // the Wi-Fi networks in range (esp_wifi.h)
  bool scanFails = false, scanHidden = false;    // a Wi-Fi scan does not start; the last one asked for hidden ones
  int wifiDisconnects = 0, wifiConnects = 0;
  bool joined = true;                            // on a Wi-Fi network (esp_wifi_sta_get_ap_info)
  int apRssi = -48, apAsks = 0;
  uint32_t ip = 0;                               // the station's address, as ESP-IDF keeps it (first number lowest)
  bool noStation = false;                        // no Wi-Fi station interface (esp_netif.h)
  Server server;
  HeapInfo heap;
};
inline HubBoard &hubBoard() { static HubBoard b; return b; }
inline void setIp(const char *dotted) {
  unsigned a = 0, b = 0, c = 0, d = 0;
  sscanf(dotted, "%u.%u.%u.%u", &a, &b, &c, &d);
  hubBoard().ip = a | b << 8 | c << 16 | d << 24;
}

inline const Service *service(const std::string &name) { auto it = hubBoard().services.find(name); return it == hubBoard().services.end() ? nullptr : &it->second; }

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

inline const std::vector<Dgram> &sent() { return hubBoard().sent; }
inline void onSend(std::function<void(const Dgram &)> fn) { hubBoard().onSend = fn; }
inline void arrive(const sockaddr_in6 &from, const std::string &bytes) { Dgram d; d.peer = from; d.bytes = bytes; hubBoard().inbox.push_back(d); }

inline void hubRestart() { hubBoard() = HubBoard(); }

struct Spare { std::vector<uint8_t> bytes; int writes = 0, erases = 0; };
inline Spare &spare() { static Spare s; return s; }
inline void wipeSpare() { spare() = Spare(); }
inline std::string &appVersion() { static std::string v = "0.3.4"; return v; }
inline int &rollbackAsks() { static int n = 0; return n; }
// Put back by the shared board's restart(), before the test program's own hook (this one is added first).
inline const bool hooked = (host::onRestart(hubRestart), true);

}  // namespace hubhost
