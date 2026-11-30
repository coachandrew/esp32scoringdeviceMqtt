#ifndef CLOCK_CONTROL_PROTOCOL_H
#define CLOCK_CONTROL_PROTOCOL_H

#include <ArduinoJson.h>
#include <stdint.h>
#include <string>
#include <string.h>

namespace ClockControlProtocol {

enum class Command : uint8_t { BEGIN, START, HALT, END, SET_PERIOD_COUNT, PRIO_DRAW, PRIO_CLEAR };
enum class DecodeResult : uint8_t { ACCEPTED, REJECTED, OTHER };

struct Request {
  Command command;
  char bootId[33] = {};
  char token[33] = {};
  uint8_t periods = 0;
};

inline bool isPeriodCount(uint8_t periods) {
  return periods == 1 || periods == 2 || periods == 3 || periods == 9;
}

inline bool canSetPeriods(uint8_t periods, bool running, bool unlocked,
                           bool ending) {
  return isPeriodCount(periods) && !running && unlocked && !ending;
}

inline bool canEnd(bool haltOrPause, bool running, bool unlocked) {
  return haltOrPause && !running && unlocked;
}

inline bool canChangePriority(bool haltOrPause, bool running, bool unlocked,
                              bool haltPending) {
  return haltOrPause && !running && unlocked && !haltPending;
}

inline bool canApplyPriority(Command command, bool eligible, bool prioritySet) {
  return eligible && ((command == Command::PRIO_DRAW && !prioritySet) ||
                      (command == Command::PRIO_CLEAR && prioritySet));
}

inline bool isIdentity(const char *text) {
  if (!text || strlen(text) != 32) return false;
  for (size_t index = 0; index < 32; ++index) {
    if (!((text[index] >= '0' && text[index] <= '9') ||
          (text[index] >= 'a' && text[index] <= 'f'))) return false;
  }
  return true;
}

inline DecodeResult decode(const char *payload, size_t length, bool retained,
                            Request &request) {
  if (!payload || retained || length > 512) return DecodeResult::REJECTED;
  DynamicJsonDocument document(JSON_OBJECT_SIZE(10) + length + 1);
  if (deserializeJson(document, payload, length) || document.overflowed())
    return DecodeResult::REJECTED;
  const char *command = document["command"] | "";
  if (!strcmp(command, "CLOCK_START")) request.command = Command::START;
  else if (!strcmp(command, "BEGIN")) request.command = Command::BEGIN;
  else if (!strcmp(command, "HALT")) request.command = Command::HALT;
  else if (!strcmp(command, "END")) request.command = Command::END;
  else if (!strcmp(command, "SET_PERIOD_COUNT")) request.command = Command::SET_PERIOD_COUNT;
  else if (!strcmp(command, "PRIO_DRAW")) request.command = Command::PRIO_DRAW;
  else if (!strcmp(command, "PRIO_CLEAR")) request.command = Command::PRIO_CLEAR;
  else return DecodeResult::OTHER;
  if (strcmp(document["protocol"] | "", "OPP2") ||
      strcmp(document["version"] | "", "1.0") ||
      !document["seq"].is<uint32_t>() || !document["ts"].is<uint64_t>())
    return DecodeResult::REJECTED;
  if (request.command == Command::START || request.command == Command::PRIO_DRAW ||
      request.command == Command::PRIO_CLEAR) {
    const char *boot = document["boot_id"] | "";
    const char *token = document["token"] | "";
    if (!isIdentity(boot) || !isIdentity(token)) return DecodeResult::REJECTED;
    memcpy(request.bootId, boot, sizeof(request.bootId));
    memcpy(request.token, token, sizeof(request.token));
  }
  if (request.command == Command::SET_PERIOD_COUNT) {
    if (!document["periods"].is<uint8_t>()) return DecodeResult::REJECTED;
    request.periods = document["periods"].as<uint8_t>();
    if (!isPeriodCount(request.periods)) return DecodeResult::REJECTED;
  }
  return DecodeResult::ACCEPTED;
}

inline bool addPeriods(char *payload, uint8_t periods, std::string &output) {
  if (!payload || !isPeriodCount(periods)) return false;
  DynamicJsonDocument document(JSON_OBJECT_SIZE(13) + strlen(payload) + 1);
  if (deserializeJson(document, payload)) return false;
  document["periods"] = periods;
  if (document.overflowed()) return false;
  output.clear();
  serializeJson(document, output);
  return output.size() == measureJson(document);
}

inline bool encodeStart(const char *bootId, const char *token, bool armed,
                         uint32_t ttlMs, uint32_t seq, uint64_t timestamp,
                         std::string &output) {
  if (!isIdentity(bootId) || (armed && !isIdentity(token))) return false;
  DynamicJsonDocument document(JSON_OBJECT_SIZE(8));
  document["protocol"] = "OPP2";
  document["version"] = "1.0";
  document["seq"] = seq;
  document["ts"] = timestamp;
  document["boot_id"] = bootId;
  document["token"] = armed ? token : "";
  document["armed"] = armed;
  document["ttl_ms"] = armed ? ttlMs : 0U;
  if (document.overflowed() || document.size() != 8) return false;
  output.clear();
  serializeJson(document, output);
  return output.size() == measureJson(document);
}

inline bool encodePriority(const char *bootId, const char *token, bool armed,
                           uint32_t ttlMs, uint32_t seq, uint64_t timestamp,
                           char priority, std::string &output) {
  if (!isIdentity(bootId) || (armed && !isIdentity(token)) ||
      (priority != 'N' && priority != 'L' && priority != 'R')) return false;
  DynamicJsonDocument document(JSON_OBJECT_SIZE(9));
  const char priorityText[] = {priority, '\0'};
  document["protocol"] = "OPP2";
  document["version"] = "1.0";
  document["seq"] = seq;
  document["ts"] = timestamp;
  document["boot_id"] = bootId;
  document["token"] = armed ? token : "";
  document["armed"] = armed;
  document["ttl_ms"] = armed ? ttlMs : 0U;
  document["priority"] = static_cast<const char *>(priorityText);
  if (document.overflowed() || document.size() != 9) return false;
  output.clear();
  serializeJson(document, output);
  return output.size() == measureJson(document);
}

inline bool addBootId(char *payload, const char *bootId,
                       std::string &output) {
  DynamicJsonDocument document(JSON_OBJECT_SIZE(12) + strlen(payload) + 1);
  if (!isIdentity(bootId) || deserializeJson(document, payload)) return false;
  document["boot_id"] = bootId;
  if (document.overflowed()) return false;
  output.clear();
  serializeJson(document, output);
  return output.size() == measureJson(document);
}

}

#endif