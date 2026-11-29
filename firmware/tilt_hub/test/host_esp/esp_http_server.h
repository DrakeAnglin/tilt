// Stand-in for ESP-IDF's esp_http_server.h on the host board, for the hub (it comes before the controller's in
// firmware/blinds_matter/test/host_esp): one HTTP request a test fills and reads. The test sets its length, the body
// that arrives (in pieces of `piece` bytes; a body shorter than the length: the connection closes after it), how many
// reads say "try again" first, its query string, and what runs during the first read; the handler's answer is kept
// (status, type, text). Tests only.
#pragma once
#include <cstring>
#include <functional>
#include <string>
#include "esp_err.h"
#define ESP_ERR_HTTPD_BASE 0xb000
#define ESP_ERR_HTTPD_RESULT_TRUNC (ESP_ERR_HTTPD_BASE + 3)
#define HTTPD_SOCK_ERR_FAIL -1
#define HTTPD_SOCK_ERR_TIMEOUT -3
struct httpd_req {
  size_t content_len = 0;
  std::string body;                              // what arrives, at most content_len
  size_t piece = 4096;                           // bytes per read at most
  int timeouts = 0;                              // the next reads that say "try again"
  std::string query;                             // the URL's query string ("" for none)
  size_t at = 0;                                 // bytes read so far
  std::string status = "200 OK", type, sent;     // the answer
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
