#ifndef OVERTIME_OUTCOME_H
#define OVERTIME_OUTCOME_H

#include "EventDefinitions.h"

constexpr uint32_t resolveOvertimeWinner(unsigned int leftScore,
                                         unsigned int rightScore,
                                         uint32_t priority) {
  return leftScore > rightScore ? OVERTIME_RESULT_LEFT
       : rightScore > leftScore ? OVERTIME_RESULT_RIGHT
       : priority == OVERTIME_RESULT_LEFT ? OVERTIME_RESULT_LEFT
       : priority == OVERTIME_RESULT_RIGHT ? OVERTIME_RESULT_RIGHT
       : OVERTIME_RESULT_UNRESOLVED;
}

#endif