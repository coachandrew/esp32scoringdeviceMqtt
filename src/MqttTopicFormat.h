#ifndef MQTT_TOPIC_FORMAT_H
#define MQTT_TOPIC_FORMAT_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace MqttTopicFormat {

inline bool isSegmentCharacter(char character) {
  return (character >= 'a' && character <= 'z') ||
         (character >= 'A' && character <= 'Z') ||
         (character >= '0' && character <= '9') || character == '_' ||
         character == '-';
}

inline bool isValidSegment(const char *text, size_t maxLength) {
  if (!text || !*text) return false;
  size_t length = 0;
  for (const char *cursor = text; *cursor; ++cursor) {
    if (!isSegmentCharacter(*cursor) || ++length > maxLength) return false;
  }
  return true;
}

inline bool isValidClubId(const char *text) {
  if (!isValidSegment(text, 32)) return false;
  const char reserved[] = "_provision";
  size_t index = 0;
  while (text[index] && reserved[index]) {
    char character = text[index];
    if (character >= 'A' && character <= 'Z')
      character = static_cast<char>(character - 'A' + 'a');
    if (character != reserved[index]) return true;
    ++index;
  }
  return text[index] != '\0' || reserved[index] != '\0';
}

inline bool isValidNamespacePrefix(const char *prefix) {
  if (!prefix) return false;
  if (!*prefix) return true;
  const size_t length = strlen(prefix);
  if (length > 19 || prefix[0] != '/' || prefix[length - 1] == '/')
    return false;
  size_t segmentLength = 0;
  for (size_t index = 1; index < length; ++index) {
    if (prefix[index] == '/') {
      if (!segmentLength) return false;
      segmentLength = 0;
    } else if (isSegmentCharacter(prefix[index])) {
      if (++segmentLength > 32) return false;
    } else {
      return false;
    }
  }
  return segmentLength != 0;
}

inline bool applyNamespacePrefix(const char *prefix, const char *topic,
                                 char *output, size_t outputSize) {
  if (!isValidNamespacePrefix(prefix) || !topic || !*topic || !output ||
      outputSize == 0) return false;
  const int written = *prefix
      ? snprintf(output, outputSize, "%s/%s", prefix, topic)
      : snprintf(output, outputSize, "%s", topic);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

inline bool removeNamespacePrefix(const char *prefix, const char *topic,
                                  char *output, size_t outputSize) {
  if (!isValidNamespacePrefix(prefix) || !topic || !output || outputSize == 0)
    return false;
  const char *normalized = topic;
  if (*prefix) {
    const size_t prefixLength = strlen(prefix);
    if (strncmp(topic, prefix, prefixLength) != 0 || topic[prefixLength] != '/')
      return false;
    normalized = topic + prefixLength + 1;
  }
  const int written = snprintf(output, outputSize, "%s", normalized);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

inline bool build(bool clubFormat, const char *club, const char *pisteNumber,
                  const char *legacyPiste, const char *publisher,
                  const char *messageType, char *output, size_t outputSize) {
  if (!output || outputSize == 0 || !publisher || !*publisher ||
      !messageType || !*messageType || strchr(publisher, '/') ||
      strchr(messageType, '/')) return false;

  int written;
  if (clubFormat) {
    if (!isValidClubId(club) || !isValidSegment(pisteNumber, 10))
      return false;
    written = snprintf(output, outputSize, "openpiste/%s/%s/%s/%s", club,
                       pisteNumber, publisher, messageType);
  } else {
    if (!legacyPiste || !*legacyPiste || strchr(legacyPiste, '/'))
      return false;
    written = snprintf(output, outputSize, "openpiste/%s/%s/%s", legacyPiste,
                       publisher, messageType);
  }
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

inline bool normalizeIncoming(bool clubFormat, const char *club,
                              const char *pisteNumber, const char *input,
                              char *output, size_t outputSize) {
  if (!input || !output || outputSize == 0) return false;
  char working[160];
  const size_t length = strlen(input);
  if (length == 0 || length >= sizeof(working)) return false;
  memcpy(working, input, length + 1);

  const size_t expectedSegments = clubFormat ? 5 : 4;
  char *segments[5] = {};
  size_t segmentCount = 1;
  segments[0] = working;
  for (char *cursor = working; *cursor; ++cursor) {
    if (*cursor == '/') {
      if (segmentCount >= expectedSegments) return false;
      *cursor = '\0';
      segments[segmentCount++] = cursor + 1;
    }
  }
  if (segmentCount != expectedSegments ||
      strcmp(segments[0], "openpiste") != 0) return false;

  const size_t pisteIndex = clubFormat ? 2 : 1;
  const size_t publisherIndex = clubFormat ? 3 : 2;
  const size_t typeIndex = clubFormat ? 4 : 3;
  if (!*segments[pisteIndex] || !*segments[publisherIndex] ||
      !*segments[typeIndex]) return false;

  if (clubFormat &&
      (!isValidClubId(club) || !pisteNumber ||
       strcmp(segments[1], club) != 0 ||
       strcmp(segments[pisteIndex], pisteNumber) != 0)) return false;

  const int written = snprintf(output, outputSize, "openpiste/%s/%s/%s",
                               segments[pisteIndex], segments[publisherIndex],
                               segments[typeIndex]);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

}

#endif