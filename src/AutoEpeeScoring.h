#ifndef AUTO_EPEE_SCORING_H
#define AUTO_EPEE_SCORING_H

#include "EventDefinitions.h"
#include <stdint.h>

constexpr uint8_t autoEpeeHitEdges(uint32_t lights, uint32_t previousLights) {
   return (((lights & ~previousLights & MASK_RED) ? 1 : 0) |
               ((lights & ~previousLights & MASK_GREEN) ? 2 : 0));
}

constexpr bool autoEpeeCanStartExchange(uint8_t newHitSides,
                                                            bool timerWasRunning,
                                                            bool autoEpeeMode, bool isEpee,
                                                            bool studentCounterMode,
                                                            bool autoRefEnabled) {
   return newHitSides != 0 && timerWasRunning && autoEpeeMode && isEpee &&
             !studentCounterMode && !autoRefEnabled;
}

constexpr uint8_t autoEpeeAwardSides(uint32_t exchangeLights, bool inOvertime,
                                     unsigned int scoreLeft,
                                     unsigned int scoreRight,
                                     unsigned int maxScore) {
  return (((exchangeLights & (MASK_RED | MASK_GREEN)) ==
           (MASK_RED | MASK_GREEN)) &&
          (inOvertime || (maxScore > 0 && scoreLeft >= maxScore - 1 &&
                          scoreRight >= maxScore - 1)))
             ? 0
             : (((exchangeLights & MASK_RED) ? 1 : 0) |
                ((exchangeLights & MASK_GREEN) ? 2 : 0));
}

#endif
