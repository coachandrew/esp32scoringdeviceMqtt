#include "OvertimeOutcome.h"

static_assert(resolveOvertimeWinner(3, 3, 1) == OVERTIME_RESULT_LEFT, "left priority wins a tie");
static_assert(resolveOvertimeWinner(3, 3, 2) == OVERTIME_RESULT_RIGHT, "right priority wins a tie");
static_assert(resolveOvertimeWinner(3, 3, 0) == OVERTIME_RESULT_UNRESOLVED, "missing priority is unresolved");
static_assert(resolveOvertimeWinner(4, 3, 2) == OVERTIME_RESULT_LEFT, "left score beats right priority");
static_assert(resolveOvertimeWinner(3, 4, 1) == OVERTIME_RESULT_RIGHT, "right score beats left priority");