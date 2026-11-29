// Stand-in for ESP-IDF's esp_app_desc.h on the host board: the running firmware's description, with ESP-IDF's layout
// (hub_update.h checks the places hub_file.h reads), its version as a test sets it (hub_board.h appVersion). Tests only.
#pragma once
#include <cstdint>
#include <cstring>
#include "hub_board.h"
#define ESP_APP_DESC_MAGIC_WORD 0xABCD5432
typedef struct {
  uint32_t magic_word;
  uint32_t secure_version;
  uint32_t reserv1[2];
  char version[32];
  char project_name[32];
  char time[16];
  char date[16];
  char idf_ver[32];
  uint8_t app_elf_sha256[32];
  uint32_t reserv2[20];
} esp_app_desc_t;
inline const esp_app_desc_t *esp_app_get_description() {
  static esp_app_desc_t d;
  d.magic_word = ESP_APP_DESC_MAGIC_WORD;
  strlcpy(d.version, hubhost::appVersion().c_str(), sizeof d.version);
  strlcpy(d.project_name, "tilt_hub", sizeof d.project_name);
  return &d;
}
