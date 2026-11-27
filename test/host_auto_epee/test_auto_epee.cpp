#include "AutoEpeeScoring.h"

static_assert(autoEpeeHitEdges(MASK_RED, 0) == 1,
              "left Epee hit should be eligible while fencing");
static_assert(autoEpeeHitEdges(MASK_GREEN, 0) == 2,
              "right Epee hit should be eligible while fencing");
static_assert(autoEpeeHitEdges(MASK_RED | MASK_GREEN, 0) == 3,
              "simultaneous Epee hit should include both sides");
static_assert(autoEpeeHitEdges(MASK_RED | MASK_GREEN, MASK_RED) == 2,
              "second side of a pending double hit should be collected");
static_assert(autoEpeeHitEdges(MASK_RED, MASK_RED) == 0,
              "held light must not be counted twice");
static_assert(!autoEpeeCanStartExchange(1, false, true, true, false, false),
              "new exchange while timer is stopped must not start");
static_assert(!autoEpeeCanStartExchange(1, true, false, true, false, false),
              "manual Epee mode must not auto-score");
static_assert(!autoEpeeCanStartExchange(1, true, true, false, false, false),
              "automatic Epee scoring must not affect other weapons");
static_assert(!autoEpeeCanStartExchange(1, true, true, true, true, false),
              "Student Counter mode must not auto-score");
static_assert(!autoEpeeCanStartExchange(1, true, true, true, false, true),
              "AutoRef must remain the only active automatic scorer");
static_assert(autoEpeeCanStartExchange(1, true, true, true, false, false),
              "eligible first hit should start one exchange");
static_assert(autoEpeeAwardSides(MASK_RED, false, 0, 0, 5) == 1,
              "single left hit should award left");
static_assert(autoEpeeAwardSides(MASK_RED | MASK_GREEN, false, 0, 0, 5) == 3,
              "ordinary double hit should award both");
static_assert(autoEpeeAwardSides(MASK_RED | MASK_GREEN, false, 4, 4, 5) == 0,
              "match-point double should preserve existing AutoRef rule");
static_assert(autoEpeeAwardSides(MASK_RED | MASK_GREEN, true, 0, 0, 5) == 0,
              "overtime double should preserve existing AutoRef rule");
