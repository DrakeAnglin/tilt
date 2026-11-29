// Stand-in for ESP-IDF's esp_heap_caps.h on the host board: the largest free block a test sets, and the start and
// stop of the low-point watch, counted (hub_board.h), and the memory's figures for /api/mem (heap). The free memory
// itself is the shared board's (esp_system.h).
// Tests only.
#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
#include "hub_board.h"
#define MALLOC_CAP_8BIT (1 << 2)
inline size_t heap_caps_get_largest_free_block(uint32_t) { return hubhost::hubBoard().largestBlock; }
inline esp_err_t heap_caps_monitor_local_minimum_free_size_start() { hubhost::hubBoard().watchStarts++; return ESP_OK; }
inline esp_err_t heap_caps_monitor_local_minimum_free_size_stop() { hubhost::hubBoard().watchStops++; return ESP_OK; }
#define MALLOC_CAP_INTERNAL (1 << 11)
typedef struct { size_t total_free_bytes, total_allocated_bytes, largest_free_block, minimum_free_bytes, allocated_blocks, free_blocks, total_blocks; } multi_heap_info_t;
// The memory's figures as a test sets them (hub_board.h heap).
inline void heap_caps_get_info(multi_heap_info_t *h, uint32_t) {
  const hubhost::HeapInfo &m = hubhost::hubBoard().heap;
  *h = multi_heap_info_t{m.free, m.used, m.largest, m.low, m.blocks, 0, m.blocks};
}
