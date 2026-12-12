// Copyright (c) Piet Wauters 2022 <piet.wauters@gmail.com>
#include "FencingStateMachine.h"
#include "AutoRef.h"
#include "AutoEpeeScoring.h"
#include "OvertimeOutcome.h"
#include "FlashWriteGuard.h"
#include "RTOSSettings.h"
#include "TaskDiagnostics.h"
#include "Opp2Handler.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include <Preferences.h>
#include <iostream>
static const char *FSM_TAG = "Fencing State Machine:";
// using namespace std;

#define FIGHTING_MINUTES 3
#define FIGHTING_SECONDS 0

#define BREAK_MINUTES 1
#define BREAK_SECONDS 0

#define ADDITIONAL_TIME_MINUTES 1
#define ADDITIONAL_TIME_SECONDS 0

#define TIME_TO_REARM 10000              // Time in milliseconds
#define IDLE_TIME_MS 1000 * 66 * 3       // 3 minute in milliseconds
#define TIME_TO_DEEP_SLEEP 1000 * 66 * 6 // 6 minutes in milliseconds

volatile SemaphoreHandle_t timerSemaphore_FSMPeriod;
void IRAM_ATTR onTimer_FSMPeriod() {
  // Give a semaphore that we can check in the loop
  xSemaphoreGiveFromISR(timerSemaphore_FSMPeriod, NULL);
}

TaskHandle_t StateMachineTask;
void StateMachineHandler(void *parameter) {
  FencingStateMachine &MyLocalStatemachine = FencingStateMachine::getInstance();
  TickType_t xLastWakeTime = xTaskGetTickCount();
  const TickType_t xInterval = pdMS_TO_TICKS(10); // 10 ms interval
  while (true) {
    vTaskDelayUntil(&xLastWakeTime, xInterval); // Maintains periodicity
    MyLocalStatemachine.DoStateMachineTick();
    MyLocalStatemachine.ProcessClockCommands();
    esp_task_wdt_reset();
  }
}

FencingStateMachine::FencingStateMachine(int hw_timer_nr, int tickPeriod) {
  m_ClockMutex = xSemaphoreCreateRecursiveMutex();
  m_ClockCommands = xQueueCreate(8, sizeof(QueuedClockCommand));
  configASSERT(m_ClockMutex && m_ClockCommands);
  uint8_t randomBytes[16];
  esp_fill_random(randomBytes, sizeof(randomBytes));
  for (size_t index = 0; index < sizeof(randomBytes); ++index)
    snprintf(m_ClockBootId + index * 2, 3, "%02x", randomBytes[index]);
  // ctor

  // Create semaphore to inform us when the timer has fired
  // Semaphore in Counting mode to allow some jitter if some tasks take a bit
  // longer than the FSMPeriod
  // timerSemaphore_FSMPeriod = xSemaphoreCreateCounting(10,0);
  //  Use 2nd timer of 4 (counted from zero). It seems timer0 is already in use
  //  (with a different scaler?) Set 8 divider for prescaler (see ESP32
  //  Technical Reference Manual for more info).
  // timer_FSMPeriod = timerBegin(1000);// set timer at 100Hz
  //  Attach onTimer function to our timer.
  //    timerAttachInterrupt(timer_FSMPeriod, &onTimer_FSMPeriod);
  // Set alarm to call onTimer function every x microsecond microseconds.
  // Repeat the alarm (third parameter)
  //    timerAlarm(timer_FSMPeriod, 10, true,0);
  // Start an alarm
  // timerAlarmEnable(timer_FSMPeriod);
  m_nrOfRounds = 3;
  ResetAll();
  m_Timer.SetTicksPeriod(tickPeriod);
  // m_Timer.SetDisplayResolution(100);
  m_low_prio_divider = m_low_prio_divider_init;
}

void FencingStateMachine::begin() {
  if (m_HasBegun)
    return;
  Preferences mypreferences;
  {
    FlashWriteGuard guard; // enable brownout detection while NVS may write
    mypreferences.begin("scoringdevice", false);
    m_MiniDE = mypreferences.getBool("SmallDE", false);
    mypreferences.end();
  } // guard destroyed here: brownout detection disabled again

  xTaskCreatePinnedToCore(StateMachineHandler,   /* Task function. */
                          "StateMachineHandler", /* String with name of task. */
                          STACK_STATE_MACHINE,   /* Stack size in bytes. */
                          NULL, /* Parameter passed as input of the task */
                          PRIORITY_STATE_MACHINE, /* Priority of the task. */
                          &StateMachineTask,      /* Task handle. */
                          CORE_STATE_MACHINE);
  esp_task_wdt_add(StateMachineTask);
  TaskDiagnostics::Register(StateMachineTask, "StateMachineHandler");
}
FencingStateMachine::~FencingStateMachine() {
  // dtor
}

bool FencingStateMachine::QueueClockCommand(RemoteClockCommand command,
                                           const char *bootId,
                                           const char *token, uint8_t periods,
                                           uint8_t testSide) {
  if (command == RemoteClockCommand::HALT) {
    __atomic_store_n(&m_RemoteHaltPending, true, __ATOMIC_SEQ_CST);
    return true;
  }
  QueuedClockCommand request = {};
  request.command = command;
  if (command == RemoteClockCommand::SET_PERIOD_COUNT &&
      !ClockControlProtocol::isPeriodCount(periods)) return false;
  request.periods = periods;
  request.testSide = testSide;
    if (command == RemoteClockCommand::START || command == RemoteClockCommand::PRIO_DRAW ||
      command == RemoteClockCommand::PRIO_CLEAR || command == RemoteClockCommand::P_CARD ||
      command == RemoteClockCommand::P_CARD_UNDO || command == RemoteClockCommand::UW2F_RESTORE ||
      command == RemoteClockCommand::UW2F_RESET || command == RemoteClockCommand::NEXT_PERIOD ||
      command == RemoteClockCommand::RESET || command == RemoteClockCommand::HIT_LIGHT_TEST) {
    if (!bootId || !token || strlen(bootId) != 32 || strlen(token) != 32)
      return false;
    memcpy(request.bootId, bootId, sizeof(request.bootId));
    memcpy(request.token, token, sizeof(request.token));
  }
  return xQueueSend(m_ClockCommands, &request, 0) == pdTRUE;
}

void FencingStateMachine::InvalidateClockStart() {
  ClockControlLock lock(m_ClockMutex);
  m_StartGate.invalidate();
  m_StartDisarmPending = true;
  ++m_StartRevision;
  InvalidatePriorityToken();
  InvalidateHitLightTestToken();
}

void FencingStateMachine::InvalidatePriorityToken() {
  ClockControlLock lock(m_ClockMutex);
  m_PriorityGate.invalidate();
  m_PriorityDisarmPending = true;
  ++m_PriorityRevision;
  InvalidateUW2FControlToken();
  InvalidatePeriodControlToken();
  InvalidateResetControlToken();
}

void FencingStateMachine::InvalidateResetControlToken() {
  ClockControlLock lock(m_ClockMutex);
  m_ResetControlGate.invalidate();
  m_ResetControlDisarmPending = true;
  ++m_ResetControlRevision;
}

void FencingStateMachine::RefreshResetControlToken() {
  if (!CanChangePriority()) {
    if (m_ResetControlGate.armed) InvalidateResetControlToken();
    return;
  }
  if (!m_ResetControlDisarmPending && !m_ResetControlGate.remaining(millis())) {
    uint8_t bytes[16];
    char token[33];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t index = 0; index < sizeof(bytes); ++index)
      snprintf(token + index * 2, 3, "%02x", bytes[index]);
    m_ResetControlGate.issue(token, millis());
    ++m_ResetControlRevision;
  }
}

void FencingStateMachine::GetResetControlReport(StartReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.bootId, m_ClockBootId, sizeof(report.bootId));
  memcpy(report.token, m_ResetControlGate.token, sizeof(report.token));
  report.ttlMs = m_ResetControlGate.remaining(millis());
  report.armed = !m_ResetControlDisarmPending && report.ttlMs && CanChangePriority() &&
      m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (!report.armed) report.ttlMs = 0;
  report.revision = m_ResetControlRevision;
}

void FencingStateMachine::MarkResetControlReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_ResetControlRevision) m_ResetControlDisarmPending = false;
}

void FencingStateMachine::InvalidateHitLightTestToken() {
  ClockControlLock lock(m_ClockMutex);
  m_HitLightTestGate.invalidate();
  m_HitLightTestDisarmPending = true;
  ++m_HitLightTestRevision;
}

bool FencingStateMachine::CanTestHitLights() {
  const OPP2::ApparatusState state = Opp2Handler::getInstance().getClockBoutState();
  const bool haltOrPause = state == OPP2::ApparatusState::HALT ||
      state == OPP2::ApparatusState::PAUSE;
  const bool hitLightsActive =
      (m_Lights & (MASK_RED | MASK_GREEN | MASK_WHITE_L | MASK_WHITE_R)) != 0;
  return ClockControlProtocol::canTestHitLights(
      haltOrPause, m_Timer.IsRunning(), m_UI_State == UNLOCKED,
      __atomic_load_n(&m_RemoteHaltPending, __ATOMIC_SEQ_CST), hitLightsActive);
}

void FencingStateMachine::RefreshHitLightTestToken() {
  const uint32_t lightRevision =
      __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (m_HitLightTestLightRevision != lightRevision) {
    if (m_HitLightTestGate.armed) InvalidateHitLightTestToken();
    m_HitLightTestLightRevision = lightRevision;
  }
  if (!CanTestHitLights()) {
    if (m_HitLightTestGate.armed) InvalidateHitLightTestToken();
    return;
  }
  if (!m_HitLightTestDisarmPending && !m_HitLightTestGate.remaining(millis())) {
    uint8_t bytes[16];
    char token[33];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t index = 0; index < sizeof(bytes); ++index)
      snprintf(token + index * 2, 3, "%02x", bytes[index]);
    m_HitLightTestGate.issue(token, millis());
    ++m_HitLightTestRevision;
  }
}

void FencingStateMachine::GetHitLightTestReport(StartReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.bootId, m_ClockBootId, sizeof(report.bootId));
  memcpy(report.token, m_HitLightTestGate.token, sizeof(report.token));
  report.ttlMs = m_HitLightTestGate.remaining(millis());
  report.armed = !m_HitLightTestDisarmPending && report.ttlMs &&
      CanTestHitLights() && m_HitLightTestLightRevision ==
          __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (!report.armed) report.ttlMs = 0;
  report.revision = m_HitLightTestRevision;
}

void FencingStateMachine::MarkHitLightTestReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_HitLightTestRevision) m_HitLightTestDisarmPending = false;
}

void FencingStateMachine::InvalidatePeriodControlToken() {
  ClockControlLock lock(m_ClockMutex);
  m_PeriodControlGate.invalidate();
  m_PeriodControlDisarmPending = true;
  ++m_PeriodControlRevision;
}

void FencingStateMachine::RefreshPeriodControlToken() {
  if (!CanChangePriority()) {
    if (m_PeriodControlGate.armed) InvalidatePeriodControlToken();
    return;
  }
  if (!m_PeriodControlDisarmPending && !m_PeriodControlGate.remaining(millis())) {
    uint8_t bytes[16];
    char token[33];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t index = 0; index < sizeof(bytes); ++index)
      snprintf(token + index * 2, 3, "%02x", bytes[index]);
    m_PeriodControlGate.issue(token, millis());
    ++m_PeriodControlRevision;
  }
}

void FencingStateMachine::GetPeriodControlReport(StartReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.bootId, m_ClockBootId, sizeof(report.bootId));
  memcpy(report.token, m_PeriodControlGate.token, sizeof(report.token));
  report.ttlMs = m_PeriodControlGate.remaining(millis());
  report.armed = !m_PeriodControlDisarmPending && report.ttlMs && CanChangePriority() &&
      m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (!report.armed) report.ttlMs = 0;
  report.revision = m_PeriodControlRevision;
}

void FencingStateMachine::MarkPeriodControlReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_PeriodControlRevision) m_PeriodControlDisarmPending = false;
}

void FencingStateMachine::InvalidateUW2FControlToken() {
  ClockControlLock lock(m_ClockMutex);
  m_UW2FControlGate.invalidate();
  m_PCardUndoHistory.invalidate();
  m_UW2FControlDisarmPending = true;
  ++m_UW2FControlRevision;
}

bool FencingStateMachine::CanControlUW2F() {
  if (!CanChangePriority() || m_UW2FTimer.IsRunning()) return false;
  const OPP2::SystemState state = Opp2Handler::getInstance().getStateCopy();
  if (state.apparatus_state.state != OPP2::ApparatusState::HALT &&
      state.apparatus_state.state != OPP2::ApparatusState::PAUSE) return false;
  return state.score.left.score == m_ScoreLeft &&
      state.score.right.score == m_ScoreRight &&
      state.uw2f.left.p_card == m_PCardLeft &&
      state.uw2f.right.p_card == m_PCardRight &&
      state.uw2f.time_ms / 1000 == static_cast<uint32_t>(m_UW2FTimer.GetIntermediateTime());
}

void FencingStateMachine::RefreshUW2FControlToken() {
  if (!CanControlUW2F()) {
    if (m_UW2FControlGate.armed) InvalidateUW2FControlToken();
    return;
  }
  if (!m_UW2FControlDisarmPending && !m_UW2FControlGate.remaining(millis())) {
    uint8_t bytes[16];
    char token[33];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t index = 0; index < sizeof(bytes); ++index)
      snprintf(token + index * 2, 3, "%02x", bytes[index]);
    m_UW2FControlGate.issue(token, millis());
    ++m_UW2FControlRevision;
  }
}

void FencingStateMachine::GetUW2FControlReport(StartReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.bootId, m_ClockBootId, sizeof(report.bootId));
  memcpy(report.token, m_UW2FControlGate.token, sizeof(report.token));
  report.ttlMs = m_UW2FControlGate.remaining(millis());
  report.armed = !m_UW2FControlDisarmPending && report.ttlMs && CanControlUW2F() &&
      m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (!report.armed) report.ttlMs = 0;
  report.revision = m_UW2FControlRevision;
}

void FencingStateMachine::MarkUW2FControlReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_UW2FControlRevision) m_UW2FControlDisarmPending = false;
}

bool FencingStateMachine::CanChangePriority() {
  const OPP2::ApparatusState state = Opp2Handler::getInstance().getClockBoutState();
  return ClockControlProtocol::canChangePriority(
      state == OPP2::ApparatusState::HALT || state == OPP2::ApparatusState::PAUSE,
      m_Timer.IsRunning(), m_UI_State == UNLOCKED,
      __atomic_load_n(&m_RemoteHaltPending, __ATOMIC_SEQ_CST));
}

void FencingStateMachine::RefreshPriorityToken() {
  if (!CanChangePriority()) {
    if (m_PriorityGate.armed) InvalidatePriorityToken();
    return;
  }
  if (!m_PriorityDisarmPending && !m_PriorityGate.remaining(millis())) {
    uint8_t bytes[16];
    char token[33];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t index = 0; index < sizeof(bytes); ++index)
      snprintf(token + index * 2, 3, "%02x", bytes[index]);
    m_PriorityGate.issue(token, millis());
    ++m_PriorityRevision;
  }
}

void FencingStateMachine::GetPriorityReport(PriorityReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.availability.bootId, m_ClockBootId, sizeof(report.availability.bootId));
  memcpy(report.availability.token, m_PriorityGate.token, sizeof(report.availability.token));
  report.availability.ttlMs = m_PriorityGate.remaining(millis());
  report.availability.armed = !m_PriorityDisarmPending && report.availability.ttlMs && CanChangePriority();
  if (!report.availability.armed) report.availability.ttlMs = 0;
  report.availability.revision = m_PriorityRevision;
  report.priority = m_Priority == PRIO_LEFT ? 'L' : m_Priority == PRIO_RIGHT ? 'R' : 'N';
}

void FencingStateMachine::MarkPriorityReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_PriorityRevision) m_PriorityDisarmPending = false;
}

bool FencingStateMachine::CanStartRemotely() {
  return ClockStartGate::eligible(
      Opp2Handler::getInstance().getClockBoutState() == OPP2::ApparatusState::HALT,
      m_UI_State == UNLOCKED, m_Timer.IsRunning(), m_Timerstate == MATCH_ENDED,
      m_Timer.GetMinutes() || m_Timer.GetSeconds() ||
          (m_Timer.GetHundredths() > 0 && m_Timer.GetHundredths() < 100),
      m_Lights & (MASK_RED | MASK_GREEN | MASK_WHITE_L | MASK_WHITE_R),
      __atomic_load_n(&m_RemoteHaltPending, __ATOMIC_SEQ_CST));
}

void FencingStateMachine::RefreshClockStart() {
  const uint32_t lightRevision =
      __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (m_StartLightRevision != lightRevision) {
    InvalidateClockStart();
    m_StartLightRevision = lightRevision;
  }
  if (!CanStartRemotely()) {
    if (m_StartGate.armed) InvalidateClockStart();
    return;
  }
  if (!m_StartDisarmPending && !m_StartGate.remaining(millis())) {
    uint8_t randomBytes[16];
    char token[33];
    esp_fill_random(randomBytes, sizeof(randomBytes));
    for (size_t index = 0; index < sizeof(randomBytes); ++index)
      snprintf(token + index * 2, 3, "%02x", randomBytes[index]);
    m_StartGate.issue(token, millis());
    ++m_StartRevision;
  }
}

void FencingStateMachine::GetStartReport(StartReport &report) {
  ClockControlLock lock(m_ClockMutex);
  memcpy(report.bootId, m_ClockBootId, sizeof(report.bootId));
  memcpy(report.token, m_StartGate.token, sizeof(report.token));
  report.ttlMs = m_StartGate.remaining(millis());
  report.armed = !m_StartDisarmPending && report.ttlMs != 0 && CanStartRemotely() &&
      m_StartLightRevision ==
          __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
  if (!report.armed) report.ttlMs = 0;
  report.revision = m_StartRevision;
}

void FencingStateMachine::MarkStartReported(uint32_t revision) {
  ClockControlLock lock(m_ClockMutex);
  if (revision == m_StartRevision) m_StartDisarmPending = false;
}

void FencingStateMachine::ProcessClockCommands() {
  if (!__atomic_load_n(&m_ClockControlReady, __ATOMIC_SEQ_CST)) return;
  ClockControlLock lock(m_ClockMutex);
  if (__atomic_exchange_n(&m_RemoteHaltPending, false, __ATOMIC_SEQ_CST)) {
    InvalidateClockStart();
    m_Timer.StopTimer();
    m_UW2FTimer.Stop();
    StateChanged(EVENT_TIMER_STATE);
  }
  QueuedClockCommand request;
  for (size_t count = 0; count < 8 &&
       xQueueReceive(m_ClockCommands, &request, 0) == pdTRUE; ++count) {
    if (request.command == RemoteClockCommand::BEGIN) {
      if (!m_Timer.IsRunning() &&
          Opp2Handler::getInstance().getClockBoutState() ==
              OPP2::ApparatusState::WAITING) {
        InvalidateClockStart();
        m_UI_State = UNLOCKED;
        Opp2Handler::getInstance().BeginRemoteBout();
      }
    } else if (request.command == RemoteClockCommand::SET_PERIOD_COUNT) {
      if (ClockControlProtocol::canSetPeriods(
              request.periods, m_Timer.IsRunning(), m_UI_State == UNLOCKED,
              Opp2Handler::getInstance().getClockBoutState() ==
                  OPP2::ApparatusState::ENDING)) {
        InvalidateClockStart();
        m_nrOfRounds = request.periods;
        m_currentRound = 1;
        StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
      } else {
        ESP_LOGW(FSM_TAG, "Period count ignored: invalid or ineligible");
      }
    } else if (request.command == RemoteClockCommand::PRIO_DRAW ||
               request.command == RemoteClockCommand::PRIO_CLEAR) {
      const bool draw = request.command == RemoteClockCommand::PRIO_DRAW;
        const bool eligible = ClockControlProtocol::canApplyPriority(
          request.command, CanChangePriority(), m_Priority != NO_PRIO);
      if (m_PriorityGate.consume(m_ClockBootId, request.bootId, request.token,
                                 millis(), eligible)) {
        InvalidateClockStart();
        m_Priority = draw ? ((esp_random() & 1U) ? PRIO_LEFT : PRIO_RIGHT) : NO_PRIO;
        StateChanged(EVENT_PRIO | (m_Priority == PRIO_LEFT ? 1 : m_Priority == PRIO_RIGHT ? 2 : 0));
      }
    } else if (request.command == RemoteClockCommand::NEXT_PERIOD) {
      const bool eligible = CanChangePriority() &&
          m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
      if (m_PeriodControlGate.consume(m_ClockBootId, request.bootId, request.token,
                                      millis(), eligible)) {
        InvalidateClockStart();
        update(static_cast<UDPIOHandler *>(nullptr), EVENT_UI_INPUT | UI_NEXT_PERIOD);
      }
    } else if (request.command == RemoteClockCommand::RESET) {
      const bool eligible = CanChangePriority() &&
          m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
      if (m_ResetControlGate.consume(m_ClockBootId, request.bootId, request.token,
                                     millis(), eligible)) {
        ResetAll();
        RequestPeriodClockReport(this, MakeTimerEvent());
        StateChanged(EVENT_PROTOCOL_RESET);
      } else {
        ESP_LOGW(FSM_TAG, "MQTT full reset ignored: stale or ineligible");
      }
    } else if (request.command == RemoteClockCommand::HIT_LIGHT_TEST) {
      const uint32_t lightRevision =
          __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
      const bool eligible = CanTestHitLights() &&
          lightRevision == m_HitLightTestLightRevision &&
          request.testSide >= 1 && request.testSide <= 3;
      if (m_HitLightTestGate.consume(m_ClockBootId, request.bootId, request.token,
                                     millis(), eligible)) {
        const uint32_t testLightMask = request.testSide == 1 ? MASK_RED :
            request.testSide == 2 ? MASK_GREEN : (MASK_RED | MASK_GREEN);
        m_HitLightTestExpiresAt = millis() + 1000;
        notify(EVENT_TEST_LIGHTS | testLightMask);
        InvalidateHitLightTestToken();
      } else {
        ESP_LOGW(FSM_TAG, "Hit-light test ignored: stale or ineligible");
      }
    } else if (request.command == RemoteClockCommand::P_CARD ||
               request.command == RemoteClockCommand::P_CARD_UNDO ||
               request.command == RemoteClockCommand::UW2F_RESTORE ||
               request.command == RemoteClockCommand::UW2F_RESET) {
      const PCardUndoHistory::Snapshot current = {
          m_ScoreLeft, m_ScoreRight, m_PCardLeft, m_PCardRight,
          m_UW2FTimer.GetStoppedTimeMillis()};
      const bool eligible = CanControlUW2F() &&
          m_StartLightRevision == __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST) &&
          (request.command != RemoteClockCommand::P_CARD_UNDO ||
           m_PCardUndoHistory.matches(current));
      if (m_UW2FControlGate.consume(m_ClockBootId, request.bootId, request.token,
                                    millis(), eligible)) {
        PCardUndoHistory::Snapshot previous = {};
        if (request.command == RemoteClockCommand::P_CARD_UNDO &&
            !m_PCardUndoHistory.consume(current, previous)) continue;
        InvalidateClockStart();
        if (request.command == RemoteClockCommand::UW2F_RESET) {
          m_UW2FTimer.Reset();
          m_UW2FSeconds = 0;
          StateChanged(EVENT_UW2F_TIMER);
        } else if (request.command == RemoteClockCommand::P_CARD_UNDO) {
          m_ScoreLeft = previous.scoreLeft;
          m_ScoreRight = previous.scoreRight;
          m_PCardLeft = previous.cardLeft;
          m_PCardRight = previous.cardRight;
          StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
          StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
          m_UW2FTimer.Seed(previous.timerMs);
          m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
          StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                       (m_UW2FSeconds % 60) << 8);
          StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
        } else {
          const uint32_t input = request.command == RemoteClockCommand::P_CARD ? UI_INPUT_P_CARD :
              UI_INPUT_RESTORE_UW2F_TIMER;
          update(static_cast<UDPIOHandler *>(nullptr), EVENT_UI_INPUT | input);
        }
      }
    } else if (request.command == RemoteClockCommand::START) {
      const bool eligible = CanStartRemotely() &&
          m_StartLightRevision ==
              __atomic_load_n(&m_ClockLightRevision, __ATOMIC_SEQ_CST);
      if (m_StartGate.consume(m_ClockBootId, request.bootId, request.token,
                              millis(), eligible)) {
        InvalidateClockStart();
        update(static_cast<UDPIOHandler *>(nullptr),
               EVENT_UI_INPUT | UI_INPUT_START_TIMER);
      } else {
        ESP_LOGW(FSM_TAG, "MQTT clock start ignored: stale or ineligible");
      }
    }
  }
  RefreshClockStart();
  RefreshPriorityToken();
  RefreshUW2FControlToken();
  RefreshPeriodControlToken();
  RefreshResetControlToken();
  RefreshHitLightTestToken();
}

void FencingStateMachine::update(MultiWeaponSensor *subject,
                                 uint32_t eventtype) {
  // SetMachineLights(subject->get_Lights());
  uint32_t maineventtype = eventtype & MAIN_TYPE_MASK;
  if (EVENT_LIGHTS == maineventtype)
    SetMachineLights(
        eventtype); // I'm doing an implicit type cast from uint32_t to uint8_t
  if (EVENT_WEAPON == maineventtype)
    SetMachineWeapon(subject->GetActualWeapon());
}

void FencingStateMachine::SetStudentCounterMode(bool enabled) {
  if (enabled)
    m_AutoEpeeScoreMode = false;
  m_AutoEpeeExchangePending = false;
  m_AutoEpeePendingLights = 0;
  m_AutoEpeeHitLights = m_Lights & (MASK_RED | MASK_GREEN);
  m_StudentCounterMode = enabled;
  if (m_TheSensor)
    m_TheSensor->SetStudentCounterMode(enabled);
  if (enabled)
    AutoRef::getInstance().setEnabled(false);
  m_StudentHitsLeft = 0;
  m_StudentHitsRight = 0;
  m_StudentHitLights = m_Lights & (MASK_RED | MASK_GREEN);
  PublishStudentCounterState();
}

void FencingStateMachine::SetAutoEpeeScoreMode(bool enabled) {
  const bool nextMode = enabled && m_MachineWeapon == EPEE && !m_StudentCounterMode;
  if (nextMode == m_AutoEpeeScoreMode)
    return;

  m_AutoEpeeScoreMode = nextMode;
  m_AutoEpeeExchangePending = false;
  m_AutoEpeePendingLights = 0;
  m_AutoEpeeHitLights = m_Lights & (MASK_RED | MASK_GREEN);
  if (nextMode)
    AutoRef::getInstance().setEnabled(false);
  PublishStudentCounterState();
}

void FencingStateMachine::FinalizeOvertimeResult() {
  if (m_StudentCounterMode || m_Timer.IsRunning() || m_currentRound != 255 ||
      (m_Timerstate != ADDITIONAL_MINUTE && m_Timerstate != MATCH_ENDED))
    return;
  if (m_Timerstate == ADDITIONAL_MINUTE && m_ScoreLeft == m_ScoreRight)
    return;
  m_OvertimeResult = resolveOvertimeWinner(m_ScoreLeft, m_ScoreRight, m_Priority);
  StateChanged(EVENT_OVERTIME_RESULT | m_OvertimeResult);
}

void FencingStateMachine::PublishStudentCounterState() {
  uint32_t event = EVENT_MATRIX_STUDENT_COUNTER;
  if (m_StudentCounterMode)
    event |= MATRIX_STUDENT_COUNTER_MODE_MASK;
  if (m_AutoEpeeScoreMode)
    event |= MATRIX_AUTO_EPEE_SCORE_MODE_MASK;
  event |= static_cast<uint32_t>(m_StudentHitsLeft) &
           MATRIX_STUDENT_COUNTER_SIDE_MASK;
  event |= (static_cast<uint32_t>(m_StudentHitsRight) &
            MATRIX_STUDENT_COUNTER_SIDE_MASK)
           << 10;
  RepeaterSender::getInstance().SendMatrixEvent(event);
}

void FencingStateMachine::update(CyranoHandler *subject,
                                 const std::string &eventtype) {

  EFP1Message input(eventtype.c_str());
  ProcessDisplayMessage(input);
}

void FencingStateMachine::ProcessSpecialSetting(uint32_t eventtype) {
  uint32_t event_data = eventtype & SPECIAL_SETTING_DATA_MASK;
  uint32_t eventsubtype = eventtype & SPECIAL_SETTING_SUBTYPE_MASK;
  if (UI_SET_PISTE_NR == eventsubtype) {
    Preferences networkpreferences;
    FlashWriteGuard
        guard; // enable brownout detection while writing piste number
    networkpreferences.begin("credentials", false);
    networkpreferences.putInt("U", event_data);
    networkpreferences.end();
  }
}

void FencingStateMachine::TransmitFullStateToDisplay(
    RepeaterSender *TheRepeater) {

  TheRepeater->update(this, EVENT_OVERTIME_RESULT | m_OvertimeResult);
  // StateChanged(EVENT_LIGHTS | m_Lights);   // Wrong, this will cause
  // everything to transmit
  TheRepeater->update(this, EVENT_LIGHTS | m_Lights);
  m_low_prio_divider--;
  if (!m_low_prio_divider) {
    m_low_prio_divider = m_low_prio_divider_init;

  } else
    return;
  yield();
  if (m_Timer.IsRunning())
    return;

  TheRepeater->update(this, EVENT_SCORE_LEFT | m_ScoreLeft);

  TheRepeater->update(this, m_YellowCardLeft | EVENT_YELLOW_CARD_LEFT);

  TheRepeater->update(this, m_RedCardLeft | EVENT_RED_CARD_LEFT);

  TheRepeater->update(this, EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
  yield();

  TheRepeater->update(this, EVENT_SCORE_RIGHT | m_ScoreRight);

  TheRepeater->update(this, m_YellowCardRight | EVENT_YELLOW_CARD_RIGHT);

  TheRepeater->update(this, m_RedCardRight | EVENT_RED_CARD_RIGHT);
  yield();

  TheRepeater->update(this, EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);

  TheRepeater->update(this, MakeTimerEvent());

  // TheRepeater->update(this,EVENT_UW2F_TIMER | (m_UW2FSeconds/60)<<16 |
  // (m_UW2FSeconds%60)<<8);
}

void FencingStateMachine::update(CyranoHandler *subject, uint32_t eventtype) {
  ClockControlLock lock(m_ClockMutex);
  InvalidateClockStart();
  if (EVENT_CYRANO_STATE_LOCKED == eventtype) {
    m_UI_State = LOCKED;
    return;
  }
  if (EVENT_CYRANO_STATE_UNLOCKED == eventtype) {
    m_UI_State = UNLOCKED;
  }
}

void FencingStateMachine::update(UDPIOHandler *subject, uint32_t eventtype) {
  ClockControlLock lock(m_ClockMutex);
  InvalidateClockStart();
  uint32_t event_data = eventtype & UI_SUB_TYPE_MASK;

  uint32_t maineventtype = eventtype & MAIN_TYPE_MASK;
  uint32_t card_event;
  m_IsConnectedToRemote = true;
  Serial.printf("[FSM] UI event=0x%08lx state=%d running=%d\n",
                static_cast<unsigned long>(eventtype), static_cast<int>(m_UI_State),
                m_Timer.IsRunning() ? 1 : 0);
  if (EVENT_UI_INPUT_SPECIAL_SETTINGS == maineventtype)
    ProcessSpecialSetting(eventtype);
  if (m_UI_State == LOCKED) {
    // Limit UI reactions
    if (UI_INPUT_RESET == event_data)
      ResetAll();
    // I should probably check the rounds settings as well
    return;
  }
  if (EVENT_UI_INPUT != maineventtype)
    return;

  if (m_Timer.IsRunning()) {
    if (UI_INPUT_TOGGLE_TIMER == event_data) {
      event_data = UI_INPUT_STOP_TIMER;
    }
    if (UI_INPUT_STOP_TIMER !=
        event_data) // Ignore all buttons except stop timer
      return;
  } else {
    if (UI_INPUT_TOGGLE_TIMER == event_data) {
      event_data = UI_INPUT_START_TIMER;
    }
  }

  uint8_t val = (eventtype & 0x0000ff00) >> 8;
  switch (eventtype & 0x000000ff) {

  case UI_SET_MINUTES:
    m_Timer.SetMinutes(val);
    if ((m_Timer.GetMinutes() > 0 || m_Timer.GetSeconds() > 0) &&
        m_Timerstate == MATCH_ENDED) {
      m_Timerstate = FIGHTING;
    }
    StateChanged(MakeTimerEvent());
    RequestPeriodClockReport(this, MakeTimerEvent());

    break;

  case UI_SET_SECONDS:
    m_Timer.SetSeconds(val);
    if ((m_Timer.GetMinutes() > 0 || m_Timer.GetSeconds() > 0) &&
        m_Timerstate == MATCH_ENDED) {
      m_Timerstate = FIGHTING;
    }

    StateChanged(MakeTimerEvent());
    RequestPeriodClockReport(this, MakeTimerEvent());
    break;

  case UI_SET_HUNDREDS:
    m_Timer.SetHundredths(val);

    StateChanged(MakeTimerEvent());
    break;
  }

  switch (event_data) {

  case UI_INPUT_START_TIMER:
    if (m_Timerstate != MATCH_ENDED) {
      m_AutoEpeeExchangePending = false;
      m_AutoEpeePendingLights = 0;
      m_AutoEpeeHitLights = m_Lights & (MASK_RED | MASK_GREEN);
      m_Timer.StartTimer();
      StateChanged(EVENT_TIMER_STATE | 0x00000001);
      if ((FIGHTING == m_Timerstate) &&
          (m_nrOfRounds > 1)) // We only deal with unwillingness to fight in
                              // direct eleminiation and team events
      {
        if (m_Timer.GetMinutes() * 60 + m_Timer.GetSeconds() >
            60) // don't start a new period if there is less than a minute left
        {
          m_UW2FTimer.Start();
        } else {
          if (m_UW2FTimer.GetIntermediateTime() >
              0) // The timer had already been running without reset, so
                 // continue
          {
            m_UW2FTimer.Start();
          }
        }
      }
      if (m_TheSensor) {
        if (m_NoHitsAllowed) {
          m_TheSensor->AllowAllNewHits();
          m_NoHitsAllowed = false;
        }
      }
    }
    break;

  case UI_INPUT_STOP_TIMER:
    m_Timer.StopTimer();
    m_UW2FTimer.Stop();
    StateChanged(EVENT_TIMER_STATE);

    break;

  case UI_INPUT_RESET:
    ResetAll();

    break;

  case UI_INPUT_INCR_SCORE_LEFT:
    // m_ScoreLeft++;
    incrementScoreAndCheckForMinuteBreak(true);
    StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
    break;

  case UI_INPUT_INCR_SCORE_RIGHT:
    // m_ScoreRight++;
    incrementScoreAndCheckForMinuteBreak(false);
    StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
    break;

  case UI_INPUT_DECR_SCORE_LEFT:
    if (m_ScoreLeft) {
      m_ScoreLeft--;
      StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
    }
    break;

  case UI_INPUT_DECR_SCORE_RIGHT:
    if (m_ScoreRight) {
      m_ScoreRight--;
      StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
    }
    break;

  case UI_INPUT_PRIO:
    if (m_Priority != NO_PRIO) {
      m_Priority = NO_PRIO;

      StateChanged(EVENT_PRIO);
    } else {
      uint32_t rnd = millis();
      if (rnd & 1) {
        m_Priority = PRIO_LEFT;

        StateChanged(EVENT_PRIO | 1);
      }

      else {
        m_Priority = PRIO_RIGHT;

        StateChanged(EVENT_PRIO | 2);
      }
    }

    break;

  case UI_INPUT_ROUND:

    switch (m_nrOfRounds) {
    case 1:
      if (m_MiniDE) {
        m_nrOfRounds = 2;
      } else {
        m_nrOfRounds = 3;
      }
      break;
    case 2:
      m_nrOfRounds = 3;
      break;

    case 3:
      m_nrOfRounds = 9;
      break;

    default:
      m_nrOfRounds = 1;
      break;
    }
    m_currentRound = 1;

    StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);

    break;

  case UI_NEXT_PERIOD:
    SetNextTimerStateAndRoundAndNewTimeOnTimerZero();
    StateChanged(EVENT_TIMER_STATE);
    StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
    StateChanged(MakeTimerEvent());
    break;

  case UI_INPUT_YELLOW_CARD_LEFT:
    if (m_RedCardLeft == 0) {
      m_YellowCardLeft = 1;
      card_event = m_YellowCardLeft | EVENT_YELLOW_CARD_LEFT;
      StateChanged(card_event);
    }

    break;

  case UI_INPUT_YELLOW_CARD_RIGHT:
    if (m_RedCardRight == 0) {
      m_YellowCardRight = 1;
      card_event = m_YellowCardRight | EVENT_YELLOW_CARD_RIGHT;
      StateChanged(card_event);
    }

    break;

  case UI_INPUT_RED_CARD_LEFT:
    m_RedCardLeft++;
    card_event = m_RedCardLeft | EVENT_RED_CARD_LEFT;
    StateChanged(card_event);
    m_UW2FTimer.Reset();
    m_UW2FSeconds = 0;
    StateChanged(EVENT_UW2F_TIMER);
    // m_ScoreRight++;
    incrementScoreAndCheckForMinuteBreak(false);
    StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
    break;

  case UI_INPUT_RED_CARD_RIGHT:
    m_RedCardRight++;
    card_event = m_RedCardRight | EVENT_RED_CARD_RIGHT;
    StateChanged(card_event);
    m_UW2FTimer.Reset();
    m_UW2FSeconds = 0;
    StateChanged(EVENT_UW2F_TIMER);
    // m_ScoreLeft++;
    incrementScoreAndCheckForMinuteBreak(true);
    ;
    StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
    break;

  case UI_INPUT_BLACK_CARD_LEFT:
    m_BlackCardLeft = 1;
    card_event = m_BlackCardLeft | EVENT_BLACK_CARD_LEFT;
    StateChanged(card_event);

    break;

  case UI_INPUT_BLACK_CARD_RIGHT:
    m_BlackCardRight = 1;
    card_event = m_BlackCardRight | EVENT_BLACK_CARD_RIGHT;
    StateChanged(card_event);

    break;

  case UI_INPUT_YELLOW_CARD_LEFT_DECR:
    if (m_YellowCardLeft == 1) {
      m_YellowCardLeft = 0;
      card_event = m_YellowCardLeft | EVENT_YELLOW_CARD_LEFT;
      StateChanged(card_event);
    }

    break;

  case UI_INPUT_YELLOW_CARD_RIGHT_DECR:
    if (m_YellowCardRight == 1) {
      m_YellowCardRight = 0;
      card_event = m_YellowCardRight | EVENT_YELLOW_CARD_RIGHT;
      StateChanged(card_event);
    }

    break;

  case UI_INPUT_RED_CARD_LEFT_DECR:
    if (m_RedCardLeft) {
      m_RedCardLeft--;
      card_event = m_RedCardLeft | EVENT_RED_CARD_LEFT;
      StateChanged(card_event);
      // m_UW2FTimer.Reset();
      // StateChanged(EVENT_UW2F_TIMER);
      m_ScoreRight--;
      StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
    }

    break;

  case UI_INPUT_RED_CARD_RIGHT_DECR:
    if (m_RedCardRight) {
      m_RedCardRight--;
      card_event = m_RedCardRight | EVENT_RED_CARD_RIGHT;
      StateChanged(card_event);
      // m_UW2FTimer.Reset();
      // StateChanged(EVENT_UW2F_TIMER);
      m_ScoreLeft--;
      StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
    }

    break;

  case UI_INPUT_BLACK_CARD_LEFT_DECR:
    m_BlackCardLeft = 0;
    card_event = m_BlackCardLeft | EVENT_BLACK_CARD_LEFT;
    StateChanged(card_event);

    break;

  case UI_INPUT_BLACK_CARD_RIGHT_DECR:
    m_BlackCardRight = 0;
    card_event = m_BlackCardRight | EVENT_BLACK_CARD_RIGHT;
    StateChanged(card_event);

    break;

  case UI_INPUT_P_CARD: {
    const PCardUndoHistory::Snapshot before = {
      m_ScoreLeft, m_ScoreRight, m_PCardLeft, m_PCardRight,
      m_UW2FTimer.GetStoppedTimeMillis()};
    const bool uw2fStopped = !m_UW2FTimer.IsRunning();
    const uint32_t startRevision = m_StartRevision;
    ProcessUW2F();
    StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
    m_UW2FTimer.Reset();
    StateChanged(EVENT_UW2F_TIMER);
    if (uw2fStopped && startRevision == m_StartRevision) {
      const PCardUndoHistory::Snapshot after = {
          m_ScoreLeft, m_ScoreRight, m_PCardLeft, m_PCardRight,
          m_UW2FTimer.GetStoppedTimeMillis()};
      m_PCardUndoHistory.record(before, after);
    }
    break;
  }

  case UI_INPUT_P_CARD_UNDO:
    ProcessUW2FUndo();
    StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);

    break;

  case UI_INPUT_AUTOREF:
    if (!m_StudentCounterMode)
      AutoRef::getInstance().activate(true);
    break;

  case UI_INPUT_BLACK_PCARD_LEFT:
    if (m_PCardLeft == 2) {
      m_PCardLeft += 2;
      StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
    }
    break;

  case UI_INPUT_BLACK_PCARD_RIGHT:
    if (m_PCardRight == 2) {
      m_PCardRight += 2;
      StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
    }
    break;

  case UI_INPUT_BLACK_PCARD_LEFT_DECR:

    if (m_PCardLeft == 4) {
      m_PCardLeft = 2;
      StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
    }
    break;

  case UI_INPUT_BLACK_PCARD_RIGHT_DECR:
    if (m_PCardRight == 4) {
      m_PCardRight = 2;
      StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
    }
    break;

  case UI_INPUT_BUZZ:
    StateChanged(EVENT_TOGGLE_BUZZER);
    break;

  case UI_INPUT_RESTORE_UW2F_TIMER:

    m_UW2FTimer.RestorePreviousState();
    m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
    StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                 (m_UW2FSeconds % 60) << 8);

    break;

  case UI_CYCLE_BRIGHTNESS:
    StateChanged(eventtype);
    break;

  case UI_INPUT_CYCLE_WEAPON:

    if (m_StudentCounterMode) {
      SetStudentCounterMode(false);
      m_MachineWeapon = UNKNOWN;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_UNKNOWN);
      m_TheSensor->SetActualWeapon(EPEE);
      m_TheSensor->Setweapon_detection_mode(AUTO);
      break;
    }

    switch (m_MachineWeapon) {
    case SABRE:
      m_MachineWeapon = FOIL;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_FOIL);
      m_TheSensor->SetActualWeapon(FOIL);
      m_TheSensor->Setweapon_detection_mode(MANUAL);
      break;

    case FOIL:
      m_MachineWeapon = EPEE;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_EPEE);
      m_TheSensor->SetActualWeapon(EPEE);
      m_TheSensor->Setweapon_detection_mode(MANUAL);

      break;

    case EPEE:
      if (m_AutoEpeeScoreMode)
        SetStudentCounterMode(true);
      else
        SetAutoEpeeScoreMode(true);
      break;

    case UNKNOWN:
      m_MachineWeapon = SABRE;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_SABRE);
      m_TheSensor->SetActualWeapon(SABRE);
      m_TheSensor->Setweapon_detection_mode(MANUAL);

      break;

    default:
      m_MachineWeapon = EPEE;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_EPEE);
      m_TheSensor->SetActualWeapon(EPEE);
      m_TheSensor->Setweapon_detection_mode(AUTO);
    }

    break;
  }
}

// New Rule after FIE Congress 26/11/2022
void FencingStateMachine::ProcessUW2F() {

  if (m_PCardLeft == 2) {
    m_PCardRight += 2;
    m_PCardLeft += 2;
    return;
  }
  if (m_PCardLeft < 2) {
    m_PCardLeft = 2;
    incrementScoreAndCheckForMinuteBreak(false);
    StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
  }

  if (m_PCardRight < 2) {
    m_PCardRight = 2;
    incrementScoreAndCheckForMinuteBreak(true);
    StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
  }
}

void FencingStateMachine::ProcessUW2FUndo() {
  if (m_PCardLeft == 0) { // in this case also m_PCardRight = 0 -> noting to do
    return;
  }

  if (m_PCardLeft == 1) { // in this case also m_PCardRight = 1 -> just remove
                          // the cards, no score change needed
    m_PCardLeft = 0;
    m_PCardRight = 0;
    m_UW2FTimer.RestorePreviousState();
    m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
    StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                 (m_UW2FSeconds % 60) << 8);
    return;
  }

  if ((m_PCardLeft == 2) &&
      (m_PCardRight == 2)) { // Undo the first red P-card and its score.
    m_PCardLeft = 0;
    m_PCardRight = 0;
    if (m_ScoreRight > 0)
      m_ScoreRight--;
    if (m_ScoreLeft > 0)
      m_ScoreLeft--;
    StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
    StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
    m_UW2FTimer.RestorePreviousState();
    m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
    StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                 (m_UW2FSeconds % 60) << 8);
    return;
  }
  if ((m_PCardLeft == 4) &&
      (m_PCardRight == 4)) { //-> show yellow cards and change the score
    m_PCardLeft = 2;
    m_PCardRight = 2;

    m_UW2FTimer.RestorePreviousState();
    m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
    StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                 (m_UW2FSeconds % 60) << 8);
    return;
  }
}

uint32_t FencingStateMachine::MakeTimerEvent() {
  uint32_t temp = (m_Timer.GetMinutes() << 16 | m_Timer.GetSeconds() << 8 |
                   m_Timer.GetHundredths());

  temp |= EVENT_TIMER;
  return temp;
}
void FencingStateMachine::ClearAllCards(bool bIncludePCards) {
  m_YellowCardLeft = 0;
  m_YellowCardRight = 0;
  m_RedCardLeft = 0;
  m_RedCardRight = 0;
  m_BlackCardLeft = 0;
  m_BlackCardRight = 0;
  if (bIncludePCards) {
    m_YellowPCardLeft = 0;
    m_YellowPCardRight = 0;
    m_RedPCardLeft = 0;
    m_RedPCardRight = 0;
    m_BlackPCardLeft = 0;
    m_BlackPCardRight = 0;
    m_PCardLeft = 0;
    m_PCardRight = 0;
    StateChanged(EVENT_P_CARD);
  }
  StateChanged(EVENT_YELLOW_CARD_RIGHT);
  StateChanged(EVENT_RED_CARD_RIGHT);
  StateChanged(EVENT_BLACK_CARD_RIGHT);
  StateChanged(EVENT_YELLOW_CARD_LEFT);
  StateChanged(EVENT_RED_CARD_LEFT);
  StateChanged(EVENT_BLACK_CARD_LEFT);
}
void FencingStateMachine::ResetAll() {
  ClockControlLock lock(m_ClockMutex);
  InvalidateClockStart();
  m_OvertimeResult = OVERTIME_RESULT_CLEAR;
  StateChanged(EVENT_OVERTIME_RESULT | m_OvertimeResult);
  m_StudentHitsLeft = 0;
  m_StudentHitsRight = 0;
  m_StudentHitLights = 0;
  m_AutoEpeeExchangePending = false;
  m_AutoEpeePendingLights = 0;
  m_AutoEpeeHitLights = m_Lights & (MASK_RED | MASK_GREEN);
  if (m_StudentCounterMode)
    PublishStudentCounterState();
  m_Timer.StopTimer();
  m_UW2FTimer.Stop();
  m_UW2FTimer.Reset();
  StateChanged(EVENT_TIMER_STATE);
  StateChanged(EVENT_UW2F_TIMER);
  m_Timer.SetMinutes(FIGHTING_MINUTES);
  m_Timer.SetSeconds(FIGHTING_SECONDS);
  m_Timerstate = FIGHTING;
  StateChanged(MakeTimerEvent());
  m_currentRound = 1;
  // m_nrOfRounds = 1;   // a "simple reset should not change the nr of rounds"
  m_Priority = NO_PRIO;
  ClearAllCards();
  m_ScoreLeft = 0;
  m_ScoreRight = 0;

  // StateChanged(EVENT_LIGHTS | m_Lights);
  StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
  StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
  StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
  StateChanged(EVENT_PRIO);
  StateChanged(EVENT_RED_CARD_RIGHT);
  StateChanged(EVENT_YELLOW_CARD_RIGHT);
  StateChanged(EVENT_RED_CARD_LEFT);
  StateChanged(EVENT_YELLOW_CARD_LEFT);
  StateChanged(EVENT_P_CARD);

  if (m_TheSensor) {
    m_TheSensor->AllowAllNewHits();
    m_NoHitsAllowed = false;
  }
}

bool FencingStateMachine::ShouldBlockHitsOnTimerZero() {
  switch (m_Timerstate) {
  case FIGHTING:
  case ADDITIONAL_MINUTE:
    return true;
    break;

  default:
    return false;
  }
}
// enum TimerState_t{FIGHTING, BREAK, INJURY, ADDITIONAL_MINUTE, UNDEFINED};

void FencingStateMachine::SetNextTimerStateAndRoundAndNewTimeOnTimerZero() {
  const TimerState_t previousState = m_Timerstate;
  const int previousRound = m_currentRound;
  const uint32_t previousTimer = MakeTimerEvent();
  switch (m_Timerstate) {
  case FIGHTING:
    if (m_currentRound < m_nrOfRounds) {
      if (9 != m_nrOfRounds) {
        m_Timerstate = BREAK;
        m_Timer.SetMinutes(BREAK_MINUTES);
        m_Timer.SetSeconds(BREAK_SECONDS);
        m_UW2FTimer.Reset();
        m_UW2FSeconds = 0;
        StateChanged(EVENT_UW2F_TIMER);
      } else {
        m_Timer.SetMinutes(FIGHTING_MINUTES);
        m_Timer.SetSeconds(FIGHTING_SECONDS);
        m_UW2FTimer.Reset();
        m_UW2FSeconds = 0;
        StateChanged(EVENT_UW2F_TIMER);
        ClearAllCards(false);
        m_currentRound++;
      }
    } else {
      if (m_ScoreLeft == m_ScoreRight) {
        m_Timerstate = ADDITIONAL_MINUTE;
        m_Timer.SetMinutes(ADDITIONAL_TIME_MINUTES);
        m_Timer.SetSeconds(ADDITIONAL_TIME_SECONDS);
        m_currentRound = 255;
        StateChanged(MakeTimerEvent());
        m_UW2FTimer.Reset();
        m_UW2FSeconds = 0;
        StateChanged(EVENT_UW2F_TIMER);

        // here I could add the automatic priority determination
      } else {
        m_Timerstate = MATCH_ENDED;
      }
    }
    break;

  case BREAK:
    m_Timerstate = FIGHTING;
    m_Timer.SetMinutes(FIGHTING_MINUTES);
    m_Timer.SetSeconds(FIGHTING_SECONDS);
    m_UW2FTimer.Reset();
    m_UW2FSeconds = 0;
    StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                 (m_UW2FSeconds % 60) << 8);

    if (m_currentRound < m_nrOfRounds)
      m_currentRound++;
    break;

  case ADDITIONAL_MINUTE:
    m_Timerstate = MATCH_ENDED;
    break;

  default: // keep state unchanged
    break;
  }
  const uint32_t currentTimer = MakeTimerEvent();
  if (previousState != m_Timerstate || previousRound != m_currentRound ||
      previousTimer != currentTimer)
    RequestPeriodClockReport(this, currentTimer);
}

// As a minimum we should perform a timer tick
char ChronoString[32];
int RestartTimerTime;
void FencingStateMachine::DoStateMachineTick() {
  ClockControlLock lock(m_ClockMutex);
  bool idle = true;
  const bool timerRunningAtTickStart = m_Timer.IsRunning();
  if (m_HitLightTestExpiresAt &&
      static_cast<int32_t>(millis() - m_HitLightTestExpiresAt) >= 0) {
    m_HitLightTestExpiresAt = 0;
    notify(EVENT_TEST_LIGHTS | m_Lights);
  }
  // while (!xSemaphoreTake(timerSemaphore_FSMPeriod, 1 / (portTICK_PERIOD_MS))
  // == pdTRUE); // check with 1 ms timeout
  // while(xSemaphoreTake(timerSemaphore_FSMPeriod, 0) == pdTRUE)
  {
    if (m_NoHitsAllowed) {
      if (millis() > m_timeToRearm) {
        m_TheSensor->AllowAllNewHits();
        m_NoHitsAllowed = false;
      }
    }
    if (m_Timer.DoTick()) {
      // So something interesting because the timer changed
      m_Timer.GetFormattedStringTime(ChronoString, 1, 1);
      idle = false;
      if (m_GlobalIdle) {
        StateChanged(EVENT_IDLE | EVENT_GO_OUT_OF_IDLE);
        m_GlobalIdle = false;
      }
      m_LastLightEventTime = millis();
      if (m_Timer.ReachedZero()) {
        const bool overtimeExpired = m_Timerstate == ADDITIONAL_MINUTE;
        if (m_TheSensor) {
          if (ShouldBlockHitsOnTimerZero()) {
            m_TheSensor->BlockAllNewHits();
            m_NoHitsAllowed = true;
            m_timeToRearm = millis() + TIME_TO_REARM;
          }
        }
        // we should do something to send only an event on change;
        m_Timer.StopTimer();
        m_UW2FTimer.Stop();
        StateChanged(EVENT_TIMER_STATE);
        StateChanged(MakeTimerEvent());
        SetNextTimerStateAndRoundAndNewTimeOnTimerZero();
        StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
        if (overtimeExpired && !m_StudentCounterMode) {
          m_OvertimeResult = resolveOvertimeWinner(m_ScoreLeft, m_ScoreRight, m_Priority);
          StateChanged(EVENT_OVERTIME_RESULT | m_OvertimeResult);
        }
      }

      StateChanged(MakeTimerEvent());
    }
  }
  if (m_UW2FTimer.IsRunning()) {
    if (m_UW2FSeconds != m_UW2FTimer.GetIntermediateTime()) {
      m_UW2FSeconds = m_UW2FTimer.GetIntermediateTime();
      StateChanged(EVENT_UW2F_TIMER | (m_UW2FSeconds / 60) << 16 |
                   (m_UW2FSeconds % 60) << 8);
    }
  }

  if (m_LightsChanged) {
    m_LightsChanged = false;
    idle = false;
    if (m_GlobalIdle) {
      StateChanged(EVENT_IDLE | EVENT_GO_OUT_OF_IDLE);
      m_GlobalIdle = false;
    }
    m_LastLightEventTime = millis();
    const uint32_t currentHitLights = m_Lights & (MASK_RED | MASK_GREEN);
    const uint8_t newHitSides = autoEpeeHitEdges(currentHitLights, m_AutoEpeeHitLights);
    m_AutoEpeeHitLights = currentHitLights;
    const bool autoEpeeActive = m_AutoEpeeScoreMode && !m_StudentCounterMode &&
                                m_MachineWeapon == EPEE &&
                                !AutoRef::getInstance().isEnabled();
    if (!autoEpeeActive) {
      m_AutoEpeeExchangePending = false;
      m_AutoEpeePendingLights = 0;
    } else {
      if (!m_AutoEpeeExchangePending &&
          autoEpeeCanStartExchange(newHitSides, timerRunningAtTickStart,
                                   m_AutoEpeeScoreMode,
                                   m_MachineWeapon == EPEE,
                                   m_StudentCounterMode,
                                   AutoRef::getInstance().isEnabled())) {
        m_AutoEpeeExchangePending = true;
        m_AutoEpeePendingLights = 0;
      }
      if (m_AutoEpeeExchangePending) {
        m_AutoEpeePendingLights |= currentHitLights;
        if (currentHitLights == 0) {
          const uint8_t awardSides = autoEpeeAwardSides(
              m_AutoEpeePendingLights,
              m_Timerstate == ADDITIONAL_MINUTE,
              m_ScoreLeft, m_ScoreRight, get_max_score());
          m_AutoEpeeExchangePending = false;
          m_AutoEpeePendingLights = 0;
          if (awardSides & 1) {
            const unsigned int previousScore = m_ScoreLeft;
            incrementScoreAndCheckForMinuteBreak(true);
            if (m_ScoreLeft != previousScore)
              StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
          }
          if (awardSides & 2) {
            const unsigned int previousScore = m_ScoreRight;
            incrementScoreAndCheckForMinuteBreak(false);
            if (m_ScoreRight != previousScore)
              StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
          }
        }
      }
    }
    if ((FIGHTING == m_Timerstate) || (ADDITIONAL_MINUTE == m_Timerstate)) {
      if (GetRed() || GetGreen()) {
        if (m_Timer.IsRunning()) {
          m_UW2FTimer.Reset();
          StateChanged(EVENT_UW2F_TIMER);
        }
        m_Timer.StopTimer();
        StateChanged(EVENT_TIMER_STATE);

        // Make sure you show the the score for a bit longer than normal
      }
      if (m_MachineWeapon == FOIL) {
        if (GetWhiteL() || GetWhiteR()) {
          if (m_Timer.IsRunning()) {
            m_UW2FTimer.Reset();
            StateChanged(EVENT_UW2F_TIMER);
          }
          m_Timer.StopTimer();
          StateChanged(EVENT_TIMER_STATE);
        }
      }
    }
    if (m_StudentCounterMode) {
      uint32_t hitLights = m_Lights & (MASK_RED | MASK_GREEN);
      uint32_t newHitLights = hitLights & ~m_StudentHitLights;
      bool counterChanged = false;
      if ((newHitLights & MASK_RED) && m_StudentHitsLeft < 1023) {
        ++m_StudentHitsLeft;
        counterChanged = true;
      }
      if ((newHitLights & MASK_GREEN) && m_StudentHitsRight < 1023) {
        ++m_StudentHitsRight;
        counterChanged = true;
      }
      m_StudentHitLights = hitLights;
      if (counterChanged)
        PublishStudentCounterState();
    } else {
      m_StudentHitLights = m_Lights & (MASK_RED | MASK_GREEN);
    }
    StateChanged(EVENT_LIGHTS | m_Lights);

  } else {
    if (!m_GlobalIdle) {
      if (EPEE == m_MachineWeapon) {
        if (m_LastLightEventTime + IDLE_TIME_MS < millis()) {
          // StateChanged(EVENT_IDLE | EVENT_GO_INTO_IDLE);
          m_GlobalIdle = true;
        }
      }
    } else {
      if (m_LastLightEventTime + IDLE_TIME_MS + TIME_TO_DEEP_SLEEP < millis()) {
        m_GoToSleep = true;
      }
    }
  }

  if (m_WeaponChanged) {
    m_WeaponChanged = false;
    idle = false;
    if (m_AutoEpeeScoreMode && m_MachineWeapon != EPEE)
      SetAutoEpeeScoreMode(false);
    switch (m_MachineWeapon) {
    case FOIL:
      StateChanged(EVENT_WEAPON | WEAPON_MASK_FOIL);
      break;

    case EPEE:
      StateChanged(EVENT_WEAPON | WEAPON_MASK_EPEE);
      break;

    case SABRE:
      StateChanged(EVENT_WEAPON | WEAPON_MASK_SABRE);
      break;

    default:
      StateChanged(EVENT_WEAPON | WEAPON_MASK_UNKNOWN);
    }
  }
}

#define emptystring ""
void FencingStateMachine::ProcessDisplayMessage(const EFP1Message &input) {
  ClockControlLock lock(m_ClockMutex);
  InvalidateClockStart();
  // I'm not sure this is a good idea, as Cyrano has no fiels for this

  m_UW2FTimer.Reset();
  StateChanged(EVENT_UW2F_TIMER);

  if (!EFP1FieldEmpty(input.Get(Start_time))) {
    // Do Something with input[Start_time];
  }

  if (!EFP1FieldEmpty(input.Get(StopWatch))) {
    // Do Something with input[StopWatch];
    uint8_t minutes = 3;
    uint8_t seconds = 0;
    sscanf(input.Get(StopWatch), "%d:%d", &minutes, &seconds);
    m_Timer.SetMinutes(minutes);
    m_Timer.SetSeconds(seconds);
    m_Timer.SetHundredths(0);

    StateChanged(MakeTimerEvent());
  }
  if (!EFP1FieldEmpty(input.Get(CompetitionType))) {
    // Do Something with input[CompetitionType];
    if (strcmp(input.Get(CompetitionType), "T") == 0) {
      m_nrOfRounds = 9;
    }
  }

  if (!EFP1FieldEmpty(input.Get(RoundNumber))) {
    // Do Something with input[RoundNumber];
    int temp;
    sscanf(input.Get(RoundNumber), "%d", &temp);
    if (temp == m_currentRound + 1) {
      SetNextTimerStateAndRoundAndNewTimeOnTimerZero();
      StateChanged(EVENT_TIMER_STATE);
      StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
    } else {
      m_currentRound = temp;
      StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
    }
  }
  if (!EFP1FieldEmpty(input.Get(Weapon))) {
    // Do Something with input[Weapon];
    m_TheSensor->Setweapon_detection_mode(MANUAL);
    if (strcmp(input.Get(Weapon), "F") == 0) {
      m_MachineWeapon = FOIL;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_FOIL);
      m_TheSensor->SetActualWeapon(FOIL);
    }
    if (strcmp(input.Get(Weapon), "E") == 0) {
      m_MachineWeapon = EPEE;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_EPEE);
      m_TheSensor->SetActualWeapon(EPEE);
    }
    if (strcmp(input.Get(Weapon), "S") == 0) {
      m_MachineWeapon = SABRE;
      StateChanged(EVENT_WEAPON | WEAPON_MASK_SABRE);
      m_TheSensor->SetActualWeapon(SABRE);
    }
  }

  if (!EFP1FieldEmpty(input.Get(Priority))) {
    // Do Something with input[Priority];
    if (strcmp(input.Get(Priority), "L") == 0) {
      m_Priority = PRIO_LEFT;
      StateChanged(EVENT_PRIO | 1);
    }
    if (strcmp(input.Get(Priority), "R") == 0) {
      m_Priority = PRIO_RIGHT;
      StateChanged(EVENT_PRIO | 2);
    }
    if (strcmp(input.Get(Priority), "N") == 0) {
      m_Priority = NO_PRIO;
      StateChanged(EVENT_PRIO);
    }
  }

  if (!EFP1FieldEmpty(input.Get(State))) {
    // Do Something with input[State];
  }

  if (!EFP1FieldEmpty(input.Get(RightFencerId))) {
    // Do Something with input[RightFencerId];
  }

  if (!EFP1FieldEmpty(input.Get(RightFencerName))) {
    // Do Something with input[RightFencerName];
  }

  if (!EFP1FieldEmpty(input.Get(RightFencerNation))) {
    // Do Something with input[RightFencerNation];
  }

  if (!EFP1FieldEmpty(input.Get(RightScore))) {
    // Do Something with input[RightScore];
    sscanf(input.Get(RightScore), "%d", &m_ScoreRight);
    StateChanged(EVENT_SCORE_RIGHT | m_ScoreRight);
  }

  if (!EFP1FieldEmpty(input.Get(RightStatus))) {
    // Do Something with input[RightStatus];
  }

  if (!EFP1FieldEmpty(input.Get(RightYCard))) {
    // Do Something with input[RightYCard];
    sscanf(input.Get(RightYCard), "%d", &m_YellowCardRight);
    StateChanged(m_YellowCardRight | EVENT_YELLOW_CARD_RIGHT);
  }

  if (!EFP1FieldEmpty(input.Get(RightRCard))) {
    // Do Something with input[RightRCard];
    sscanf(input.Get(RightRCard), "%d", &m_RedCardRight);
    StateChanged(m_RedCardRight | EVENT_RED_CARD_RIGHT);
  }

  if (!EFP1FieldEmpty(input.Get(RightMedicalIntervention))) {
    // Do Something with input[RightMedicalIntervention];
  }

  if (!EFP1FieldEmpty(input.Get(RightReserveIntroduction))) {
    // Do Something with input[RightReserveIntroduction];
  }

  if (!EFP1FieldEmpty(input.Get(RightPCards))) {
    // Do Something with input[RightPCards];
    sscanf(input.Get(RightPCards), "%d", &m_PCardRight);
    StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
  }

  if (!EFP1FieldEmpty(input.Get(LeftFencerId))) {
    // Do Something with input[LeftFencerId];
  }

  if (!EFP1FieldEmpty(input.Get(LeftFencerName))) {
    // Do Something with input[LeftFencerName];
  }

  if (!EFP1FieldEmpty(input.Get(LeftFencerNation))) {
    // Do Something with input[LeftFencerNation];
  }

  if (!EFP1FieldEmpty(input.Get(LeftScore))) {
    // Do Something with input[LeftScore];
    sscanf(input.Get(LeftScore), "%d", &m_ScoreLeft);
    StateChanged(EVENT_SCORE_LEFT | m_ScoreLeft);
  }

  if (!EFP1FieldEmpty(input.Get(LeftStatus))) {
    // Do Something with input[LeftStatus];
  }

  if (!EFP1FieldEmpty(input.Get(LeftYCard))) {
    // Do Something with input[LeftYCard];
    sscanf(input.Get(LeftYCard), "%d", &m_YellowCardLeft);
    StateChanged(m_YellowCardLeft | EVENT_YELLOW_CARD_LEFT);
  }

  if (!EFP1FieldEmpty(input.Get(LeftRCard))) {
    // Do Something with input[LeftRCard];
    sscanf(input.Get(LeftRCard), "%d", &m_RedCardLeft);
    StateChanged(m_RedCardLeft | EVENT_RED_CARD_LEFT);
  }

  if (!EFP1FieldEmpty(input.Get(LeftMedicalIntervention))) {
    // Do Something with input[LeftMedicalIntervention];
  }

  if (!EFP1FieldEmpty(input.Get(LeftReserveIntroduction))) {
    // Do Something with input[LeftReserveIntroduction];
  }

  if (!EFP1FieldEmpty(input.Get(LeftPCards))) {
    // Do Something with input[LeftPCards];
    sscanf(input.Get(LeftPCards), "%d", &m_PCardLeft);
    StateChanged(EVENT_P_CARD | m_PCardLeft | m_PCardRight << 8);
  }
}

uint32_t FencingStateMachine::get_max_score() {
  switch (m_nrOfRounds) {
  case 1:
    return 5;
    break;

  case 2:
    return 10;
    break;

  case 3:
    return 15;
    break;

  case 9:
    return m_currentRound * 5;
    break;
  }
  return 5;
}

bool FencingStateMachine::incrementScoreAndCheckForMinuteBreak(
    bool bLeftFencer) {
  if (m_StudentCounterMode)
    return false;
  // I should check what the current max score is
  if (bLeftFencer) {
    if (m_ScoreLeft < get_max_score())
      m_ScoreLeft++;
  } else {
    if (m_ScoreRight < get_max_score())
      m_ScoreRight++;
  }
  if ((m_MachineWeapon == SABRE) && (1 == m_currentRound)) {
    if ((8 == m_ScoreRight) || (8 == m_ScoreLeft)) {
      StateChanged(EVENT_TIMER);
      SetNextTimerStateAndRoundAndNewTimeOnTimerZero();
      StateChanged(EVENT_ROUND | m_currentRound | m_nrOfRounds << 8);
      StateChanged(MakeTimerEvent());
      return true;
    }
  }
  return false;
}

void FencingStateMachine::PeriodicallyBroadcastFullState(
    class RepeaterSender *TheRepeater, long Period) {
  if (millis() > m_TimeToBroadcastFullState) {
    m_TimeToBroadcastFullState = millis() + Period;
    TransmitFullStateToDisplay(TheRepeater);
  }
}
