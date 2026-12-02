// The Tilt Hub's slow housekeeping: settings backups of each controller, the care round (careFirst once, then
// carePass every few seconds: hub.cpp careTask runs them), and new controllers nearby on Bluetooth. Part of hub.cpp.
// OpenThread and the Bluetooth scan are behind two small seams (ThreadChip, BleChip): the chip's calls are in
// hub_chip_thread.h and hub_chip_ble.h, the tests' fakes in test/hub_board_test.cpp. Every decision is here.
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_err.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>
#include <nvs.h>
#include <cJSON.h>
#include "trial.h"                               // keep new firmware or go back: the same rule as the controller's
#include "tilt_crypto.h"                         // unhex
#include "hub_store.h"                           // ctrls, nv, hubTrial, ms, HUB_PORT, MAX_CTRL
#include "hub_pair.h"                            // peopleJobs
#include "hub_alerts.h"                          // alertsCare
#include "hub_matter.h"                          // matterUp, homeWindowCare, homeShow
#include "hub_ctrl.h"                            // ctrlCommand, askToJoin, sock
static std::string hubIp();                      // hub_api.h
static void announce(int c);                     // hub_api.h
static void unannounce(int c);                   // hub_api.h

// ---- the chip's side of Thread: calls only, no decisions (hub_chip_thread.h)
struct ThreadChild { uint16_t rloc16; uint8_t ext[8]; uint32_t age, timeout; bool rxOn, restoring; int8_t avgRssi; uint8_t lqiIn; };
struct ThreadLook {
  int role = 0;                                  // otDeviceRole: 0 disabled, 1 detached, 2 child, 3 router, 4 leader
  uint8_t channel = 0;
  std::vector<ThreadChild> kids;                 // the devices attached to the hub (its children)
  uint32_t scope = 0;                            // the Thread interface's index: the scope of a link-local address
};
struct ThreadChip {
  virtual ThreadLook look() = 0;                 // any task: it takes the OpenThread lock itself
  virtual bool dataset(std::vector<uint8_t> &tlvs) = 0;   // the network's active dataset (its key: never logged); false if none
  virtual ~ThreadChip() {}
};
static ThreadChip &threadChip();
// ---- the chip's side of the Bluetooth scan: calls only, no decisions (hub_chip_ble.h). What a scan hears goes to
// bleHeard, on the Bluetooth task.
struct BleChip {
  // A scan of durMs: 0 when it started, or when there is nothing to do (Bluetooth not up yet, a scan going on);
  // else Bluetooth's error.
  virtual int scan(uint32_t durMs) = 0;
  virtual ~BleChip() {}
};
static BleChip &bleChip();
static void bleScan();

// ---- settings backups: one per controller id (also after it is gone: that is when it is needed). In flash:
// "bm<n>" = BackupMeta, "bk<n>" = the controller's backup blob (blinds_matter/main/hub_link.h backupBlob).
struct BackupMeta { char id[13]; char name[33]; uint32_t cv, when; };
const int MAX_BACKUPS = 8;
static int backupSlot(const char *id, bool make) {
  int freeSlot = -1;
  for (int i = 0; i < MAX_BACKUPS; i++) {
    char key[16]; snprintf(key, sizeof key, "bm%d", i);
    BackupMeta m; size_t n = sizeof m;
    if (nvs_get_blob(nv, key, &m, &n) == ESP_OK && n == sizeof m) { if (!strcmp(m.id, id)) return i; }
    else if (freeSlot < 0) freeSlot = i;
  }
  return make ? (freeSlot >= 0 ? freeSlot : 0) : -1;
}
static uint32_t backupCv(const char *id) {
  int i = backupSlot(id, false);
  if (i < 0) return 0;
  char key[16]; snprintf(key, sizeof key, "bm%d", i);
  BackupMeta m; size_t n = sizeof m;
  return nvs_get_blob(nv, key, &m, &n) == ESP_OK ? m.cv : 0;
}
// With the hub's own key (a Guest may read the backup). Kept under the id and name read before the ask: the answer is
// that controller's (its address, its key), even if its place changed hands meanwhile (hub_store.h Held).
static void takeBackup(int c) {
  char name[33];
  xSemaphoreTake(stateMx, portMAX_DELAY);
  Held h = heldAt(c);
  strlcpy(name, ctrls[c].name, sizeof name);
  xSemaphoreGive(stateMx);
  std::string r = ctrlCommand(h, "/api/backup");   // "" for no place (h.c -1)
  cJSON *j = r.empty() ? nullptr : cJSON_Parse(r.c_str());
  const char *d = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "d")) : nullptr;
  cJSON *cvj = j ? cJSON_GetObjectItem(j, "cv") : nullptr;
  if (d && cJSON_IsNumber(cvj) && strlen(d) % 2 == 0 && strlen(d) / 2 <= 2048) {
    std::string blob(strlen(d) / 2, 0);
    if (unhex(d, (uint8_t *)&blob[0], blob.size())) {
      int i = backupSlot(h.id, true);
      BackupMeta m = {};
      strlcpy(m.id, h.id, sizeof m.id); strlcpy(m.name, name, sizeof m.name);
      m.cv = (uint32_t)cvj->valuedouble; m.when = time(nullptr) > 1700000000 ? (uint32_t)time(nullptr) : 0;   // 0: the clock was not set yet
      char key[16];
      snprintf(key, sizeof key, "bk%d", i); nvs_set_blob(nv, key, blob.data(), blob.size());
      snprintf(key, sizeof key, "bm%d", i); nvs_set_blob(nv, key, &m, sizeof m);
      nvs_commit(nv);
      ESP_LOGI(TAG, "%s: settings backed up (%u bytes)", m.id, (unsigned)blob.size());
    }
  }
  if (j) cJSON_Delete(j);
}

// What the care round keeps from one pass to the next: the new firmware's trial, when Bluetooth last looked, and what
// the Thread log line last said.
struct CareSeen { Trial trial; uint32_t lastScan = 0; int lastKids = -1, lastRole = -1; };
static CareSeen careSeen;
// A device is attached that the hub has not heard from lately: say hello to it, at its own link-local address
// (fe80:: + its Thread address with the local bit flipped). Thread keeps the message until the device checks in
// (a multicast would be missed by a sleeping one). A controller answers with its id and learns where the hub is.
static void helloTo(const uint8_t ext[8], uint32_t scope) {
  sockaddr_in6 d = {};
  d.sin6_family = AF_INET6;
  d.sin6_port = htons(HUB_PORT);
  uint8_t *a = (uint8_t *)&d.sin6_addr;
  a[0] = 0xfe; a[1] = 0x80;
  memcpy(a + 8, ext, 8);
  a[8] ^= 0x02;
  d.sin6_scope_id = scope;
  const char h[] = {'H', 0, 0};
  if (sendto(sock, h, 3, 0, (sockaddr *)&d, sizeof d) != 3) ESP_LOGW(TAG, "hello not sent (errno %d)", errno);
}
// The care task's start: 20 s after the hub starts, with no Wi-Fi yet, it shows what the hub can see (USB log).
static void careFirst() {
  vTaskDelay(pdMS_TO_TICKS(20000));
  if (hubIp() != "0.0.0.0") return;
  esp_wifi_disconnect();
  wifi_scan_config_t sc = {};
  sc.show_hidden = true;
  if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
    uint16_t n = 20;
    static wifi_ap_record_t aps[20];
    esp_wifi_scan_get_ap_records(&n, aps);
    ESP_LOGW(TAG, "no Wi-Fi: %d networks in range", n);
    for (int i = 0; i < n; i++) ESP_LOGW(TAG, "  '%s' channel %d %d dBm", (const char *)aps[i].ssid, aps[i].primary, aps[i].rssi);
  } else ESP_LOGW(TAG, "no Wi-Fi, and the scan did not start");
  esp_wifi_connect();
}
// One care round: look after the hub's own new firmware, look for new controllers on Bluetooth, say hello on Thread,
// ask to join any controller the hub has no key for, mark quiet ones not responding, back up changed settings. The
// wait before the next round.
static uint32_t carePass() {
  // New hub firmware: kept once Wi-Fi and Apple Home are up for a minute; back to the one before when they are not
  // up 5 minutes after the start (trial.h). Going back refused (no valid firmware in the other slot): it asks once,
  // logs it once and stays on this firmware, still on trial, still kept the normal way if both come up later.
  if (hubTrial) {
    TrialVerdict v = careSeen.trial.tick(ms(), hubIp() != "0.0.0.0" && matterUp, true);
    if (v == TRIAL_KEEP) { esp_ota_mark_app_valid_cancel_rollback(); hubTrial = false; ESP_LOGI(TAG, "new hub firmware %s kept", esp_app_get_description()->version); }
    else if (v == TRIAL_ROLLBACK) {
      ESP_LOGE(TAG, "new hub firmware did not get Wi-Fi and Apple Home up: going back");
      vTaskDelay(pdMS_TO_TICKS(200));
      esp_err_t e = esp_ota_mark_app_invalid_rollback_and_reboot();   // returns only when refused
      careSeen.trial.rollbackRefused();
      ESP_LOGE(TAG, "cannot go back (%s): staying on this firmware", esp_err_to_name(e));
    }
  }
  if (ms() - careSeen.lastScan > 30000) { careSeen.lastScan = ms(); bleScan(); }
  homeWindowCare();                              // the automatic Commissioning window (hub_matter.h)
  {                                              // who is on the Thread network (USB log)
    ThreadLook t = threadChip().look();
    int kids = (int)t.kids.size();
    for (const ThreadChild &ci : t.kids)
      ESP_LOGI(TAG, "  child %04x ext %02x%02x%02x%02x age %lu s timeout %lu s rx-on %d state %d", ci.rloc16, ci.ext[0], ci.ext[1], ci.ext[2],
               ci.ext[3], (unsigned long)ci.age, (unsigned long)ci.timeout, ci.rxOn, ci.restoring);
    bool quiet = true;
    for (int c = 0; c < MAX_CTRL; c++) if (ctrls[c].used && ctrls[c].addrOk && ms() - ctrls[c].seen < 60000) quiet = false;
    for (int i = 0; quiet && i < kids && i < 8; i++) helloTo(t.kids[i].ext, t.scope);
    if (kids != careSeen.lastKids || t.role != careSeen.lastRole) {
      ESP_LOGI(TAG, "Thread: role %d, channel %d, %d child%s", t.role, t.channel, kids, kids == 1 ? "" : "ren");
      careSeen.lastKids = kids; careSeen.lastRole = t.role;
    }
  }
  for (int c = 0; c < MAX_CTRL; c++) {
    if (!ctrls[c].used || !ctrls[c].addrOk) continue;
    if (!ctrls[c].announced && ctrls[c].seen && ms() - ctrls[c].seen < 1200000) announce(c);
    if (ctrls[c].announced && ms() - ctrls[c].seen > 1500000) {   // quiet for 25 minutes (on Wi-Fi again?): stop pointing the app here
      unannounce(c);
      ESP_LOGI(TAG, "%s quiet: no longer announced", ctrls[c].s.id);
    }
    if (ctrls[c].s.keyState == KEY_IN && ctrls[c].cv && ctrls[c].cv != backupCv(ctrls[c].s.id)) takeBackup(c);
    if (ctrls[c].s.keyState == KEY_IN && ms() - ctrls[c].seen < 30000) peopleJobs(c);   // it checked in: a removal or role change waiting for it
    if (ctrls[c].s.keyState == KEY_NONE) askToJoin(c);
    else if (ctrls[c].s.keyState == KEY_ASKED) ctrlCommand(c, "/api/s");   // let in yet? (also tells us at once)
    homeShow(c);
  }
  alertsCare();
  return ms() < 90000 ? 5000 : 15000;            // quicker just after a start: find the controllers again
}

// ---- new controllers nearby: a controller nobody owns yet says "Tilt new" in its Bluetooth scan response (first
// 15 minutes after it is powered on). The app shows them as "New controller found".
struct NewOne { uint8_t addr[6]; int rssi; uint32_t seen; };
static NewOne newOnes[6];
static SemaphoreHandle_t newMx;
// A device the scan heard (hub_chip_ble.h): its address, signal and the name in its scan response (nullptr: none).
static void bleHeard(const uint8_t addr[6], int rssi, const uint8_t *name, int nameLen) {
  if (!name || nameLen != 8 || memcmp(name, "Tilt new", 8)) return;
  xSemaphoreTake(newMx, portMAX_DELAY);
  int slot = -1, oldest = 0;
  for (int i = 0; i < 6; i++) {
    if (newOnes[i].seen && !memcmp(newOnes[i].addr, addr, 6)) { slot = i; break; }
    if (newOnes[i].seen < newOnes[oldest].seen) oldest = i;
  }
  if (slot < 0) {
    slot = oldest;
    memcpy(newOnes[slot].addr, addr, 6);
    ESP_LOGI(TAG, "new controller nearby (Bluetooth %02x:%02x:%02x:%02x:%02x:%02x, %d dBm)", addr[5], addr[4], addr[3], addr[2], addr[1], addr[0], rssi);
  }
  newOnes[slot].rssi = rssi;
  newOnes[slot].seen = ms() ? ms() : 1;
  xSemaphoreGive(newMx);
}
static void bleScan() {                          // 4 s (hub_chip_ble.h: listening 10 % of the time, Wi-Fi and Thread keep the radio)
  int e = bleChip().scan(4000);
  if (e) ESP_LOGW(TAG, "Bluetooth scan did not start (%d)", e);
}
static bool newNearby(uint32_t withinMs = 300000) {
  bool any = false;
  xSemaphoreTake(newMx, portMAX_DELAY);
  for (auto &n : newOnes) any = any || (n.seen && ms() - n.seen < withinMs);
  xSemaphoreGive(newMx);
  return any;
}
