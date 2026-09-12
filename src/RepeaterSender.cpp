//Copyright (c) Piet Wauters 2022 <piet.wauters@gmail.com>
#include "RepeaterSender.h"
#include "network.h"
#include <iostream>
#include <Preferences.h>
#include "esp_err.h"
#include "esp_log.h"
// esp_wifi_get_channel() needs this directly -- used to come in
// transitively via network.h's now-removed <WiFiManager.h> include.
#include <esp_wifi.h>
static const char* REPEATER_SND_TAG = "Repeater Sender";

static uint16_t uartCrc16(const uint8_t *data, size_t length) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc & 1) ? static_cast<uint16_t>((crc >> 1) ^ 0xA001)
                      : static_cast<uint16_t>(crc >> 1);
  }
  return crc;
}

static void sendUartFrame(const struct_message &message) {
  const uint8_t *payload = reinterpret_cast<const uint8_t *>(&message);
  const uint8_t length = sizeof(message);
  const uint16_t crc = uartCrc16(payload, length);
  Serial.write(0xA5);
  Serial.write(0x5A);
  Serial.write(length);
  Serial.write(payload, length);
  Serial.write(static_cast<uint8_t>(crc & 0xFF));
  Serial.write(static_cast<uint8_t>((crc >> 8) & 0xFF));
}

// using namespace std;

RepeaterSender::RepeaterSender()
{
    //ctor

}

RepeaterSender::~RepeaterSender()
{
    //dtor
}



// callback when data is sent
void OnDataSentMaster(const uint8_t *mac_addr, esp_now_send_status_t status) {
  //char macStr[18];
  //Serial.print("Packet to: ");
  // Copies the sender mac address to a string
  /*snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x",
           mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5]);
  Serial.print(macStr);
  Serial.print(" send status:\t");
  Serial.println(status == ESP_NOW_SEND_SUCCESS ? "Delivery Success" : "Delivery Fail");
  */
  //if(status != ESP_NOW_SEND_SUCCESS)

}

void OnDataRecvMaster(const unsigned char * mac_addr, const uint8_t *incomingData, int len) {
/*    memcpy(&m_message, incomingData, sizeof(m_message));

    if(m_message.piste_ID == m_MasterPiste)
    {
      if(m_message.type == PAIRING_REQUEST){

      }
    }
    */
}

#if ESP_IDF_VERSION_MAJOR >= 5
void OnPoolControlRecv(const esp_now_recv_info_t *recv_info,
                       const uint8_t *incomingData, int len) {
#else
void OnPoolControlRecv(const uint8_t *mac_addr, const uint8_t *incomingData,
                       int len) {
#endif
  if (len != static_cast<int>(sizeof(PoolControl::Message))) return;

  PoolControl::Message message;
  memcpy(&message, incomingData, sizeof(message));
  if (!PoolControl::isValid(message) ||
      message.kind != PoolControl::MessageKind::ASSIGN_BOUT) {
    return;
  }

  RepeaterSender &sender = RepeaterSender::getInstance();
  if (message.targetPisteId != static_cast<uint16_t>(sender.PisteId())) {
    return;
  }

  ESP_LOGI(REPEATER_SND_TAG,
           "POOL ASSIGN event=%lu pool=%s flight=%u bout=%lu fencers=%u-%u",
           static_cast<unsigned long>(message.eventId), message.poolId,
           message.flightNumber, static_cast<unsigned long>(message.boutId),
           message.leftFencerId, message.rightFencerId);
}

void RepeaterSender::begin()
{
    // Init ESP-NOW
  if (esp_now_init() != ESP_OK) {
    ESP_LOGE(REPEATER_SND_TAG, "%s","Error initializing ESP-NOW");
    return;
  }

  // Once ESPNow is successfully Init, we will register for Send CB to
  // get the status of Trasnmitted packet
  esp_now_register_send_cb(OnDataSentMaster);
  esp_now_register_recv_cb(OnPoolControlRecv);

  constexpr uint8_t kEspNowChannel = 5;
  esp_err_t channelResult =
      esp_wifi_set_channel(kEspNowChannel, WIFI_SECOND_CHAN_NONE);
  peerInfo.channel = kEspNowChannel;
  peerInfo.ifidx = WIFI_IF_AP;
  ESP_LOGI(REPEATER_SND_TAG, "ESP-NOW channel: %u (result=%d)",
           kEspNowChannel, static_cast<int>(channelResult));

  peerInfo.encrypt = false;
  Preferences networkpreferences;
  networkpreferences.begin("credentials", false);
  m_message.piste_ID = networkpreferences.getInt("pisteNr", 500);
  networkpreferences.end();

  RegisterRepeater(m_broadcastAddress);
  RegisterRepeater(m_receiverAddress);
  }

void RepeaterSender::RegisterRepeater(uint8_t *broadcastAddress)
{
  // Register peer
  memcpy(peerInfo.peer_addr, broadcastAddress, 6);

  // Add peer
  if (esp_now_add_peer(&peerInfo) != ESP_OK){
    ESP_LOGE(REPEATER_SND_TAG, "%s","Failed to add peer");
    return;
  }
}
void RepeaterSender::BroadcastHeartBeat()
{
  if(millis() < TimeToNextHeartbeat)
    return;
  TimeToNextHeartbeat = millis() + HeartPeriod;
  m_message.type = HEARTBEAT;
  m_message.event = m_HeartbeatCounter++;
  sendUartFrame(m_message);
  esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
}

void RepeaterSender::update (FencingStateMachine *subject, uint32_t eventtype)
{
  // Send message via ESP-NOW
  m_message.messagenumber = currentNewMessageCount++;
  m_message.event = eventtype;
  m_message.type = EVENT;
  sendUartFrame(m_message);
  //esp_err_t result = esp_now_send(m_receiverAddress, (uint8_t *) &m_message, sizeof(m_message));
  esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
  if ((eventtype & MAIN_TYPE_MASK) == EVENT_TIMER_STATE) {
    ESP_LOGI(REPEATER_SND_TAG, "Timer state %s seq=%ld send=%d",
             (eventtype & DATA_BYTE0_MASK) ? "START" : "STOP",
             m_message.messagenumber, static_cast<int>(result));
  }
  m_nextResendTime = 0;
  if ((eventtype & MAIN_TYPE_MASK) == EVENT_TIMER) {
    if (eventtype & DATA_BYTE0_MASK)  // don't resend hundredths
      m_resendCount = 0;
    return;
  }
  if(eventtype && MAIN_TYPE_MASK == EVENT_LIGHTS)
    m_resendCount = 7;
  else
    m_resendCount = MESSAGE_REPETITION_FACTOR;
}

void RepeaterSender::RepeatLastMessage(){
  if(m_resendCount){
    if(millis() > m_nextResendTime){
      esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
      sendUartFrame(m_message);
      m_resendCount--;
      m_nextResendTime = millis() + m_ResendDelta[m_resendCount];
    }
  }
}
