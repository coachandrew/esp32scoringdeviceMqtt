#ifndef CLOCK_START_GATE_H
#define CLOCK_START_GATE_H

#include <stdint.h>
#include <string.h>

class ClockStartGate {
public:
  static const uint32_t lifetimeMs = 30000;

  static bool eligible(bool halted, bool unlocked, bool running, bool ended,
                        bool hasTime, bool hitLights, bool haltPending) {
    return halted && unlocked && !running && !ended && hasTime &&
           !hitLights && !haltPending;
  }

  void invalidate() {
    armed = false;
    token[0] = '\0';
  }

  void issue(const char *value, uint32_t now) {
    memcpy(token, value, sizeof(token));
    issuedAt = now;
    armed = true;
  }

  uint32_t remaining(uint32_t now) const {
    const uint32_t elapsed = now - issuedAt;
    return armed && elapsed < lifetimeMs ? lifetimeMs - elapsed : 0;
  }

  bool consume(const char *expectedBoot, const char *boot,
               const char *candidate, uint32_t now, bool eligible) {
    if (!eligible || !remaining(now) || !boot || !candidate ||
        strcmp(expectedBoot, boot) || strcmp(token, candidate)) return false;
    invalidate();
    return true;
  }

  bool armed = false;
  char token[33] = {};
  uint32_t issuedAt = 0;
};

#endif