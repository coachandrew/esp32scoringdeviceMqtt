#ifndef MQTT_BROKER_VALIDATION_H
#define MQTT_BROKER_VALIDATION_H

#include <stddef.h>
#include <stdint.h>

constexpr bool isBrokerHostCharacter(char character) {
  return (character >= 'a' && character <= 'z') ||
         (character >= 'A' && character <= 'Z') ||
         (character >= '0' && character <= '9');
}

inline bool isValidBrokerHost(const char *host) {
  if (!host || !*host) return false;
  size_t total = 0;
  size_t label = 0;
  char previous = 0;
  for (const char *cursor = host; *cursor; ++cursor) {
    const char character = *cursor;
    if (++total > 253) return false;
    if (character == '.') {
      if (label == 0 || previous == '-') return false;
      label = 0;
    } else {
      if (!isBrokerHostCharacter(character) && character != '-') return false;
      if (character == '-' && label == 0) return false;
      if (++label > 63) return false;
    }
    previous = character;
  }
  return label > 0 && previous != '-';
}

inline uint16_t parseBrokerPort(const char *text) {
  if (!text || !*text) return 0;
  uint32_t port = 0;
  uint8_t digits = 0;
  for (const char *cursor = text; *cursor; ++cursor) {
    if (++digits > 5 || *cursor < '0' || *cursor > '9') return 0;
    port = port * 10U + static_cast<uint32_t>(*cursor - '0');
    if (port > 65535U) return 0;
  }
  return static_cast<uint16_t>(port);
}

constexpr uint8_t mqttNextCloudProfile(uint8_t current) {
  return static_cast<uint8_t>(1U | ((current & 2U) ? 0U : 2U));
}

constexpr uint8_t mqttLocalProfile(uint8_t current) {
  return static_cast<uint8_t>(current & 2U);
}

constexpr uint8_t mqttSavedCloudProfile(uint8_t current) {
  return static_cast<uint8_t>((current & 2U) | 1U);
}

#endif