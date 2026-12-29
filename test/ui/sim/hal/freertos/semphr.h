#pragma once
#include <chrono>
#include <cstdio>
#include <execinfo.h>
#include <atomic>
#include <cstdint>
#include <utility>

#include "FreeRTOS.h"
#include "task.h"

// FreeRTOS hands out mutexes and binary semaphores through the same
// SemaphoreHandle_t. They are different objects with different rules, so the
// handle carries a tag and the shared entry points below dispatch on it.
enum class SimSemaphoreKind { Mutex, Binary };

struct SimSemaphoreBase {
  const SimSemaphoreKind kind;
  explicit SimSemaphoreBase(SimSemaphoreKind k) : kind(k) {}
};

// A recursive mutex. SimClock guards both kinds.
struct SimMutex : SimSemaphoreBase {
  SimMutex() : SimSemaphoreBase(SimSemaphoreKind::Mutex) {}
  std::atomic<TaskHandle_t> holder{nullptr};
  uint16_t holdCount = 0;
};

// A real binary semaphore: one token, created empty. A take with no token
// waits, and reports failure when ticksToWait runs out. A give may come from
// any thread, including one that never took it.
struct SimBinarySemaphore : SimSemaphoreBase {
  SimBinarySemaphore() : SimSemaphoreBase(SimSemaphoreKind::Binary) {}
  bool available = false;
};

typedef SimSemaphoreBase *SemaphoreHandle_t;
// The static API currently used by firmware is xSemaphoreCreateMutexStatic.
using StaticSemaphore_t = SimMutex;

namespace sim_semaphore_detail {

// Single non-virtual base, so a tag-checked downcast is exact. Nothing frees a
// handle in this shim (there is no vSemaphoreDelete), so no base-pointer delete
// happens and the base needs no virtual destructor.
inline SimMutex *asMutex(SemaphoreHandle_t sem) {
  return static_cast<SimMutex *>(sem);
}
inline SimBinarySemaphore *asBinary(SemaphoreHandle_t sem) {
  return static_cast<SimBinarySemaphore *>(sem);
}

} // namespace sim_semaphore_detail

inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new SimMutex(); }

inline SemaphoreHandle_t
xSemaphoreCreateMutexStatic(StaticSemaphore_t *storage) {
  return storage;
}

inline SemaphoreHandle_t xSemaphoreCreateBinary() {
  return new SimBinarySemaphore();
}

// Returns pdTRUE (true) on success, pdFALSE (false) when ticksToWait expired.
// Only the binary semaphore can fail: a mutex take waits as long as it must,
// which is what every caller of the recursive mutex already assumes.
inline bool xSemaphoreTake(SemaphoreHandle_t sem, uint32_t ticksToWait) {
  if (!sem)
    return true;
  SimClock &clock = SimClock::get();
  if (sem->kind == SimSemaphoreKind::Binary) {
    auto *bin = sim_semaphore_detail::asBinary(sem);
    return clock.wait([bin] { return std::exchange(bin->available, false); },
                      ticksToWait == portMAX_DELAY ? SimClock::FOREVER : int64_t{ticksToWait} * portTICK_PERIOD_MS * 1000);
  }
  auto *mtx = sim_semaphore_detail::asMutex(sem);
  const TaskHandle_t task = xTaskGetCurrentTaskHandle();
  clock.wait(
      [mtx, task] {
        if (mtx->holdCount > 0 && mtx->holder != task) return false;
        mtx->holder = task;
        mtx->holdCount++;
        return true;
      },
      SimClock::FOREVER);
  if (mtx->holdCount > 1) {
    void *bt[24];
    fprintf(stderr, "NESTED LOCK\n");
    backtrace_symbols_fd(bt, backtrace(bt, 24), 2);
  }
  return true;
}

inline bool xSemaphoreGive(SemaphoreHandle_t sem) {
  if (!sem)
    return true;
  return SimClock::get().change([sem] {
    if (sem->kind == SimSemaphoreKind::Binary) {
      // FreeRTOS reports pdFALSE for a give that overflows a full semaphore.
      return !std::exchange(sim_semaphore_detail::asBinary(sem)->available, true);
    }
    auto *mtx = sim_semaphore_detail::asMutex(sem);
    if (mtx->holdCount > 0 && --mtx->holdCount == 0)
      mtx->holder = nullptr;
    return true;
  });
}

inline TaskHandle_t xSemaphoreGetMutexHolder(SemaphoreHandle_t sem) {
  if (!sem || sem->kind != SimSemaphoreKind::Mutex)
    return nullptr;
  return sim_semaphore_detail::asMutex(sem)->holder;
}

// xQueuePeek on a mutex: returns pdTRUE if the mutex is available (not taken).
// On a binary semaphore, "available" means a token is waiting to be taken.
inline int xQueuePeek(SemaphoreHandle_t sem, void *, uint32_t) {
  if (!sem)
    return pdTRUE;
  return SimClock::get().change([sem] {
    if (sem->kind == SimSemaphoreKind::Binary)
      return sim_semaphore_detail::asBinary(sem)->available ? pdTRUE : pdFALSE;
    const auto *mtx = sim_semaphore_detail::asMutex(sem);
    return mtx->holdCount == 0 || mtx->holder == xTaskGetCurrentTaskHandle() ? pdTRUE : pdFALSE;
  });
}
