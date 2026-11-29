// Stand-in for FreeRTOS's task.h on the host board (host_board.h): a delay moves the board's clock. What another task
// does meanwhile (host::duringDelay) runs inside it, before the clock moves. Tests only.
#pragma once
#include "FreeRTOS.h"
inline void vTaskDelay(TickType_t ticks) {
  if (host::board().delayHook) {
    std::function<void()> fn = host::board().delayHook;
    host::board().delayHook = nullptr;                 // once: fn may set the next one
    fn();
  }
  host::advanceMs((int64_t)ticks * portTICK_PERIOD_MS);
}
// Tasks: xTaskCreate does not run the task; the board lists the tasks made (host::tasks(): name, stack, priority), and
// xTaskNotifyGive counts the notifies each one got.
typedef void (*TaskFunction_t)(void *);
typedef host::Task *TaskHandle_t;
inline BaseType_t xTaskCreate(TaskFunction_t, const char *name, uint32_t stack, void *, UBaseType_t prio, TaskHandle_t *h) {
  host::board().tasks.push_back(host::Task{name, stack, prio, 0});
  if (h) *h = &host::board().tasks.back();
  return pdPASS;
}
inline void xTaskNotifyGive(TaskHandle_t t) { if (t) t->notified++; else host::fault("xTaskNotifyGive on no task"); }
// A task ends itself (vTaskDelete(nullptr)): counted (host::tasksEnded). On the host the call returns; the task's
// function then returns too.
inline void vTaskDelete(TaskHandle_t) { host::board().tasksEnded++; }
// What each task made has used: its name, and its stack's low point (on the host board: half of its stack is left).
typedef struct { const char *pcTaskName; uint32_t usStackHighWaterMark; } TaskStatus_t;
inline UBaseType_t uxTaskGetNumberOfTasks() { return (UBaseType_t)host::board().tasks.size(); }
inline UBaseType_t uxTaskGetSystemState(TaskStatus_t *out, UBaseType_t n, uint32_t *) {
  UBaseType_t k = 0;
  for (const host::Task &t : host::board().tasks) if (k < n) out[k++] = TaskStatus_t{t.name.c_str(), t.stack / 2};
  return k;
}
