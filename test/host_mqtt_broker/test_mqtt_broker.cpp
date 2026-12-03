#include "MqttBrokerValidation.h"
#include "MqttTopicFormat.h"
#include <assert.h>
#include <string.h>

static_assert(mqttNextCloudProfile(0) == 3, "first cloud save must select the other slot");
static_assert(mqttNextCloudProfile(3) == 1, "updating cloud must use the inactive slot");
static_assert(mqttLocalProfile(3) == 2, "returning to local must retain the saved cloud slot");
static_assert(mqttSavedCloudProfile(2) == 3, "cloud selection must restore the saved slot");

int main() {
	assert(isValidBrokerHost("broker.example.com"));
	assert(isValidBrokerHost("192.168.1.25"));
	assert(MqttTopicFormat::isValidClubId("sunrise-fencing-school"));
	assert(MqttTopicFormat::isValidClubId("club_12"));
	assert(!MqttTopicFormat::isValidClubId("_provision"));
	assert(!MqttTopicFormat::isValidClubId("_PROVISION"));
	assert(MqttTopicFormat::isValidNamespacePrefix(""));
	assert(MqttTopicFormat::isValidNamespacePrefix("/user/allezfencing"));
	assert(!MqttTopicFormat::isValidNamespacePrefix("user/allezfencing"));
	assert(!MqttTopicFormat::isValidNamespacePrefix("/user//allezfencing"));
	assert(!MqttTopicFormat::isValidNamespacePrefix("/user/allezfencing/"));
	assert(!MqttTopicFormat::isValidNamespacePrefix("/user/allezfencing/#"));
	assert(!MqttTopicFormat::isValidNamespacePrefix("/user/allez?fencing"));
	assert(!isValidBrokerHost(""));
	assert(!isValidBrokerHost("mqtts://broker.example.com"));
	assert(!isValidBrokerHost("broker.example.com:8883"));
	assert(!isValidBrokerHost("a..example.com"));
	assert(!isValidBrokerHost("-broker.example.com"));
	assert(!isValidBrokerHost("broker-.example.com"));
	assert(parseBrokerPort("8883") == 8883);
	assert(parseBrokerPort("65535") == 65535);
	assert(parseBrokerPort("0") == 0);
	assert(parseBrokerPort("65536") == 0);
	assert(parseBrokerPort("88x3") == 0);
	assert(parseBrokerPort("0000008883") == 0);

	char topic[128];
	char normalized[128];
	assert(MqttTopicFormat::build(false, nullptr, nullptr, "1", "apparatus",
																"score", topic, sizeof(topic)));
	assert(strcmp(topic, "openpiste/1/apparatus/score") == 0);
	assert(MqttTopicFormat::normalizeIncoming(false, nullptr, nullptr, topic,
																						normalized, sizeof(normalized)));
	assert(strcmp(normalized, "openpiste/1/apparatus/score") == 0);
	assert(MqttTopicFormat::build(true, "club-a", "1", nullptr, "apparatus",
																"score", topic, sizeof(topic)));
	assert(strcmp(topic, "openpiste/club-a/1/apparatus/score") == 0);
	char otherClubTopic[128];
	assert(MqttTopicFormat::build(true, "club-b", "1", nullptr, "apparatus",
																"score", otherClubTopic,
																sizeof(otherClubTopic)));
	assert(strcmp(topic, otherClubTopic) != 0);
	assert(MqttTopicFormat::normalizeIncoming(true, "club-a", "1", topic,
																						normalized, sizeof(normalized)));
	assert(strcmp(normalized, "openpiste/1/apparatus/score") == 0);
	char mqttGoTopic[128];
	assert(MqttTopicFormat::applyNamespacePrefix("/user/allezfencing", topic,
																	 mqttGoTopic, sizeof(mqttGoTopic)));
	assert(strcmp(mqttGoTopic,
					"/user/allezfencing/openpiste/club-a/1/apparatus/score") == 0);
	char strippedTopic[128];
	assert(MqttTopicFormat::removeNamespacePrefix("/user/allezfencing",
																	 mqttGoTopic, strippedTopic,
																	 sizeof(strippedTopic)));
	assert(strcmp(strippedTopic, topic) == 0);
	assert(!MqttTopicFormat::removeNamespacePrefix("/user/allezfencing",
																	 "/user/other/openpiste/club-a/1/apparatus/score",
																	 strippedTopic, sizeof(strippedTopic)));
	assert(!MqttTopicFormat::normalizeIncoming(true, "club-b", "1", topic,
																						 normalized, sizeof(normalized)));
	assert(!MqttTopicFormat::normalizeIncoming(true, "club-a", "2", topic,
																						 normalized, sizeof(normalized)));
	assert(!MqttTopicFormat::build(true, "club/a", "1", nullptr, "apparatus",
																 "score", topic, sizeof(topic)));
	assert(!MqttTopicFormat::build(true, "_provision", "1", nullptr,
																 "apparatus", "score", topic,
																 sizeof(topic)));
	assert(!MqttTopicFormat::normalizeIncoming(true, "club-a", "1",
																						 "openpiste/club-a/1/software/score/extra",
																						 normalized, sizeof(normalized)));
	assert(!MqttTopicFormat::normalizeIncoming(true, "_provision", "1",
																						 "openpiste/_provision/1/software/score",
																						 normalized, sizeof(normalized)));
}