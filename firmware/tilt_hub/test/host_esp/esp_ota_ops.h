// Stand-in for ESP-IDF's esp_ota_ops.h on the host board, for the hub. It comes before the controller's
// (firmware/blinds_matter/test/host_esp) on the include path: here the spare slot holds real bytes (esp_partition.h)
// and the app description has ESP-IDF's layout (esp_app_desc.h). The slots' states are the shared board's
// (host_board.h slots): keep and go-back change the running slot's state; go-back is refused when the other slot
// holds no firmware (it returns why), and one that works does not return (host::Restarted, as esp_restart). Each
// go-back asked for is counted (hub_board.h rollbackAsks). The other slot: its description (none without a firmware)
// and a switch to it, which a test can have refused. A restart of the board keeps the slots. Tests only.
#pragma once
#include "esp_err.h"
#include "esp_app_desc.h"
#include "esp_partition.h"
#include "host_board.h"
#include "hub_board.h"
typedef enum {
  ESP_OTA_IMG_NEW = 0, ESP_OTA_IMG_PENDING_VERIFY = 1, ESP_OTA_IMG_VALID = 2, ESP_OTA_IMG_INVALID = 3,
  ESP_OTA_IMG_ABORTED = 4, ESP_OTA_IMG_UNDEFINED = -1,
} esp_ota_img_states_t;
inline const esp_partition_t *esp_ota_get_running_partition() {
  static esp_partition_t p;
  host::Slots &s = host::slots();
  p.address = s.address;
  p.size = s.size;
  p.erase_size = 4096;
  memcpy(p.label, s.label, sizeof p.label);
  return &p;
}
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *st) {
  if (host::slots().state == host::SLOT_UNREADABLE) return ESP_ERR_NOT_FOUND;
  *st = (esp_ota_img_states_t)host::slots().state;
  return ESP_OK;
}
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() { host::slots().state = host::SLOT_KEPT; return ESP_OK; }
inline esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() {   // returns only when refused
  hubhost::rollbackAsks()++;
  if (!host::slots().otherHasFirmware) return ESP_ERR_OTA_ROLLBACK_FAILED;
  host::slots().state = host::SLOT_GONE_BACK;
  host::restarted();
}
// The spare slot: where the next firmware goes.
inline const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *) {
  static esp_partition_t p = {0x200000, 0x1e0000, 4096, "ota_1"};
  return &p;
}
// The other slot when it holds a firmware that did not work (host::Slots otherFailed), else none.
inline const esp_partition_t *esp_ota_get_last_invalid_partition() {
  return host::slots().otherFailed ? esp_ota_get_next_update_partition(nullptr) : nullptr;
}
inline esp_err_t esp_ota_get_partition_description(const esp_partition_t *, esp_app_desc_t *d) {
  if (!host::slots().otherHasFirmware) return ESP_ERR_NOT_FOUND;
  memcpy(d->version, host::slots().otherVersion, sizeof d->version);
  return ESP_OK;
}
inline esp_err_t esp_ota_set_boot_partition(const esp_partition_t *) {
  if (host::slots().refuseSwitch) return ESP_FAIL;
  host::slots().bootOther = true;
  return ESP_OK;
}
