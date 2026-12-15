#ifndef USAGE_STATS_H
#define USAGE_STATS_H

#include <stdint.h>

namespace UsageStats {

struct Snapshot {
  uint32_t boots;
  uint32_t crashes;
  uint32_t totalUptimeMin;
  uint32_t longestRunMin;
  uint32_t sessionUptimeSec;
  uint32_t freeHeap;
  uint32_t minFreeHeap;
  const char *lastReset;
};

void begin();
void tick();
void getSnapshot(Snapshot &out);

} // namespace UsageStats

#endif
