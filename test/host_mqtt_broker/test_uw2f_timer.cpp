#include "UW2FTimer.h"
#include <assert.h>
#include <stdio.h>

static unsigned long currentTime = 0;

unsigned long millis() { return currentTime; }

int main() {
  UW2FTimer timer;
  timer.RestorePreviousState();
  assert(timer.GetIntermediateTime() == 0);
  assert(!timer.IsRunning());

  timer.Start();
  currentTime = 12500;
  timer.Reset();
  assert(!timer.IsRunning());
  assert(timer.GetIntermediateTime() == 0);
  timer.RestorePreviousState();
  assert(timer.GetIntermediateTime() == 12);
  assert(timer.GetStoppedTimeMillis() == 12500);
  assert(!timer.IsRunning());

  timer.Reset();
  timer.Reset();
  timer.RestorePreviousState();
  assert(timer.GetIntermediateTime() == 12);
  assert(!timer.IsRunning());

  timer.Seed(3500);
  timer.Reset();
  timer.RestorePreviousState();
  assert(timer.GetIntermediateTime() == 3);
  assert(timer.GetStoppedTimeMillis() == 3500);
  timer.Seed(0);
  assert(timer.GetStoppedTimeMillis() == 0);
  assert(!timer.IsRunning());
  puts("PASS: UW2F reset and single nonzero restore value");
}