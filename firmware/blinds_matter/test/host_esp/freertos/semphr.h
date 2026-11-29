// Stand-in for FreeRTOS's semphr.h on the host board (host_board.h): a mutex that knows if it is held (host::held), and
// a binary semaphore (given or not).
// One task only: a second take (which would wait for ever) and a give with no take are faults. What another task did
// while this one waited for the lock (host::duringTake) runs inside the take, before the mutex is taken. Tests only.
#pragma once
#include "FreeRTOS.h"
typedef void *SemaphoreHandle_t;
inline SemaphoreHandle_t xSemaphoreCreateMutex() {
  host::board().mutexes.emplace_back();
  return &host::board().mutexes.back();
}
// A binary semaphore: not given at first (host::binaryTake: a take that would wait).
inline SemaphoreHandle_t xSemaphoreCreateBinary() {
  host::board().binaries.emplace_back();
  return &host::board().binaries.back();
}
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) {
  if (!m) { host::fault("xSemaphoreTake on no mutex"); return pdFALSE; }
  if (host::Binary *b = host::binaryOf(m)) return host::binaryTake(*b, wait == portMAX_DELAY ? 0 : wait * portTICK_PERIOD_MS, wait == portMAX_DELAY) ? pdTRUE : pdFALSE;
  host::beforeTake(m);
  host::Mutex *x = (host::Mutex *)m;
  if (x->held) { host::fault("xSemaphoreTake on a mutex already held: the task would wait for ever"); return pdFALSE; }
  x->held = true;
  return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
  if (!m) { host::fault("xSemaphoreGive on no mutex"); return pdFALSE; }
  if (host::Binary *b = host::binaryOf(m)) { if (b->given) return pdFALSE; b->given = true; return pdTRUE; }
  host::Mutex *x = (host::Mutex *)m;
  if (!x->held) { host::fault("xSemaphoreGive on a mutex not taken"); return pdFALSE; }
  x->held = false;
  return pdTRUE;
}
