#include "MqttTopicConfig.h"
#include "MqttTopicFormat.h"
#include "MqttCloudConfig.h"
#include "FlashWriteGuard.h"
#include <Preferences.h>
#include <stdio.h>
#include <string.h>

namespace MqttTopicConfig {
namespace {

bool clubFormat = false;
char configuredClub[33] = {};
char configuredPiste[11] = {};
char configuredPrefix[20] = {};

bool loadPisteNumber(char *output, size_t outputSize) {
  Preferences preferences;
  if (!preferences.begin("credentials", true)) return false;
  const int32_t number = preferences.getInt("pisteNr", -1);
  preferences.end();
  if (number < 0 || number > 999) return false;
  const int written = snprintf(output, outputSize, "%ld",
                               static_cast<long>(number));
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

}

void initialize() {
  configuredPrefix[0] = '\0';
  if (MqttCloudConfig::isActive() && MqttCloudConfig::isUsable())
    snprintf(configuredPrefix, sizeof(configuredPrefix), "%s",
             MqttCloudConfig::settings().topicPrefix);

  Preferences preferences;
  if (preferences.begin("mqtttopic", true)) {
    clubFormat = preferences.getBool("clubfmt", false);
    preferences.getString("club", configuredClub, sizeof(configuredClub));
    preferences.end();
  }
  if (!loadPisteNumber(configuredPiste, sizeof(configuredPiste)))
    configuredPiste[0] = '\0';
  if (!MqttTopicFormat::isValidClubId(configuredClub)) {
    configuredClub[0] = '\0';
    clubFormat = false;
  }
  if (!configuredPiste[0]) clubFormat = false;
}

bool usesClubFormat() { return clubFormat; }
const char *clubId() { return configuredClub; }
const char *pisteNumber() { return configuredPiste; }
const char *namespacePrefix() { return configuredPrefix; }

bool save(bool useClubFormat, const char *club) {
  char piste[sizeof(configuredPiste)] = {};
  if (club && *club && !MqttTopicFormat::isValidClubId(club))
    return false;
  if (useClubFormat &&
      (!MqttTopicFormat::isValidClubId(club) ||
       !loadPisteNumber(piste, sizeof(piste)))) return false;

  FlashWriteGuard guard;
  Preferences preferences;
  if (!preferences.begin("mqtttopic", false)) return false;
  bool saved = true;
  if (club && *club) {
    saved = preferences.putString("club", club) == strlen(club);
  }
  if (saved) saved = preferences.putBool("clubfmt", useClubFormat);
  preferences.end();
  return saved;
}

bool build(const char *legacyPiste, const char *publisher,
           const char *messageType, char *output, size_t outputSize) {
  char unprefixed[96];
  if (!MqttTopicFormat::build(clubFormat, configuredClub, configuredPiste,
                              legacyPiste, publisher, messageType, unprefixed,
                              sizeof(unprefixed))) return false;
  return MqttTopicFormat::applyNamespacePrefix(configuredPrefix, unprefixed,
                                                output, outputSize);
}

bool stripNamespacePrefix(const char *input, char *output, size_t outputSize) {
  return MqttTopicFormat::removeNamespacePrefix(configuredPrefix, input,
                                                output, outputSize);
}

bool normalizeIncoming(const char *input, char *output, size_t outputSize) {
  char unprefixed[160];
  if (!MqttTopicFormat::removeNamespacePrefix(configuredPrefix, input,
                                              unprefixed, sizeof(unprefixed)))
    return false;
  return MqttTopicFormat::normalizeIncoming(clubFormat, configuredClub,
                                            configuredPiste, unprefixed, output,
                                            outputSize);
}

}