//Copyright (c) Piet Wauters 2022 <piet.wauters@gmail.com>
#include "RepeaterSender.h"
#include "Opp2Handler.h"
#include "TaskDiagnostics.h"
#include "network.h"
#include <iostream>
#include <Preferences.h>
#include "esp_err.h"
#include "esp_log.h"
#include <HardwareSerial.h>
// esp_wifi_get_channel() needs this directly -- used to come in
// transitively via network.h's now-removed <WiFiManager.h> include.
#include <esp_wifi.h>
static const char* REPEATER_SND_TAG = "Repeater Sender";
static HardwareSerial MatrixSerial(2);

static void MatrixNamesTask(void *argument) {
  RepeaterSender *sender = static_cast<RepeaterSender *>(argument);
  for (;;) {
    const OPP2::SystemState snapshot = Opp2Handler::getInstance().getStateCopy();
    if (snapshot.piste_id[0] != '\0') {
      const uint8_t present = (snapshot.fencers.left.fencer.present ? 1 : 0) |
                              (snapshot.fencers.right.fencer.present ? 2 : 0);
      const uint8_t modeFlags = FencingStateMachine::getInstance().IsAutoEpeeScoreMode()
                ? MATRIX_NAME_AUTO_EPEE_MODE_FLAG : 0;
      sender->SendMatrixNames(snapshot.fencers.left.fencer.name,
              snapshot.fencers.right.fencer.name, present | modeFlags);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

static uint16_t MatrixUartCrc16(const uint8_t *data, size_t length) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc & 1) ? static_cast<uint16_t>((crc >> 1) ^ 0xA001)
                      : static_cast<uint16_t>(crc >> 1);
  }
  return crc;
}

static void SendMatrixUartPayload(const uint8_t *payload, uint8_t length) {
  uint8_t frame[sizeof(MatrixNameMessage) + 5];
  const uint16_t crc = MatrixUartCrc16(payload, length);
  frame[0] = 0xA5;
  frame[1] = 0x5A;
  frame[2] = length;
  memcpy(frame + 3, payload, length);
  frame[length + 3] = static_cast<uint8_t>(crc & 0xFF);
  frame[length + 4] = static_cast<uint8_t>((crc >> 8) & 0xFF);
  MatrixSerial.write(frame, length + 5);
}

static void SendMatrixUart(const struct_message &message) {
  SendMatrixUartPayload(reinterpret_cast<const uint8_t *>(&message), sizeof(message));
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

void RepeaterSender::begin()
{
  MatrixSerial.begin(115200, SERIAL_8N1, 16, 17);
  ESP_LOGI(REPEATER_SND_TAG, "Matrix UART started: RX=16 TX=17");

  Preferences networkpreferences;
  networkpreferences.begin("credentials", false);
  m_message.piste_ID = networkpreferences.getInt("pisteNr", 500);
  networkpreferences.end();
  TaskHandle_t matrixNamesTaskHandle = nullptr;
  if (xTaskCreatePinnedToCore(MatrixNamesTask, "matrix_names", 6144, this, 1,
                              &matrixNamesTaskHandle, 0) != pdPASS) {
    ESP_LOGE(REPEATER_SND_TAG, "Could not start matrix name task");
  } else {
    TaskDiagnostics::Register(matrixNamesTaskHandle, "matrix_names");
  }

    // Init ESP-NOW
  if (esp_now_init() != ESP_OK) {
    ESP_LOGE(REPEATER_SND_TAG, "%s","Error initializing ESP-NOW");
    return;
  }

  // Once ESPNow is successfully Init, we will register for Send CB to
  // get the status of Trasnmitted packet
  esp_now_register_send_cb(OnDataSentMaster);

  uint8_t primary;
  wifi_second_chan_t second;
  esp_wifi_get_channel(&primary, &second);
  peerInfo.channel = primary;
  peerInfo.ifidx = WIFI_IF_AP;
  ESP_LOGI(REPEATER_SND_TAG, "Wifi channel: %d",peerInfo.channel);

  peerInfo.encrypt = false;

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

void RepeaterSender::SendMatrixEvent(uint32_t eventtype) {
  struct_message message = {};
  message.type = EVENT;
  message.event = eventtype;
  message.piste_ID = m_message.piste_ID;
  message.messagenumber = currentNewMessageCount++;
  SendMatrixUart(message);
}

void RepeaterSender::SendMatrixNames(const char *left, const char *right, uint8_t present) {
  MatrixNameMessage message = {};
  message.version = 1;
  message.present = present;
  message.pisteId = m_message.piste_ID;
  if (left) strncpy(message.left, left, sizeof(message.left) - 1);
  if (right) strncpy(message.right, right, sizeof(message.right) - 1);
  SendMatrixUartPayload(reinterpret_cast<const uint8_t *>(&message), sizeof(message));
}

void RepeaterSender::BroadcastHeartBeat()
{
  if(millis() < TimeToNextHeartbeat)
    return;
  TimeToNextHeartbeat = millis() + HeartPeriod;
  m_message.type = HEARTBEAT;
  m_message.event = m_HeartbeatCounter++;
  SendMatrixUart(m_message);
  esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
}

void RepeaterSender::update (FencingStateMachine *subject, uint32_t eventtype)
{
  const bool testLightEvent =
      (eventtype & MAIN_TYPE_MASK) == EVENT_TEST_LIGHTS;
  if (testLightEvent)
    eventtype = EVENT_LIGHTS | (eventtype & DATA_24BIT_MASK);
  // Send message via ESP-NOW
  m_message.messagenumber = currentNewMessageCount++;
  m_message.event = eventtype;
  m_message.type = EVENT;
  SendMatrixUart(m_message);
  //esp_err_t result = esp_now_send(m_receiverAddress, (uint8_t *) &m_message, sizeof(m_message));
  esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
  m_nextResendTime = 0;
  if(eventtype && MAIN_TYPE_MASK == EVENT_TIMER){
    if(eventtype && DATA_BYTE0_MASK)  // don't resend hundreths
      m_resendCount = 0;
      return;
  }
  if (testLightEvent)
    m_resendCount = 0;
  else if(eventtype && MAIN_TYPE_MASK == EVENT_LIGHTS)
    m_resendCount = 7;
  else
    m_resendCount = MESSAGE_REPETITION_FACTOR;
}

void RepeaterSender::RepeatLastMessage(){
  if(m_resendCount){
    if(millis() > m_nextResendTime){
      esp_err_t result = esp_now_send(m_broadcastAddress, (uint8_t *) &m_message, sizeof(m_message));
      SendMatrixUart(m_message);
      m_resendCount--;
      m_nextResendTime = millis() + m_ResendDelta[m_resendCount];
    }
  }
}
