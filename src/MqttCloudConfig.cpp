#include "MqttCloudConfig.h"
#include "MqttBrokerValidation.h"
#include "MqttTopicFormat.h"
#include "FlashWriteGuard.h"
#include "AtlasAsyncMqttClient.h"
#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

namespace MqttCloudConfig {
namespace {

enum class Step : uint8_t {
  COMMAND, HOST, PORT, USERNAME, PASSWORD, TOPIC_PREFIX, SAVE, SELECT_CLOUD,
  SELECT_LOCAL
};

constexpr uint32_t SETUP_TIMEOUT_MS = 120000;
Settings activeSettings = {};
Settings draftSettings = {};
bool cloudActive = false;
bool cloudUsable = false;
volatile bool mqttEnabled = true;
uint8_t currentProfile = 0;
Step step = Step::COMMAND;
char input[254] = {};
size_t inputLength = 0;
bool inputOverflow = false;
uint32_t lastInputTime = 0;

void wipe(void *memory, size_t length) {
  volatile uint8_t *bytes = static_cast<volatile uint8_t *>(memory);
  while (length--) *bytes++ = 0;
}

void clearInput() {
  wipe(input, sizeof(input));
  inputLength = 0;
  inputOverflow = false;
}

void cancelSetup() {
  wipe(&draftSettings, sizeof(draftSettings));
  clearInput();
  step = Step::COMMAND;
}

const char *slotNamespace(uint8_t profile) {
  return (profile & 2U) ? "mqttcloud1" : "mqttcloud0";
}

bool loadSettings(uint8_t profile, Settings &result) {
  Preferences preferences;
  wipe(&result, sizeof(result));
  if (!preferences.begin(slotNamespace(profile), true)) return false;
  preferences.getString("host", result.host, sizeof(result.host));
  result.port = preferences.getUShort("port", 0);
  preferences.getString("username", result.username, sizeof(result.username));
  preferences.getString("password", result.password, sizeof(result.password));
  preferences.getString("topicPrefix", result.topicPrefix, sizeof(result.topicPrefix));
  preferences.end();
  const bool valid = isValidBrokerHost(result.host) && result.port != 0 &&
                     result.username[0] != '\0' && result.password[0] != '\0' &&
                     MqttTopicFormat::isValidNamespacePrefix(result.topicPrefix);
  if (!valid) wipe(&result, sizeof(result));
  return valid;
}

bool saveProfileSelection(uint8_t profile) {
  FlashWriteGuard guard;
  Preferences preferences;
  if (!preferences.begin("mqttprofile", false)) return false;
  const bool saved = preferences.putUChar("profile", profile) == sizeof(uint8_t);
  preferences.end();
  return saved;
}

bool saveCloudProfileSettings() {
  const uint8_t nextProfile = mqttNextCloudProfile(currentProfile);
  FlashWriteGuard guard;
  Preferences preferences;
  if (!preferences.begin(slotNamespace(nextProfile), false)) return false;
  const bool saved =
      preferences.putString("host", draftSettings.host) == strlen(draftSettings.host) &&
      preferences.putUShort("port", draftSettings.port) == sizeof(uint16_t) &&
      preferences.putString("username", draftSettings.username) == strlen(draftSettings.username) &&
      preferences.putString("password", draftSettings.password) == strlen(draftSettings.password) &&
      preferences.putString("topicPrefix", draftSettings.topicPrefix) == strlen(draftSettings.topicPrefix);
  preferences.end();
  if (!saved) return false;

  if (!preferences.begin("mqttprofile", false)) return false;
  const bool selected = preferences.putUChar("profile", nextProfile) == sizeof(uint8_t);
  preferences.end();
  return selected;
}

void requestRestart() {
  cancelSetup();
  Serial.println("Restarting to apply MQTT profile.");
  Serial.flush();
  ESP.restart();
}

void processLine() {
  if (inputOverflow) {
    Serial.println("Input too long; setup cancelled.");
    cancelSetup();
    return;
  }
  switch (step) {
  case Step::COMMAND:
    if (strcmp(input, "mqtt setup") == 0) {
      wipe(&draftSettings, sizeof(draftSettings));
      Serial.println("Cloud MQTT setup: input is not echoed. Press Escape to cancel.");
      Serial.println("Warning: credentials are stored unencrypted in device flash.");
      Serial.println("Broker hostname or IPv4 address:");
      step = Step::HOST;
    } else if (strcmp(input, "mqtt local") == 0) {
      Serial.println("Type YES to switch to the existing local profile and restart:");
      step = Step::SELECT_LOCAL;
    } else if (strcmp(input, "mqtt cloud") == 0) {
      Serial.println("Type YES to select the saved cloud profile and restart:");
      step = Step::SELECT_CLOUD;
    } else if (strcmp(input, "mqtt status") == 0) {
      Serial.printf("MQTT profile: %s; broker: %s%s\n", cloudActive ? "cloud" : "local",
                    AtlasAsyncMqttClient::getInstance().isConnected() ? "connected" : "disconnected",
                    cloudActive && !cloudUsable ? "; invalid cloud configuration" : "");
    } else if (inputLength != 0) {
      Serial.println("Commands: mqtt setup, mqtt local, mqtt cloud, mqtt status");
    }
    break;
  case Step::HOST:
    if (!isValidBrokerHost(input)) {
      Serial.println("Invalid hostname; enter a hostname or IPv4 address without a port:");
      break;
    }
    memcpy(draftSettings.host, input, inputLength + 1);
    Serial.println("MQTT TLS port (blank for 8883):");
    step = Step::PORT;
    break;
  case Step::PORT:
    draftSettings.port = inputLength == 0 ? 8883 : parseBrokerPort(input);
    if (!draftSettings.port) {
      Serial.println("Invalid port; enter 1-65535 or leave blank for 8883:");
      break;
    }
    Serial.println("MQTT username:");
    step = Step::USERNAME;
    break;
  case Step::USERNAME:
    if (inputLength == 0 || inputLength >= sizeof(draftSettings.username)) {
      Serial.println("Username must be 1-128 bytes:");
      break;
    }
    memcpy(draftSettings.username, input, inputLength + 1);
    Serial.println("MQTT password (not echoed):");
    step = Step::PASSWORD;
    break;
  case Step::PASSWORD:
    if (inputLength == 0 || inputLength >= sizeof(draftSettings.password)) {
      Serial.println("Password must be 1-128 bytes:");
      break;
    }
    memcpy(draftSettings.password, input, inputLength + 1);
    Serial.println("MQTT topic namespace prefix (blank for standard OpenPiste topics):");
    step = Step::TOPIC_PREFIX;
    break;
  case Step::TOPIC_PREFIX:
    if (!MqttTopicFormat::isValidNamespacePrefix(input)) {
      Serial.println("Invalid prefix; use /user/account or leave blank:");
      break;
    }
    memcpy(draftSettings.topicPrefix, input, inputLength + 1);
    Serial.println("Type SAVE to store the unencrypted cloud credentials and restart:");
    step = Step::SAVE;
    break;
  case Step::SAVE:
    if (strcmp(input, "SAVE") != 0) {
      Serial.println("Setup cancelled; existing profile unchanged.");
      cancelSetup();
    } else if (!saveCloudProfileSettings()) {
      Serial.println("Could not save cloud profile; existing selection unchanged.");
      cancelSetup();
    } else {
      requestRestart();
    }
    break;
  case Step::SELECT_CLOUD:
    if (strcmp(input, "YES") != 0) {
      Serial.println("Profile selection cancelled.");
      cancelSetup();
    } else if (!loadSettings(mqttSavedCloudProfile(currentProfile), draftSettings)) {
      Serial.println("No valid cloud profile; run mqtt setup first.");
      cancelSetup();
    } else if (!saveProfileSelection(mqttSavedCloudProfile(currentProfile))) {
      Serial.println("Could not select cloud profile.");
      cancelSetup();
    } else {
      requestRestart();
    }
    break;
  case Step::SELECT_LOCAL:
    if (strcmp(input, "YES") != 0) {
      Serial.println("Profile selection cancelled.");
      cancelSetup();
    } else if (!saveProfileSelection(mqttLocalProfile(currentProfile))) {
      Serial.println("Could not select local profile.");
      cancelSetup();
    } else {
      requestRestart();
    }
    break;
  }
}

}

void initialize() {
  Preferences preferences;
  if (preferences.begin("mqttprofile", true)) {
    currentProfile = preferences.getUChar("profile", 0);
    mqttEnabled = preferences.getBool("enabled", true);
    preferences.end();
  }
  if (currentProfile > 3) currentProfile = 0;
  cloudActive = (currentProfile & 1U) != 0;
  cloudUsable = cloudActive && loadSettings(currentProfile, activeSettings) &&
                ESP.getEfuseMac() != 0;
}

bool isActive() { return cloudActive; }
bool isUsable() { return cloudUsable; }
bool isEnabled() { return __atomic_load_n(&mqttEnabled, __ATOMIC_SEQ_CST); }

bool setEnabled(bool enabled) {
  __atomic_store_n(&mqttEnabled, enabled, __ATOMIC_SEQ_CST);
  FlashWriteGuard guard;
  Preferences preferences;
  if (!preferences.begin("mqttprofile", false)) return false;
  preferences.putBool("enabled", enabled);
  preferences.end();
  return true;
}

const Settings &settings() { return activeSettings; }

void pollSerial() {
  if (step != Step::COMMAND && millis() - lastInputTime > SETUP_TIMEOUT_MS) {
    Serial.println("MQTT setup timed out; existing profile unchanged.");
    cancelSetup();
  }
  size_t processed = 0;
  while (processed < 64 && Serial.available()) {
    const int incoming = Serial.read();
    if (incoming < 0) break;
    ++processed;
    lastInputTime = millis();
    if (incoming == 27) {
      Serial.println("MQTT setup cancelled.");
      cancelSetup();
    } else if (incoming == '\r') {
      continue;
    } else if (incoming == '\n') {
      input[inputLength] = '\0';
      processLine();
      clearInput();
    } else if (incoming == 8 || incoming == 127) {
      if (inputLength) input[--inputLength] = '\0';
    } else if (incoming >= 32 && incoming <= 126) {
      if (inputLength + 1 < sizeof(input)) input[inputLength++] = static_cast<char>(incoming);
      else inputOverflow = true;
    }
  }
}

bool saveCloudProfile(const char *host, uint16_t port,
            const char *username, const char *password,
            const char *topicPrefix) {
  if (!host || !isValidBrokerHost(host) || port == 0 || port > 65535U ||
      !username || !*username || strlen(username) >= sizeof(draftSettings.username) ||
    !password || !*password || strlen(password) >= sizeof(draftSettings.password) ||
    !MqttTopicFormat::isValidNamespacePrefix(topicPrefix)) {
    return false;
  }
  wipe(&draftSettings, sizeof(draftSettings));
  strlcpy(draftSettings.host, host, sizeof(draftSettings.host));
  draftSettings.port = port;
  strlcpy(draftSettings.username, username, sizeof(draftSettings.username));
  strlcpy(draftSettings.password, password, sizeof(draftSettings.password));
  strlcpy(draftSettings.topicPrefix, topicPrefix, sizeof(draftSettings.topicPrefix));
  const bool saved = saveCloudProfileSettings();
  wipe(&draftSettings, sizeof(draftSettings));
  return saved;
}

bool selectCloudProfile() {
  const uint8_t savedProfile = mqttSavedCloudProfile(currentProfile);
  Settings saved;
  if (!loadSettings(savedProfile, saved)) return false;
  wipe(&saved, sizeof(saved));
  return saveProfileSelection(savedProfile);
}

bool selectLocalProfile() {
  return saveProfileSelection(mqttLocalProfile(currentProfile));
}

bool getSavedCloudSettings(Settings &result) {
  return loadSettings(mqttSavedCloudProfile(currentProfile), result);
}

}