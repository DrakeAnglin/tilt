// Stand-in for ESP-IDF's esp_pm.h on the host board (host_board.h): a stay-awake lock knows if it is held
// (host::pmLockHeld) and counts its acquires and releases; a release with no acquire is a fault. Tests only.
#pragma once
#include "esp_err.h"
#include "host_board.h"
typedef host::PmLock *esp_pm_lock_handle_t;
typedef enum { ESP_PM_CPU_FREQ_MAX, ESP_PM_APB_FREQ_MAX, ESP_PM_NO_LIGHT_SLEEP } esp_pm_lock_type_t;
inline esp_err_t esp_pm_lock_create(esp_pm_lock_type_t, int, const char *, esp_pm_lock_handle_t *out) {
  host::board().pmLocks.emplace_back();
  *out = &host::board().pmLocks.back();
  return ESP_OK;
}
inline esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t h) {
  if (!h) { host::fault("esp_pm_lock_acquire with no lock"); return ESP_ERR_INVALID_ARG; }
  h->held++;
  h->acquires++;
  return ESP_OK;
}
inline esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t h) {
  if (!h || h->held <= 0) { host::fault("esp_pm_lock_release with no acquire"); return ESP_ERR_INVALID_STATE; }
  h->held--;
  h->releases++;
  return ESP_OK;
}
