// What the app asks the Tilt Hub: the relay to a controller, the hub's info, backups and network, its commands
// (hubCommand), the HTTP handlers and their routes (httpBegin). Part of hub.cpp. Thread goes through hub_care.h's
// ThreadChip and Matter through hub_matter.h's MatterChip, so this file runs on the Mac
// (firmware/tilt_hub/test/hub_board_test.cpp).
#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <mdns.h>
#include <nvs.h>
#include "tilt_link.h"                           // statusLine, LINK_PROTO
#include "wire.h"                                // queryValue, jq
#include "hub_store.h"                           // ctrls, findCtrl, stateMx, nv, ms, saveCtrls
#include "hub_pair.h"                            // people, keyMx, pairDo, secDo, hubId, hubOwned, htopic, hboot
#include "hub_alerts.h"                          // alertRaise
#include "hub_matter.h"                          // matterChip, homesJson, homeShow, homeCodeJson, shareCodeJson
#include "hub_ctrl.h"                            // ask
#include "hub_care.h"                            // threadChip, newOnes, backupSlot, BackupMeta
#include "hub_update.h"                          // hUpload, hHubUpdate, hubUpdate
#include "hub_status.h"                          // lightTest, rgbSet
// ---- the app: http://<hub>/c/<id>/x...  (the same requests as to a controller on Wi-Fi)
static std::string hubIp() {
  esp_netif_ip_info_t info = {};
  esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (nif) esp_netif_get_ip_info(nif, &info);
  char ip[20];
  snprintf(ip, sizeof ip, IPSTR, IP2STR(&info.ip));
  return ip;
}
static bool netUp() { return hubIp() != "0.0.0.0"; }
static void announce(int c) {
  std::string ip = hubIp();
  if (ip == "0.0.0.0") return;
  Ctrl &k = ctrls[c];
  std::string host = ip + "/c/" + k.s.id, inst = k.s.id;
  for (auto &ch : inst) ch = toupper(ch);
  inst += " via Tilt Hub";                         // not the controller's own name (it uses that on Wi-Fi)
  mdns_txt_item_t txt[] = {{"id", k.s.id}, {"ip", host.c_str()}, {"owned", k.own == 0 ? "0" : "1"}, {"name", k.name}, {"via", "hub"}};
  esp_err_t e = mdns_service_txt_set_for_host(inst.c_str(), "_tilt", "_tcp", nullptr, txt, 5);
  if (e != ESP_OK) e = mdns_service_add_for_host(inst.c_str(), "_tilt", "_tcp", nullptr, 80, txt, 5);
  k.announced = e == ESP_OK;
  ESP_LOGI(TAG, "announced %s as %s: %s", inst.c_str(), host.c_str(), esp_err_to_name(e));
}
// Stop pointing the app at controller c through the hub: its "<ID> via Tilt Hub" record goes.
static void unannounce(int c) {
  std::string inst = ctrls[c].s.id;
  for (auto &ch : inst) ch = toupper(ch);
  mdns_service_remove_for_host((inst + " via Tilt Hub").c_str(), "_tilt", "_tcp", nullptr);
  ctrls[c].announced = false;
}
static const char *reason(int st) { return statusLine(st); }   // tilt_link.h: one table for the link and the app
static esp_err_t hRelay(httpd_req_t *r) {
  const char *u = r->uri + 3;                    // after "/c/"
  char id[13] = {0};
  strlcpy(id, u, sizeof id);
  const char *rest = u + strlen(id);
  std::string path(rest);
  size_t q = path.find('?');
  if (q != std::string::npos) path.resize(q);
  xSemaphoreTake(stateMx, portMAX_DELAY);
  Held held = heldAt(findCtrl(id));              // the request goes only to this controller (hub_store.h Held)
  xSemaphoreGive(stateMx);
  int c = held.c;
  // Unknown here: gone (reset, or the hub was reset); the app offers to remove it. Known but not heard from since the
  // hub started: not answering yet.
  if (c < 0) { httpd_resp_set_status(r, "410 Gone"); return httpd_resp_sendstr(r, "{\"err\":\"not on this hub\"}"); }
  if (!ctrls[c].addrOk) { httpd_resp_set_status(r, "504 Gateway Timeout"); return httpd_resp_sendstr(r, "{\"err\":\"the controller has not checked in yet\"}"); }
  if (r->method == HTTP_POST && path == "/api/update") return hUpload(r, c);
  char type = 0;
  if (r->method == HTTP_GET && path == "/x/hello") type = 'H';
  else if (r->method == HTTP_POST && path == "/x") type = 'X';
  else if (r->method == HTTP_POST && path == "/x/ask") type = 'A';
  else if (r->method == HTTP_POST && path == "/x/recover") type = 'R';      // no owner left: turn a blind to get in
  else if (r->method == HTTP_GET && path == "/x/recstate") type = 'Q';
  // No /x/pair: a controller takes its first owner over Bluetooth only (blinds_matter/main/hub_link.h).
  if (!type) { httpd_resp_set_status(r, "404 Not Found"); return httpd_resp_sendstr(r, "{\"err\":\"not through the hub\"}"); }
  std::string body;
  if (r->method == HTTP_POST) {
    if (r->content_len > 2200) { httpd_resp_set_status(r, "400 Bad Request"); return httpd_resp_sendstr(r, "{\"err\":\"too big\"}"); }
    body.resize(r->content_len);
    size_t got = 0;
    while (got < body.size()) { int n = httpd_req_recv(r, &body[got], body.size() - got); if (n == HTTPD_SOCK_ERR_TIMEOUT) continue; if (n <= 0) return ESP_FAIL; got += n; }
  }
  xSemaphoreTake(stateMx, portMAX_DELAY);
  bool still = stillHeld(held);                  // its place may have changed hands while the body was read
  Ctrl &k = ctrls[c];                            // the hello from memory, while it is still the same start of the controller
  std::string h = still && type == 'H' && !k.hello.empty() && !strcmp(k.helloBoot, k.pushBoot) && ms() - k.seen < 1200000 ? k.hello : "";
  xSemaphoreGive(stateMx);
  if (!still) { httpd_resp_set_status(r, "410 Gone"); return httpd_resp_sendstr(r, "{\"err\":\"not on this hub\"}"); }
  if (!h.empty()) { httpd_resp_set_type(r, "application/json"); httpd_resp_set_hdr(r, "Cache-Control", "no-store"); return httpd_resp_send(r, h.data(), h.size()); }
  std::string ans;
  int st = ask(held, type, body, ans, type == 'A' || type == 'R' ? 4000 : 2500);
  httpd_resp_set_status(r, reason(st));
  if (!st) return httpd_resp_sendstr(r, "{\"err\":\"the controller did not answer through the hub\"}");
  httpd_resp_set_type(r, st == 200 && type == 'X' ? "application/octet-stream" : "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, ans.data(), ans.size());
}
// What the hub knows, for whoever is looking (no keys, no network key).
// The Thread signal of an attached controller, from the hub's list of attached devices (t: a look at Thread; its
// link-local address is fe80:: + its Thread address with the local bit flipped). rssi 127: not attached right now.
static void childSignal(const Ctrl &k, const ThreadLook &t, int &rssi, int &lqi) {
  rssi = 127; lqi = 0;
  if (!k.addrOk) return;
  const uint8_t *a = (const uint8_t *)&k.addr.sin6_addr;
  uint8_t ext[8];
  memcpy(ext, a + 8, 8);
  ext[0] ^= 0x02;
  for (const ThreadChild &ci : t.kids) if (!memcmp(ci.ext, ext, 8)) { rssi = ci.avgRssi; lqi = ci.lqiIn; }
}
static void announceHub();
// ---- what the hub tells its people (inside the secured channel; the public /hub only says "a Tilt Hub, owned or not")
// A Guest sees only the controllers it may use, and no new ones nearby (those are for setting up: an Owner's).
static std::string infoJson(int slot, bool owner) {
  wifi_ap_record_t ap = {};
  int wifiRssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
  ThreadLook t = threadChip().look();
  int channel = t.channel;
  std::string j = "{\"ok\":1,\"hub\":\"tilt\",\"proto\":" + std::to_string(LINK_PROTO) + ",\"fw\":\"" + std::string(esp_app_get_description()->version) + "\",\"up\":" + std::to_string(ms() / 1000) +
                  ",\"ip\":\"" + hubIp() + "\",\"wifi\":" + std::to_string(wifiRssi) + ",\"ch\":" + std::to_string(channel) + ",\"c\":[";
  xSemaphoreTake(stateMx, portMAX_DELAY);
  bool first = true;
  for (int c = 0; c < MAX_CTRL; c++) {
    if (!ctrls[c].used) continue;
    Ctrl &k = ctrls[c];
    if (!owner) { xSemaphoreTake(keyMx, portMAX_DELAY); bool may = people.mayUse(slot, k.s.id); xSemaphoreGive(keyMx); if (!may) continue; }
    int rssi, lqi;
    childSignal(k, t, rssi, lqi);
    char nums[200];
    snprintf(nums, sizeof nums, ",\"key\":%d,\"seenS\":%ld,\"pct\":%d,\"low\":%d,\"rssi\":%d,\"lqi\":%d,\"ota\":%d,\"otaPct\":%d,\"ep\":[%d,%d,%d]", k.s.keyState, k.seen ? (long)((ms() - k.seen) / 1000) : -1L,
             k.pct, k.low, rssi, lqi, k.otaSt, k.otaPct, k.s.ep[0], k.s.ep[1], k.s.ep[2]);
    std::string tailj = std::string(nums) + (k.otaErr[0] ? ",\"otaErr\":\"" + std::string(k.otaErr) + "\"" : std::string()) +
                        (k.s.keyState ? ",\"hubCid\":\"" + hexOf(k.s.cid, 8) + "\"" : std::string()) +   // the hub's own key on it (its join request)
                        (k.chg >= 0 ? ",\"chg\":" + std::to_string(k.chg) : std::string()) +   // on the charging cable (not said by an older controller)
                        (k.src >= 0 ? ",\"src\":" + std::to_string(k.src) : std::string()) +   // Power source, as sent (not said by an older controller)
                        ",\"own\":" + std::to_string(k.own) + "}";                                            // it has an owner (-1 not known)
    j += std::string(first ? "" : ",") + "{\"id\":\"" + std::string(k.s.id, strnlen(k.s.id, 12)) + "\",\"name\":" + jq(k.name) +
         ",\"fw\":\"" + std::string(k.fw, strnlen(k.fw, 23)) + "\"" + tailj;
    first = false;
  }
  xSemaphoreGive(stateMx);
  j += "]," + homesJson() + "," + cloudJson() + ",\"heap\":" + std::to_string(esp_get_free_heap_size()) + ",\"heapMin\":" + std::to_string(esp_get_minimum_free_heap_size()) + ",\"new\":[";
  xSemaphoreTake(newMx, portMAX_DELAY);
  first = true;
  for (auto &n : newOnes) {
    if (!owner || !n.seen || ms() - n.seen > 300000) continue;
    char line[100];
    snprintf(line, sizeof line, "%s{\"ble\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"rssi\":%d,\"ageS\":%lu}", first ? "" : ",", n.addr[5], n.addr[4], n.addr[3], n.addr[2], n.addr[1], n.addr[0],
             n.rssi, (unsigned long)((ms() - n.seen) / 1000));
    j += line;
    first = false;
  }
  xSemaphoreGive(newMx);
  return j + "]}";
}
static std::string backupsJson() {
  std::string j = "{\"ok\":1,\"b\":[";
  bool first = true;
  for (int i = 0; i < MAX_BACKUPS; i++) {
    char key[16]; snprintf(key, sizeof key, "bm%d", i);
    BackupMeta m; size_t n = sizeof m;
    if (nvs_get_blob(nv, key, &m, &n) != ESP_OK || n != sizeof m) continue;
    m.name[32] = 0;
    j += std::string(first ? "" : ",") + "{\"id\":\"" + m.id + "\",\"name\":" + jq(m.name) + ",\"when\":" + std::to_string(m.when) + "}";
    first = false;
  }
  return j + "]}";
}
static std::string backupJson(const char *id) {
  int i = backupSlot(id, false);
  if (i < 0) return "{\"ok\":0,\"err\":\"no backup of that controller\"}";
  char key[16]; snprintf(key, sizeof key, "bk%d", i);
  static uint8_t blob[2048];
  size_t n = sizeof blob;
  if (nvs_get_blob(nv, key, blob, &n) != ESP_OK) return "{\"ok\":0,\"err\":\"no backup\"}";
  return "{\"ok\":1,\"d\":\"" + hexOf(blob, n) + "\"}";
}
// A new controller takes the place of an old one: its Apple Home tiles move over (Home keeps the same blinds, rooms
// and automations), and so does its place in each person's Hub access (hub_people.h ctrlReplaced: a Guest that had
// the old one ticked has the new one). Only for a controller the hub met in the last 15 minutes, and not while the
// hub updates either one (the update task would go on in an emptied place). The old one's place is emptied: nothing
// of it is left. Matter's lock first, then stateMx, then keyMx: the order the Matter thread takes the first two in
// (applyStatus), and keyMx inside stateMx as infoJson takes it.
static std::string replaceJson(const char *o, const char *n2) {
  if (matterUp) matterChip().lock();             // the new controller's own tiles go (Matter not running: none made)
  xSemaphoreTake(stateMx, portMAX_DELAY);
  int a = findCtrl(o), b = findCtrl(n2);
  const char *why = a < 0 || b < 0 || a == b ? "unknown controller" : !ctrls[b].justMet.open(uptimeMs()) ? "only just after setup"
                    : otaFor == a || otaFor == b ? "the hub is updating a controller" : nullptr;
  if (!why) {
    for (int p = 0; p < PORTS; p++) {
      if (ctrls[b].s.ep[p] && matterUp) matterChip().tileDrop(ctrls[b].s.ep[p]);
      ctrls[b].s.ep[p] = ctrls[a].s.ep[p]; ctrls[b].tileLift[p] = ctrls[b].tileOp[p] = -1; ctrls[b].tileLabel[p][0] = 0;
    }
    ctrls[b].s.sep = ctrls[a].s.sep;
    unannounce(a);
    xSemaphoreTake(keyMx, portMAX_DELAY);        // under stateMx: no /api/info sees the old place gone and access not moved
    people.ctrlReplaced(o, n2);
    xSemaphoreGive(keyMx);
    cleanPlace(a);
    saveCtrls();
    ESP_LOGI(TAG, "%s replaces %s (Home tiles moved)", n2, o);
  }
  xSemaphoreGive(stateMx);
  if (matterUp) matterChip().unlock();
  if (why) return std::string("{\"ok\":0,\"err\":\"") + why + "\"}";
  homeShow(b);
  return "{\"ok\":1}";
}
static std::string netJson() {
  std::vector<uint8_t> tlvs;
  if (!threadChip().dataset(tlvs)) return "{\"ok\":0,\"err\":\"no Thread network\"}";
  return "{\"ok\":1,\"ds\":\"" + hexOf(tlvs.data(), (int)tlvs.size()) + "\"}";
}

static std::string qv(const std::string &q, const char *key) { return queryValue(q, key); }   // decoded, as a controller's arg() (wire.h)
// One command from a phone that is in. Owner-only unless said otherwise.
static std::string hubCommand(int slot, const std::string &cmd) {
  size_t qi = cmd.find('?');
  std::string path = cmd.substr(0, qi), q = qi == std::string::npos ? "" : cmd.substr(qi + 1);
  bool owner = people.keys[slot].role == 1;
  if (const char *why = hubPermit(path, owner ? HUB_OWNER : HUB_GUEST)) return std::string("{\"ok\":0,\"err\":\"") + why + "\"}";
  if (path == "/api/info") {                    // owners also get the hub's alert name (their phones watch it for its pushes)
    std::string j = infoJson(slot, owner);
    return owner ? "{\"topic\":\"" + hexOf(htopic, 16) + "\"," + j.substr(1) : j;
  }
  {                                              // the people: hub_people.h peopleCommand (the list, rename, join, let in, remove...)
    HubReach reach;
    PeopleAnswer a = peopleCommand(people, reach, slot, path, q, askCode);
    if (a.handled) {
      if (a.announce) announceHub();             // no owner left: it says so (a new person can connect)
      return a.json;
    }
  }
  if (path == "/api/light") {                    // test: which light is which on this board (lights.h). For a minute.
    lightTest.openFor(uptimeMs(), 60000);
    std::string l = qv(q, "l");
    if (l == "15") { gpio_set_level(GPIO_NUM_15, qv(q, "v") == "1" ? 1 : 0); return "{\"ok\":1}"; }
    if (l == "8") { rgbSet(atoi(qv(q, "r").c_str()), atoi(qv(q, "g").c_str()), atoi(qv(q, "b").c_str())); return "{\"ok\":1}"; }
    return "{\"ok\":0,\"err\":\"l=15&v=0|1 or l=8&r=&g=&b=\"}";
  }
  if (path == "/api/net") return netJson();
  if (path == "/api/mem" && owner) {             // where the memory goes: free, biggest block, and each task's stack low point
    multi_heap_info_t h; heap_caps_get_info(&h, MALLOC_CAP_INTERNAL);
    std::string j = "{\"ok\":1,\"free\":" + std::to_string(h.total_free_bytes) + ",\"big\":" + std::to_string(h.largest_free_block) +
                    ",\"used\":" + std::to_string(h.total_allocated_bytes) + ",\"min\":" + std::to_string(h.minimum_free_bytes) +
                    ",\"blocks\":" + std::to_string(h.allocated_blocks) + ",\"tasks\":{";
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *t = (TaskStatus_t *)malloc(n * sizeof(TaskStatus_t));
    if (t) {
      n = uxTaskGetSystemState(t, n, nullptr);
      for (UBaseType_t i = 0; i < n; i++)
        j += std::string(i ? "," : "") + "\"" + t[i].pcTaskName + "\":" + std::to_string(t[i].usStackHighWaterMark);
      free(t);
    }
    return j + "}}";
  }
  if (path == "/api/testalert") { alertRaise(htopic, "test", 9, "Tilt Hub"); return "{\"ok\":1}"; }   // a push to the hub's owners, to try the path
  if (path == "/api/hubupdate") { hubUpdate.openFor(uptimeMs(), 300000); return "{\"ok\":1}"; }   // one hub update, 5 minutes
  if (path == "/api/upload") {                   // allow one firmware upload for this controller, for 5 minutes
    xSemaphoreTake(stateMx, portMAX_DELAY);
    int c = findCtrl(qv(q, "id").c_str());
    if (c >= 0) ctrls[c].upload.openFor(uptimeMs(), 300000);
    xSemaphoreGive(stateMx);
    return c >= 0 ? "{\"ok\":1}" : "{\"ok\":0,\"err\":\"no such controller\"}";
  }
  if (path == "/api/homecode") return homeCodeJson();   // the hub's own code, its window opened now (hub_matter.h)
  if (path == "/api/sharecode") return shareCodeJson();   // a one-time code for a second home app (Alexa)
  if (path == "/api/backups") return backupsJson();
  if (path == "/api/backup") return backupJson(qv(q, "id").c_str());
  if (path == "/api/replace") return replaceJson(qv(q, "old").c_str(), qv(q, "new").c_str());
  return "{\"ok\":0,\"err\":\"unknown command\"}";
}

static std::string helloJson() {
  return "{\"id\":\"" + hubId() + "\",\"name\":\"Tilt Hub\",\"fw\":\"" + std::string(esp_app_get_description()->version) + "\",\"boot\":\"" + hexOf(hboot, 4) +
         "\",\"owned\":" + (hubOwned() ? "1" : "0") + ",\"kind\":\"hub\",\"proto\":" + std::to_string(LINK_PROTO) + "}";
}
static esp_err_t sendStatus(httpd_req_t *r, int st, const std::string &body, bool binary = false) {
  httpd_resp_set_status(r, reason(st));
  httpd_resp_set_type(r, binary ? "application/octet-stream" : "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, body.data(), body.size());
}
static bool readBody(httpd_req_t *r, std::string &b, size_t max) {
  if (r->content_len > max) return false;
  b.resize(r->content_len);
  size_t got = 0;
  while (got < b.size()) { int n = httpd_req_recv(r, &b[got], b.size() - got); if (n == HTTPD_SOCK_ERR_TIMEOUT) continue; if (n <= 0) return false; got += n; }
  return true;
}
static esp_err_t hHello(httpd_req_t *r) { return sendStatus(r, 200, helloJson()); }
static esp_err_t hPair(httpd_req_t *r) { std::string b, out; if (!readBody(r, b, 600)) return sendStatus(r, 400, "{\"err\":\"bad request\"}"); return sendStatus(r, pairDo(b, out, false), out); }
static esp_err_t hAsk(httpd_req_t *r) { std::string b, out; if (!readBody(r, b, 600)) return sendStatus(r, 400, "{\"err\":\"bad request\"}"); return sendStatus(r, pairDo(b, out, true), out); }
static esp_err_t hSecure(httpd_req_t *r) { std::string b, out; if (!readBody(r, b, 2200)) return sendStatus(r, 400, "{\"err\":\"bad request\"}"); int st = secDo(b, out); return sendStatus(r, st, out, st == 200); }
// GET /hub: public, so a phone can tell a new hub from one that has an owner. Nothing more.
static esp_err_t hInfo(httpd_req_t *r) { return sendStatus(r, 200, "{\"hub\":\"tilt\",\"id\":\"" + hubId() + "\",\"owned\":" + (hubOwned() ? "1" : "0") + "}"); }
static void httpBegin() {
  httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
  hc.uri_match_fn = httpd_uri_match_wildcard;
  hc.stack_size = 6144;                         // uses about 2 KB (/api/mem)
  hc.lru_purge_enable = true;
  hc.max_open_sockets = 5;
  hc.max_uri_handlers = 12;
  hc.recv_wait_timeout = 30;                     // a firmware file can be slow to arrive
  httpd_handle_t srv = nullptr;
  if (httpd_start(&srv, &hc) != ESP_OK) { ESP_LOGE(TAG, "web server did not start"); return; }
  httpd_uri_t u[] = {{"/c/*", HTTP_GET, hRelay, nullptr}, {"/c/*", HTTP_POST, hRelay, nullptr}, {"/hub", HTTP_GET, hInfo, nullptr},
                     {"/hub/x/hello", HTTP_GET, hHello, nullptr}, {"/hub/x/pair", HTTP_POST, hPair, nullptr}, {"/hub/x/ask", HTTP_POST, hAsk, nullptr},
                     {"/hub/x", HTTP_POST, hSecure, nullptr}, {"/hub/api/update", HTTP_POST, hHubUpdate, nullptr}};
  for (auto &x : u) httpd_register_uri_handler(srv, &x);
}
