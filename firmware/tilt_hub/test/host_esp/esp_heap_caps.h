// Stand-in for ESP-IDF's esp_heap_caps.h on the host board: the largest free block a test sets, and the start and
// stop of the low-point watch, counted (hub_board.h). The free memory itself is the shared board's (esp_system.h).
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
