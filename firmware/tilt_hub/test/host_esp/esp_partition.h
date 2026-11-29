// Stand-in for ESP-IDF's esp_partition.h on the host board: the hub's spare firmware slot, in memory (hub_board.h
// spare). Erases go by whole 4 KB sectors; a write needs erased bytes under it, as flash does; past the slot's end is
// a fault. Tests only.
#pragma once
#include <cstdint>
#include <cstring>
#include "esp_err.h"
#include "hub_board.h"
typedef struct { uint32_t address; uint32_t size; uint32_t erase_size; char label[17]; } esp_partition_t;
namespace hubhost {
inline bool spareRange(const esp_partition_t *p, size_t off, size_t n, const char *what) {
  if (!p || off + n > p->size || off + n < off) { host::fault("%s past the end of the spare slot (%u + %u)", what, (unsigned)off, (unsigned)n); return false; }
  std::vector<uint8_t> &b = spare().bytes;
  if (b.size() < p->size) b.resize(p->size, 0xFF);
  return true;
}
}  // namespace hubhost
inline esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *buf, size_t n) {
  if (!hubhost::spareRange(p, off, n, "a read")) return ESP_ERR_INVALID_ARG;
  memcpy(buf, hubhost::spare().bytes.data() + off, n);
  return ESP_OK;
}
inline esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *buf, size_t n) {
  if (!hubhost::spareRange(p, off, n, "a write")) return ESP_ERR_INVALID_ARG;
  uint8_t *b = hubhost::spare().bytes.data() + off;
  for (size_t i = 0; i < n; i++) if (b[i] != 0xFF) { host::fault("a write over bytes not erased in the spare slot (at %u)", (unsigned)(off + i)); break; }
  memcpy(b, buf, n);
  hubhost::spare().writes++;
  return ESP_OK;
}
inline esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n) {
  if (off % 4096 || n % 4096) { host::fault("an erase not on whole sectors (%u + %u)", (unsigned)off, (unsigned)n); return ESP_ERR_INVALID_ARG; }
  if (!hubhost::spareRange(p, off, n, "an erase")) return ESP_ERR_INVALID_ARG;
  memset(hubhost::spare().bytes.data() + off, 0xFF, n);
  hubhost::spare().erases++;
  return ESP_OK;
}
