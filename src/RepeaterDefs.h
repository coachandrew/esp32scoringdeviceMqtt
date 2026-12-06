//Copyright (c) Piet Wauters 2022 <piet.wauters@gmail.com>
#ifndef REPEATERDEFS_H
#define REPEATERDEFS_H
enum MessageType_t {EVENT, HEARTBEAT, PAIRING_REQUEST};
typedef struct struct_message {
  MessageType_t type;
  uint32_t event;
  int piste_ID;
  long messagenumber;
} struct_message;
#define FULL_STATUS_REPETITION_PERIOD 1021
#define MESSAGE_REPETITION_FACTOR 4

struct __attribute__((packed)) EspNowRemoteCommand {
  uint32_t magic;
  uint32_t sequence;
  uint32_t pisteId;
  uint32_t eventType;
};
#define ESPNOW_REMOTE_COMMAND_MAGIC 0x4F505245UL

struct __attribute__((packed)) MatrixNameMessage {
  uint8_t version;
  uint8_t present;
  uint32_t pisteId;
  char left[32];
  char right[32];
};
static_assert(sizeof(MatrixNameMessage) == 70, "Unexpected matrix name packet size");
#define MATRIX_NAME_AUTO_EPEE_MODE_FLAG 0x04

#endif // REPEATERDEFS_H
