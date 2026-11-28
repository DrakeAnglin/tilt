// Stand-in for ESP-IDF's esp_tls.h on the host board: a fake iCloud. Each connection takes the next plan a test set
// (hub_board.h: answer, answerWith), keeps the request as sent, and gives the planned answer. No socket is opened.
// Tests only.
#pragma once
#include <sys/types.h>
#include <cstring>
#include "esp_err.h"
#include "hub_board.h"

#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880

typedef struct {
  esp_err_t (*crt_bundle_attach)(void *conf);
  int timeout_ms;
} esp_tls_cfg_t;
struct esp_tls_t {
  hubhost::TlsPlan plan;
  size_t req = 0;                                // its place in hubBoard().requests
  size_t given = 0;                              // answer bytes given so far
  bool wantNext = false;                         // a piece was given: the next read says "try again"
  bool wroteOnce = false;
  bool connected = false;
};

inline esp_tls_t *esp_tls_init() {
  hubhost::HubBoard &b = hubhost::hubBoard();
  hubhost::TlsPlan p;
  if (b.plans.empty()) { host::fault("a request to iCloud with no answer set"); p.kind = hubhost::TLS_NO_CONNECTION; }
  else { p = b.plans.front(); b.plans.pop_front(); }
  if (p.kind == hubhost::TLS_INIT_FAILS) return nullptr;
  esp_tls_t *t = new esp_tls_t;
  t->plan = p;
  return t;
}
inline int esp_tls_conn_new_sync(const char *host, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *t) {
  hubhost::HubBoard &b = hubhost::hubBoard();
  if (!cfg || !cfg->crt_bundle_attach) host::fault("esp_tls_conn_new_sync with no certificate bundle");
  hubhost::TlsRequest r;
  r.host.assign(host, hostlen);
  r.port = port;
  t->req = b.requests.size();
  b.requests.push_back(r);
  if (b.duringRequest) { std::function<void()> fn = b.duringRequest; b.duringRequest = nullptr; fn(); }
  if (t->plan.kind == hubhost::TLS_NO_CONNECTION) return -1;
  t->connected = true;
  b.open++;
  return 1;
}
inline ssize_t esp_tls_conn_write(esp_tls_t *t, const void *data, size_t len) {
  if (!t->connected) { host::fault("esp_tls_conn_write with no connection"); return -1; }
  hubhost::TlsRequest &r = hubhost::hubBoard().requests[t->req];
  if (t->plan.writeAgainOnce && !t->wroteOnce) { t->wroteOnce = true; return ESP_TLS_ERR_SSL_WANT_WRITE; }
  if (t->plan.kind == hubhost::TLS_WRITE_STOPS && !r.text.empty()) return -1;
  size_t n = len;
  if (t->plan.kind == hubhost::TLS_WRITE_STOPS) n = len / 2;
  else if (t->plan.writePiece && n > t->plan.writePiece) n = t->plan.writePiece;
  r.text.append((const char *)data, n);
  return (ssize_t)n;
}
inline ssize_t esp_tls_conn_read(esp_tls_t *t, void *buf, size_t room) {
  if (!t->connected) { host::fault("esp_tls_conn_read with no connection"); return -1; }
  if (t->plan.kind == hubhost::TLS_QUIET) { host::advanceMs(100); return ESP_TLS_ERR_SSL_WANT_READ; }
  if (t->plan.kind == hubhost::TLS_NO_ANSWER) return 0;
  if (t->wantNext) { t->wantNext = false; return ESP_TLS_ERR_SSL_WANT_READ; }
  size_t left = t->plan.text.size() - t->given;
  if (!left) return 0;                           // the end: the server closed (HTTP/1.0)
  size_t n = left < room ? left : room;
  if (t->plan.piece && n > t->plan.piece) n = t->plan.piece;
  memcpy(buf, t->plan.text.data() + t->given, n);
  t->given += n;
  hubhost::hubBoard().requests[t->req].read = t->given;
  t->wantNext = t->plan.piece != 0;
  return (ssize_t)n;
}
inline int esp_tls_conn_destroy(esp_tls_t *t) {
  if (!t) return -1;
  if (t->connected) hubhost::hubBoard().open--;
  delete t;
  return 0;
}
