#ifndef MQTT_CLOUD_CONFIG_H
#define MQTT_CLOUD_CONFIG_H

#include <stdint.h>

namespace MqttCloudConfig {

struct Settings {
  char host[254];
  uint16_t port;
  char username[129];
  char password[129];
  char topicPrefix[20];
};

void initialize();
bool isActive();
bool isUsable();
bool isEnabled();
bool setEnabled(bool enabled);
const Settings &settings();
void pollSerial();

// HTML/NVS profile operations. Password is accepted as input only and is
// never included in the settings HTML response.
bool saveCloudProfile(const char *host, uint16_t port,
                      const char *username, const char *password,
                      const char *topicPrefix);
bool selectCloudProfile();
bool selectLocalProfile();
bool getSavedCloudSettings(Settings &result);

}

#endif