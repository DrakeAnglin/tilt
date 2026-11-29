// Stand-in for ESP-IDF's esp_http_server.h on the host board, for the hub (it comes before the controller's in
// firmware/blinds_matter/test/host_esp): one HTTP request a test fills and reads. The test sets its method and URL, its
// length, the body that arrives (in pieces of `piece` bytes; a body shorter than the length: the connection closes
// after it), how many reads say "try again" first, its query string, and what runs during the first read; the
// handler's answer is kept (status, type, headers, text). The server: its settings and the routes registered are kept
// (hub_board.h: server), and hubhost::serve hands a request to the route that takes it. Tests only.
#pragma once
#include <sys/types.h>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include "esp_err.h"
#include "hub_board.h"
#define ESP_ERR_HTTPD_BASE 0xb000
#define ESP_ERR_HTTPD_RESULT_TRUNC (ESP_ERR_HTTPD_BASE + 3)
#define HTTPD_SOCK_ERR_FAIL -1
#define HTTPD_SOCK_ERR_TIMEOUT -3
enum http_method { HTTP_DELETE = 0, HTTP_GET = 1, HTTP_HEAD = 2, HTTP_POST = 3, HTTP_PUT = 4 };
struct httpd_req {
  int method = HTTP_GET;
  char uri[513] = {};                            // the path and its query, as sent
  size_t content_len = 0;
  std::string body;                              // what arrives, at most content_len
  size_t piece = 4096;                           // bytes per read at most
  int timeouts = 0;                              // the next reads that say "try again"
  std::string query;                             // the URL's query string ("" for none)
  size_t at = 0;                                 // bytes read so far
  std::string status = "200 OK", type, sent;     // the answer
  std::map<std::string, std::string> headers;    // the answer's headers, as set
  int sends = 0;
  std::function<void()> duringRead;              // runs once, inside the first read (what another task does meanwhile)
};
typedef struct httpd_req httpd_req_t;
inline int httpd_req_recv(httpd_req_t *r, char *buf, size_t n) {
  if (r->duringRead) { std::function<void()> fn = r->duringRead; r->duringRead = nullptr; fn(); }
  if (r->timeouts > 0) { r->timeouts--; return HTTPD_SOCK_ERR_TIMEOUT; }
  size_t left = r->body.size() > r->at ? r->body.size() - r->at : 0;
  if (!left) return 0;                           // closed
  size_t k = n < left ? n : left;
  if (k > r->piece) k = r->piece;
  memcpy(buf, r->body.data() + r->at, k);
  r->at += k;
  return (int)k;
}
inline esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *st) { r->status = st; return ESP_OK; }
inline esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *t) { r->type = t; return ESP_OK; }
inline esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s) { r->sent += s; r->sends++; return ESP_OK; }
inline esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t n) {
  if (r->query.empty()) return ESP_ERR_NOT_FOUND;
  strlcpy(buf, r->query.c_str(), n);
  return r->query.size() < n ? ESP_OK : ESP_ERR_HTTPD_RESULT_TRUNC;
}
inline esp_err_t httpd_query_key_value(const char *q, const char *key, char *val, size_t n) {
  std::string s = q, k = key;
  for (size_t i = 0; i <= s.size();) {
    size_t amp = s.find('&', i);
    if (amp == std::string::npos) amp = s.size();
    std::string part = s.substr(i, amp - i);
    size_t eq = part.find('=');
    if (eq != std::string::npos && part.substr(0, eq) == k) {
      std::string v = part.substr(eq + 1);
      strlcpy(val, v.c_str(), n);
      return v.size() < n ? ESP_OK : ESP_ERR_HTTPD_RESULT_TRUNC;
    }
    i = amp + 1;
  }
  return ESP_ERR_NOT_FOUND;
}
inline esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *field, const char *value) { r->headers[field] = value; return ESP_OK; }
inline esp_err_t httpd_resp_send(httpd_req_t *r, const char *buf, ssize_t n) {
  r->sent.append(buf, n < 0 ? strlen(buf) : (size_t)n);
  r->sends++;
  return ESP_OK;
}

// ---- the server
typedef void *httpd_handle_t;
typedef bool (*httpd_uri_match_func_t)(const char *tmpl, const char *uri, size_t len);
struct httpd_config_t {
  unsigned stack_size = 4096;
  uint16_t max_open_sockets = 7, max_uri_handlers = 8;
  bool lru_purge_enable = false;
  uint16_t recv_wait_timeout = 5;
  httpd_uri_match_func_t uri_match_fn = nullptr;
};
#define HTTPD_DEFAULT_CONFIG() httpd_config_t()
struct httpd_uri_t {
  const char *uri;
  int method;
  esp_err_t (*handler)(httpd_req_t *r);
  void *user_ctx;
};
// ESP-IDF's wildcard rule, as far as the hub's routes go: a template ending in '*' takes any URI that starts with
// what comes before it; any other only itself (len: the URI's length without its query).
inline bool httpd_uri_match_wildcard(const char *tmpl, const char *uri, size_t len) {
  size_t t = strlen(tmpl);
  if (t && tmpl[t - 1] == '*') return len >= t - 1 && !strncmp(tmpl, uri, t - 1);
  return len == t && !strncmp(tmpl, uri, len);
}
inline esp_err_t httpd_start(httpd_handle_t *h, const httpd_config_t *c) {
  hubhost::Server &s = hubhost::hubBoard().server;
  if (s.startFails) return ESP_FAIL;
  s.started = true;
  s.stack = c->stack_size; s.sockets = c->max_open_sockets; s.maxRoutes = c->max_uri_handlers;
  s.lru = c->lru_purge_enable; s.recvWait = c->recv_wait_timeout; s.wildcard = c->uri_match_fn == httpd_uri_match_wildcard;
  *h = &s;
  return ESP_OK;
}
// A route past max_uri_handlers is refused, as ESP-IDF's server does.
inline esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u) {
  hubhost::Server &s = *(hubhost::Server *)h;
  if ((int)s.routes.size() >= s.maxRoutes) return ESP_FAIL;
  s.routes.push_back(hubhost::Route{u->uri, u->method, (void *)u->handler});
  return ESP_OK;
}
namespace hubhost {
// A request through the server's routes, in the order they were registered (the first that matches takes it), as
// the server hands it on: the query from the URL. False if none matches (the server's own 404).
inline bool serve(httpd_req_t *r) {
  const Server &s = hubBoard().server;
  const char *q = strchr(r->uri, '?');
  size_t len = q ? (size_t)(q - r->uri) : strlen(r->uri);
  if (q) r->query = q + 1;
  for (const Route &x : s.routes) {
    bool match = s.wildcard ? httpd_uri_match_wildcard(x.uri.c_str(), r->uri, len) : x.uri.size() == len && !strncmp(x.uri.c_str(), r->uri, len);
    if (x.method == r->method && match) { ((esp_err_t(*)(httpd_req_t *))x.handler)(r); return true; }
  }
  return false;
}
}  // namespace hubhost
