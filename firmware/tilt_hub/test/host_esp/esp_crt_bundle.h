// Stand-in for ESP-IDF's esp_crt_bundle.h on the host board: the one name main/cloud.h passes on to esp_tls.h (the
// fake iCloud checks it was given). Tests only.
#pragma once
#include "esp_err.h"
inline esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }
