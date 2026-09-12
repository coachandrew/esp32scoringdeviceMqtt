// Copyright (c) Piet Wauters 2026
#ifndef POOL_CONTROL_PROTOCOL_H
#define POOL_CONTROL_PROTOCOL_H

#include <stdint.h>
#include <string.h>

namespace PoolControl {

constexpr uint16_t MESSAGE_MAGIC = 0x5043; // "PC"
constexpr uint8_t PROTOCOL_VERSION = 1;
constexpr uint8_t POOL_ID_LENGTH = 8;
constexpr uint16_t BROADCAST_PISTE_ID = 0;

// Pool-control packets are separate from the legacy live EVENT packet in
// RepeaterDefs.h. The legacy packet remains byte-for-byte compatible.
enum class MessageKind : uint8_t {
  ASSIGN_BOUT = 1,
  BOUT_ASSIGNED = 2,
  BOUT_COMPLETE = 3,
  RESULT_ACCEPTED = 4,
};

enum class BoutStatus : uint8_t {
  UNKNOWN = 0,
  ASSIGNED = 1,
  ACTIVE = 2,
  COMPLETE = 3,
};

struct __attribute__((packed)) Message {
  uint16_t magic;
  uint8_t version;
  MessageKind kind;
  uint32_t sequence;
  uint32_t eventId;
  char poolId[POOL_ID_LENGTH];
  uint16_t flightNumber;
  uint32_t boutId;
  uint16_t sourcePisteId;
  uint16_t targetPisteId;
  uint16_t leftFencerId;
  uint16_t rightFencerId;
  uint8_t scoreLeft;
  uint8_t scoreRight;
  uint8_t cardLeft;
  uint8_t cardRight;
  uint16_t timerSeconds;
  BoutStatus status;
};

static_assert(sizeof(Message) <= 250, "Pool-control packet exceeds ESP-NOW payload capacity");

inline void initialize(Message &message, MessageKind kind, uint32_t sequence,
                       uint32_t eventId, const char *poolId,
                       uint16_t sourcePisteId, uint16_t targetPisteId) {
  memset(&message, 0, sizeof(message));
  message.magic = MESSAGE_MAGIC;
  message.version = PROTOCOL_VERSION;
  message.kind = kind;
  message.sequence = sequence;
  message.eventId = eventId;
  message.sourcePisteId = sourcePisteId;
  message.targetPisteId = targetPisteId;
  if (poolId != nullptr) {
    strncpy(message.poolId, poolId, POOL_ID_LENGTH - 1);
    message.poolId[POOL_ID_LENGTH - 1] = '\0';
  }
}

inline bool isValid(const Message &message) {
  return message.magic == MESSAGE_MAGIC &&
         message.version == PROTOCOL_VERSION &&
         message.kind >= MessageKind::ASSIGN_BOUT &&
         message.kind <= MessageKind::RESULT_ACCEPTED &&
         message.targetPisteId != BROADCAST_PISTE_ID;
}

inline bool isForPiste(const Message &message, uint16_t pisteId) {
  return isValid(message) && message.targetPisteId == pisteId;
}

} // namespace PoolControl

#endif // POOL_CONTROL_PROTOCOL_H
