// Stand-in for FreeRTOS's queue.h on the host board (host_board.h): a queue of fixed-size items, one task only. A send
// to a full queue returns at once, whatever the wait. A receive from an empty one with a wait first runs duringWait's
// fn when one is set (what the other tasks do meanwhile: it may send), and if still empty the wait goes by on the
// board's clock; with no fn set, or no wait, it returns at once. A test fills it and reads it with the same calls the
// firmware uses. Tests only.
#pragma once
#include <deque>
#include <vector>
#include "FreeRTOS.h"
struct HostQueue { size_t len, size; std::deque<std::vector<uint8_t>> items; };
typedef HostQueue *QueueHandle_t;
inline QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size) { return new HostQueue{len, size, {}}; }
inline BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t) {
  if (!q) { host::fault("xQueueSend on no queue"); return pdFALSE; }
  if (q->items.size() >= q->len) return pdFALSE;
  q->items.emplace_back((const uint8_t *)item, (const uint8_t *)item + q->size);
  return pdTRUE;
}
inline BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait) {
  if (!q) { host::fault("xQueueReceive on no queue"); return pdFALSE; }
  if (q->items.empty() && wait && host::board().waitHook) {   // what the other tasks do while this one waits (duringWait)
    std::function<void()> fn = host::board().waitHook;
    fn();
    if (q->items.empty() && wait != portMAX_DELAY) host::advanceMs((int64_t)wait * portTICK_PERIOD_MS);   // still nothing: the wait goes by
  }
  if (q->items.empty()) return pdFALSE;
  memcpy(item, q->items.front().data(), q->size);
  q->items.pop_front();
  return pdTRUE;
}
inline BaseType_t xQueueReset(QueueHandle_t q) { if (q) q->items.clear(); return pdPASS; }
inline UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { return q ? (UBaseType_t)q->items.size() : 0; }
