// The chip's side of the link to the Tilt Hub (hub_link.h HubChip): the UDP socket and its task, OpenThread, the
// Matter calls and the firmware flash. Calls only: an `if` here looks at the chip's own state (a socket call that
// failed, a window already open, the same network already set), never at what a message says. Every decision is in
// hub_link.h, which the tests run on the Mac with a fake of this.
#pragma once
#include <lwip/sockets.h>
#include <esp_ota_ops.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_openthread_netif_glue.h>
#include <esp_netif.h>
#include <esp_delta_ota.h>
#include <mbedtls/sha256.h>
#include <openthread/dataset.h>
#include <openthread/thread.h>
#include <openthread/ip6.h>
#include <openthread/link.h>
#include <app/server/Server.h>
#include <app/icd/server/ICDNotifier.h>
#include <app/server/CommissioningWindowManager.h>
#include "hub_link.h"

static_assert(HUB_ROLE_CHILD == OT_DEVICE_ROLE_CHILD, "hub_link.h's role numbers are OpenThread's");

// A firmware file's bytes: flash, and the hash for the signature. A patch is only what changed since the firmware this
// controller runs (esp_delta_ota): usually a tenth of the size, so it comes over Thread in about a minute.
struct EspOtaSink : HubOtaSink {
  esp_ota_handle_t h = 0;
  const esp_partition_t *to = nullptr;
  mbedtls_sha256_context sha;                    // of the image being written (for a patch: what the patch makes)
  esp_delta_ota_handle_t patch = nullptr;
  // Where the new image's bytes go (the file itself, or what the patch makes): flash, and the hash for the signature.
  static esp_err_t out(const uint8_t *b, size_t n, void *me) {
    EspOtaSink *k = (EspOtaSink *)me;
    if (esp_ota_write(k->h, b, n) != ESP_OK) return ESP_FAIL;
    mbedtls_sha256_update(&k->sha, b, n);
    return ESP_OK;
  }
  static esp_err_t src(uint8_t *b, size_t n, int off, void *) { return esp_partition_read(esp_ota_get_running_partition(), off, b, n); }
  bool open() override {
    to = esp_ota_get_next_update_partition(nullptr);
    if (!to || esp_ota_begin(to, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) return false;
    mbedtls_sha256_init(&sha); mbedtls_sha256_starts(&sha, 0);
    return true;
  }
  bool openPatch() override {
    esp_delta_ota_cfg_t dc = {};
    dc.read_cb_with_user_data = src;
    dc.write_cb_with_user_data = out;
    dc.user_data = this;
    patch = esp_delta_ota_init(&dc);
    return patch != nullptr;
  }
  bool write(const uint8_t *b, size_t n) override { return patch ? esp_delta_ota_feed_patch(patch, b, n) == ESP_OK : out(b, n, this) == ESP_OK; }
  bool finishPatch() override { return esp_delta_ota_finalize(patch) == ESP_OK; }
  void closePatch() override { if (patch) { esp_delta_ota_deinit(patch); patch = nullptr; } }
  void hash(uint8_t o[32]) override { mbedtls_sha256_finish(&sha, o); mbedtls_sha256_free(&sha); }
  bool finalize() override { return esp_ota_end(h) == ESP_OK; }
  bool newVersion(std::string &v) override {
    esp_app_desc_t d;
    if (esp_ota_get_partition_description(to, &d) != ESP_OK) return false;
    v = d.version;
    return true;
  }
  bool setBoot() override { return esp_ota_set_boot_partition(to) == ESP_OK; }
  void abort() override { closePatch(); esp_ota_abort(h); }
  bool runningSha(uint8_t o[32]) override { return esp_partition_get_sha256(esp_ota_get_running_partition(), o) == ESP_OK; }
};

struct EspHubChip : HubChip {
  volatile int sock = -1;
  EspOtaSink sink;
  HubOtaSink &otaSink() override { return sink; }
  void listen() override { xTaskCreate(task, "hub", 8192, this, 5, nullptr); }
  // The hub task: each datagram to hubHeard, and what it gives back to where it came from.
  static void task(void *me) {
    EspHubChip *c = (EspHubChip *)me;
    int s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in6 at = {};
    at.sin6_family = AF_INET6;
    at.sin6_port = htons(HUB_PORT);
    at.sin6_addr = in6addr_any;
    int no = 0;
    setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, &no, sizeof no);   // never hear its own call for the hub
    if (s < 0 || bind(s, (sockaddr *)&at, sizeof at) < 0) { event("hub link did not start (socket %d, errno %d)", s, errno); vTaskDelete(nullptr); return; }
    timeval tmo = {1, 0};                        // wake once a second: an update that stalled is stopped (hubHeard)
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
    c->sock = s;
    event("hub link listening");
    static char buf[2400];
    for (;;) {
      sockaddr_in6 from = {};
      socklen_t fl = sizeof from;
      int n = recvfrom(s, buf, sizeof buf, 0, (sockaddr *)&from, &fl);
      if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) vTaskDelay(pdMS_TO_TICKS(100));   // never spin on an error
      std::vector<std::string> reps = hubHeard(buf, n < 0 ? 0 : n, from);
      for (size_t i = 0; i < reps.size(); i++) {
        sendto(s, reps[i].data(), reps[i].size(), 0, (sockaddr *)&from, fl);
        if (i + 1 < reps.size()) vTaskDelay(pdMS_TO_TICKS(15));   // let the radio send it before queuing the next
      }
    }
  }
  int send(const sockaddr_in6 &to, const std::string &dg) override {
    if (sock < 0) { errno = EBADF; return -1; }  // the socket did not open (yet)
    return sendto(sock, dg.data(), dg.size(), 0, (const sockaddr *)&to, sizeof to);
  }
  sockaddr_in6 everyone() override {
    sockaddr_in6 d = {};
    d.sin6_family = AF_INET6;
    d.sin6_port = htons(HUB_PORT);
    uint8_t *a = (uint8_t *)&d.sin6_addr;
    a[0] = 0xff; a[1] = 0x02; a[15] = 0x01;
    d.sin6_scope_id = esp_netif_get_netif_impl_index(esp_openthread_get_netif());   // link-local: out of the Thread side
    return d;
  }
  HubThread thread() override {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *ot = esp_openthread_get_instance();
    int8_t rssi = 0;
    otThreadGetParentAverageRssi(ot, &rssi);
    HubThread t = {(int)otThreadGetDeviceRole(ot), (int)otLinkGetChannel(ot), rssi, otThreadGetRloc16(ot)};
    esp_openthread_lock_release();
    return t;
  }
  // OpenThread keeps it; Matter then sees a configured Thread network and runs it.
  void join(const uint8_t *tlv, size_t n) override {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *ot = esp_openthread_get_instance();
    otOperationalDatasetTlvs cur, ds;
    bool same = otDatasetGetActiveTlvs(ot, &cur) == OT_ERROR_NONE && cur.mLength == n && !memcmp(cur.mTlvs, tlv, n);
    if (!same) {
      memcpy(ds.mTlvs, tlv, n);
      ds.mLength = n;
      otThreadSetEnabled(ot, false);
      otDatasetSetActiveTlvs(ot, &ds);
    }
    if (!otIp6IsEnabled(ot)) otIp6SetEnabled(ot, true);
    otThreadSetEnabled(ot, true);
    esp_openthread_lock_release();
  }
  // The search (hub_search.h): Thread alone off leaves the receiver on (OpenThread's Mle::SetStateDetached), so the
  // interface goes down too, the same pair Matter's own SetThreadEnabled(false) makes.
  void threadOn(bool on) override {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *ot = esp_openthread_get_instance();
    if (on) { otIp6SetEnabled(ot, true); otThreadSetEnabled(ot, true); }
    else { otThreadSetEnabled(ot, false); otIp6SetEnabled(ot, false); }
    esp_openthread_lock_release();
  }
  void checkInFast() override {
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { chip::app::ICDNotifier::GetInstance().NotifyNetworkActivityNotification(); }, 0);
  }
  void listenAlways(bool on) override {
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *ot = esp_openthread_get_instance();
    otLinkModeConfig m = otThreadGetLinkMode(ot);
    if (m.mRxOnWhenIdle != on) { m.mRxOnWhenIdle = on; otThreadSetLinkMode(ot, m); }
    esp_openthread_lock_release();
  }
  void leaveHomes() override {
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
      auto &ft = chip::Server::GetInstance().GetFabricTable();
      chip::FabricIndex idx[8];
      int n = 0;
      for (auto &f : ft) if (n < 8) idx[n++] = f.GetFabricIndex();
      for (int i = 0; i < n; i++) ft.Delete(idx[i]);
    }, 0);
  }
  void openCommissioning() override {
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
      auto &mgr = chip::Server::GetInstance().GetCommissioningWindowManager();
      chip::DeviceLayer::ConnectivityMgr().SetBLEAdvertisingEnabled(true);
      if (!mgr.IsCommissioningWindowOpen()) mgr.OpenBasicCommissioningWindow(chip::System::Clock::Seconds16(900), chip::CommissioningWindowAdvertisement::kAllSupported);
    }, 0);
  }
  void closeCommissioning() override {
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
      auto &mgr = chip::Server::GetInstance().GetCommissioningWindowManager();
      if (mgr.IsCommissioningWindowOpen()) { mgr.CloseCommissioningWindow(); event("Matter pairing closed (the Tilt Hub is this controller's home)"); }
      chip::DeviceLayer::ConnectivityMgr().SetBLEAdvertisingEnabled(false);
    }, 0);
  }
  void eraseAndRestart() override {
    xTaskCreate([](void *) {
      vTaskDelay(pdMS_TO_TICKS(1500));           // the answer goes out first
      factoryWipe();
    }, "factory", 4096, nullptr, 3, nullptr);
  }
};
HubChip &hubChip() { static EspHubChip c; return c; }
