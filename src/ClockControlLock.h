#ifndef CLOCK_CONTROL_LOCK_H
#define CLOCK_CONTROL_LOCK_H

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

class ClockControlLock {
public:
  explicit ClockControlLock(SemaphoreHandle_t mutex) : mutex(mutex) {
    configASSERT(mutex);
    xSemaphoreTakeRecursive(mutex, portMAX_DELAY);
  }
  ~ClockControlLock() { xSemaphoreGiveRecursive(mutex); }
  ClockControlLock(const ClockControlLock &) = delete;
  ClockControlLock &operator=(const ClockControlLock &) = delete;
private:
  SemaphoreHandle_t mutex;
};

#endif