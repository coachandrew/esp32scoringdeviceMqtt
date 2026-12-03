#ifndef MQTT_TOPIC_CONFIG_H
#define MQTT_TOPIC_CONFIG_H

#include <stddef.h>
#include <stdint.h>

namespace MqttTopicConfig {

void initialize();
bool usesClubFormat();
const char *clubId();
const char *pisteNumber();
const char *namespacePrefix();
bool save(bool useClubFormat, const char *club);
bool build(const char *legacyPiste, const char *publisher,
           const char *messageType, char *output, size_t outputSize);
bool stripNamespacePrefix(const char *input, char *output, size_t outputSize);
bool normalizeIncoming(const char *input, char *output, size_t outputSize);

}

#endif