// Copyright (c) Piet Wauters 2022 <piet.wauters@gmail.com>
#ifndef FENCINGSTATEMACHINE_H
#define FENCINGSTATEMACHINE_H
#include "3WeaponSensor.h"
#include "EFP1Message.h"
#include "FencingTimer.h"
#include "RepeaterSender.h"
#include "Singleton.h"
#include "SubjectObserverTemplate.h"
#include "UW2FTimer.h"
#include "ClockStartGate.h"
#include "ClockControlLock.h"
#include "ClockControlProtocol.h"
#include "PCardUndoHistory.h"
#include <freertos/queue.h>

enum Priority_t { NO_PRIO, PRIO_LEFT, PRIO_RIGHT };
enum TimerState_t {
  FIGHTING,
  BREAK,
  INJURY,
  ADDITIONAL_MINUTE,
  MATCH_ENDED,
  UNDEFINED
};
enum UI_State_t { LOCKED, UNLOCKED };
// enum weapon_t{FOIL, EPEE, SABRE, UNKNOWN};
// enum WeaponSelectionMode_t {MANUAL, AUTO, HYBRID};

class UDPIOHandler;
class CyranoHandler;
class FencingStateMachine : public Subject<FencingStateMachine>,
                            public Observer<MultiWeaponSensor>,
                            public Observer<UDPIOHandler>,
                            public Observer<CyranoHandler>,
                            public SingletonMixin<FencingStateMachine> {
public:
  /** Default destructor */
  virtual ~FencingStateMachine();

  // void StateChanged () {notify();}
  void DoStateMachineTick();
  using RemoteClockCommand = ClockControlProtocol::Command;
  struct StartReport {
    char bootId[33];
    char token[33];
    bool armed;
    uint32_t ttlMs;
    uint32_t revision;
  };
  struct PriorityReport {
    StartReport availability;
    char priority;
  };
  bool QueueClockCommand(RemoteClockCommand command, const char *bootId,
                         const char *token, uint8_t periods = 0,
                         uint8_t testSide = 0);
  void ProcessClockCommands();
  void EnableClockControl() {
    __atomic_store_n(&m_ClockControlReady, true, __ATOMIC_SEQ_CST);
  }
  void GetStartReport(StartReport &report);
  void MarkStartReported(uint32_t revision);
  void GetPriorityReport(PriorityReport &report);
  void MarkPriorityReported(uint32_t revision);
  void InvalidatePriorityToken();
  void GetUW2FControlReport(StartReport &report);
  void MarkUW2FControlReported(uint32_t revision);
  void InvalidateUW2FControlToken();
  void GetPeriodControlReport(StartReport &report);
  void MarkPeriodControlReported(uint32_t revision);
  void InvalidatePeriodControlToken();
  void GetResetControlReport(StartReport &report);
  void MarkResetControlReported(uint32_t revision);
  void InvalidateResetControlToken();
  void GetHitLightTestReport(StartReport &report);
  void MarkHitLightTestReported(uint32_t revision);
  void InvalidateHitLightTestToken();
  const char *GetClockBootId() const { return m_ClockBootId; }
  void InvalidateClockStart();
  SemaphoreHandle_t ClockMutex() const { return m_ClockMutex; }
  bool IsClockRunning() { return m_Timer.IsRunning(); }
  bool IsUIUnlocked() { return m_UI_State == UNLOCKED; }
  void update(MultiWeaponSensor *subject, uint32_t eventtype);
  //       void update (BlynkIOHandler *subject, uint32_t eventtype);
  void update(UDPIOHandler *subject, uint32_t eventtype);
  void update(CyranoHandler *subject, uint32_t eventtype);
  void update(CyranoHandler *subject, const std::string &eventtype);
  void TransmitFullStateToDisplay(class RepeaterSender *TheRepeater);
  void StateChanged(uint32_t eventtype) {
    uint32_t mainType = eventtype & MAIN_TYPE_MASK;
    if (mainType == EVENT_TIMER_STATE || mainType == EVENT_ROUND ||
        mainType == EVENT_WEAPON)
      InvalidateClockStart();
    if (mainType == EVENT_SCORE_LEFT || mainType == EVENT_SCORE_RIGHT ||
        mainType == EVENT_PRIO || mainType == EVENT_YELLOW_CARD_LEFT ||
        mainType == EVENT_YELLOW_CARD_RIGHT || mainType == EVENT_RED_CARD_LEFT ||
        mainType == EVENT_RED_CARD_RIGHT || mainType == EVENT_BLACK_CARD_LEFT ||
        mainType == EVENT_BLACK_CARD_RIGHT || mainType == EVENT_P_CARD)
      InvalidatePriorityToken();
    if (mainType == EVENT_UW2F_TIMER)
      InvalidateUW2FControlToken();
    if (m_StudentCounterMode &&
        (mainType == EVENT_SCORE_LEFT || mainType == EVENT_SCORE_RIGHT))
      return;
    notify(eventtype);
  }
  void SetStudentCounterMode(bool enabled);
  bool IsStudentCounterMode() const { return m_StudentCounterMode; }
  void SetAutoEpeeScoreMode(bool enabled);
  bool IsAutoEpeeScoreMode() const { return m_AutoEpeeScoreMode; }
  void FinalizeOvertimeResult();
  void ProcessDisplayMessage(const EFP1Message &input);
  void PeriodicallyBroadcastFullState(class RepeaterSender *TheRepeater,
                                      long Period = 7919);

  // Light state is stored entirely in m_Lights (bitmask). Getters read from it directly.
  bool GetRed()    { return m_Lights & MASK_RED; }
  bool GetGreen()  { return m_Lights & MASK_GREEN; }
  bool GetWhiteL() { return m_Lights & MASK_WHITE_L; }
  bool GetWhiteR() { return m_Lights & MASK_WHITE_R; }
  bool GetOrangeL() { return m_Lights & MASK_ORANGE_L; }
  bool GetOrangeR() { return m_Lights & MASK_ORANGE_R; }
  /** Access m_Priority&
   * \return The current value of m_Priority
   */
  Priority_t GetPriority() { return m_Priority; }
  /** Set m_Priority
   * \param val New value to set
   */
  void SetPriority(Priority_t val) {
    ClockControlLock lock(m_ClockMutex);
    if (val != m_Priority) {
      InvalidatePriorityToken();
      m_Priority = val;
      m_StateChanged = true;
    }
  }
  /** Access m_YellowCardLeft
   * \return The current value of m_YellowCardLeft
   */
  int GetYellowCardLeft() { return m_YellowCardLeft; }
  /** Set m_YellowCardLeft
   * \param val New value to set
   */
  void SetYellowCardLeft(int val) {
    if (val != m_YellowCardLeft) {
      m_YellowCardLeft = val;
      m_StateChanged = true;
    }
  }
  /** Access m_YellowCardRight
   * \return The current value of m_YellowCardRight
   */
  int GetYellowCardRight() { return m_YellowCardRight; }
  /** Set m_YellowCardRight
   * \param val New value to set
   */
  void SetYellowCardRight(int val) {
    if (val != m_YellowCardRight) {
      m_YellowCardRight = val;
      m_StateChanged = true;
    }
  }
  /** Access m_RedCardLeft
   * \return The current value of m_RedCardLeft
   */
  int GetRedCardLeft() { return m_RedCardLeft; }
  /** Set m_RedCardLeft
   * \param val New value to set
   */
  void SetRedCardLeft(int val) {
    if (val != m_RedCardLeft) {
      m_RedCardLeft = val;
      m_StateChanged = true;
    }
  }
  /** Access m_RedCardRightm_timeToRearm
   * \return The current value of m_RedCardRight
   */
  int GetRedCardRight() { return m_RedCardRight; }
  /** Set m_RedCardRight
   * \param val New value to set
   */
  void SetRedCardRight(int val) {
    if (val != m_RedCardRight) {
      m_RedCardRight = val;
      m_StateChanged = true;
    }
  }
  /** Access m_Timerstate
   * \return The current value of m_Timerstate
   */
  TimerState_t GetTimerstate() { return m_Timerstate; }
  /** Set m_Timerstate
   * \param val New value to set
   */
  void SetTimerstate(TimerState_t val) {
    ClockControlLock lock(m_ClockMutex);
    if (val != m_Timerstate) {
      InvalidateClockStart();
      m_Timerstate = val;
      m_StateChanged = true;
    }
  }
  /** Access m_ScoreLeft
   * \return The current value of m_ScoreLeft
   */
  unsigned int GetScoreLeft() { return m_ScoreLeft; }
  /** Set m_ScoreLeft
   * \param val New value to set
   */
  void SetScoreLeft(unsigned int val) {
    if (val != m_ScoreLeft) {
      m_ScoreLeft = val;
      m_StateChanged = true;
    }
  }
  /** Access m_ScoreRight
   * \return The current value of m_ScoreRight
   */
  unsigned int GetScoreRight() { return m_ScoreRight; }
  /** Set m_ScoreRight
   * \param val New value to set
   */
  void SetScoreRight(unsigned int val) {
    if (val != m_ScoreRight) {
      m_ScoreRight = val;
      m_StateChanged = true;
    }
  }
  /** Access m_MachineWeapon
   * \return The current value of m_MachineWeapon
   */
  weapon_t GetMachineWeapon() { return m_MachineWeapon; }
  int GetNrOfRounds() { return m_nrOfRounds; }
  int GetCurrentRound() { return m_currentRound; }
  /** Set m_MachineWeapon
   * \param val New value to set
   */
  void SetMachineWeapon(weapon_t val) {
    if (val != m_MachineWeapon) {
      m_MachineWeapon = val;
      m_WeaponChanged = true;
    }
  }
  void SetMachineLights(uint32_t val) {
    if (val != m_Lights) {
      __atomic_add_fetch(&m_ClockLightRevision, 1U, __ATOMIC_SEQ_CST);
      m_Lights = val;
      m_LightsChanged = true;
    }
  }
  void RegisterMultiWeaponSensor(MultiWeaponSensor *MySensor) {
    m_TheSensor = MySensor;
    SetMachineWeapon(MySensor->GetActualWeapon());
  }
  void ResetAll();
  void SetClockFromMs(uint32_t time_ms) {
    ClockControlLock lock(m_ClockMutex);
    InvalidateClockStart();
    m_Timer.SetMinutes(time_ms / 60000);
    m_Timer.SetSeconds((time_ms % 60000) / 1000);
  }
  void SetUW2FSecondsFromMs(uint32_t time_ms) { m_UW2FSeconds = (long)(time_ms / 1000); m_UW2FTimer.Seed(time_ms); }
  void SetPCardLeft(int count)  { m_PCardLeft  = count; }
  void SetPCardRight(int count) { m_PCardRight = count; }
  uint32_t MakeTimerEvent();
  void GetFormattedStringTime(char *Destination, int MinutePrecision,
                              int HundredthsPrecision) {
    m_Timer.GetFormattedStringTime(Destination, MinutePrecision,
                                   HundredthsPrecision);
  };
  bool IsConnectedToRemote() { return m_IsConnectedToRemote; };
  void SetConnectedToRemote(bool value) { m_IsConnectedToRemote = value; };
  void ClearAllCards(bool bIncludePCards = true);
  void ProcessSpecialSetting(uint32_t eventtype);
  bool incrementScoreAndCheckForMinuteBreak(bool bLeftFencer);
  uint32_t get_max_score();
  bool GoToSleep() { return m_GoToSleep; };
  void begin();

protected:
private:
  // private methods
  /** Default constructor */
  friend class SingletonMixin<FencingStateMachine>;
  FencingStateMachine(int hw_timer_nr = 2,
                      int tickPeriod = 10); // tickPeriod in miliseconds
  bool ShouldBlockHitsOnTimerZero();
  void SetNextTimerStateAndRoundAndNewTimeOnTimerZero();
  void ProcessUW2F();
  void ProcessUW2FUndo();

  // private member variables
  struct QueuedClockCommand {
    RemoteClockCommand command;
    char bootId[33];
    char token[33];
    uint8_t periods;
    uint8_t testSide;
  };
  bool CanStartRemotely();
  void RefreshClockStart();
  bool CanChangePriority();
  void RefreshPriorityToken();
  bool CanControlUW2F();
  void RefreshUW2FControlToken();
  void RefreshPeriodControlToken();
  void RefreshResetControlToken();
  bool CanTestHitLights();
  void RefreshHitLightTestToken();
  SemaphoreHandle_t m_ClockMutex = nullptr;
  QueueHandle_t m_ClockCommands = nullptr;
  ClockStartGate m_StartGate;
  ClockStartGate m_PriorityGate;
  ClockStartGate m_UW2FControlGate;
  ClockStartGate m_PeriodControlGate;
  ClockStartGate m_ResetControlGate;
  ClockStartGate m_HitLightTestGate;
  PCardUndoHistory m_PCardUndoHistory;
  uint32_t m_PriorityRevision = 0;
  bool m_PriorityDisarmPending = true;
  uint32_t m_UW2FControlRevision = 0;
  bool m_UW2FControlDisarmPending = true;
  uint32_t m_PeriodControlRevision = 0;
  bool m_PeriodControlDisarmPending = true;
  uint32_t m_ResetControlRevision = 0;
  bool m_ResetControlDisarmPending = true;
  uint32_t m_HitLightTestRevision = 0;
  uint32_t m_HitLightTestLightRevision = 0;
  bool m_HitLightTestDisarmPending = true;
  uint32_t m_HitLightTestExpiresAt = 0;
  char m_ClockBootId[33] = {};
  uint32_t m_StartRevision = 0;
  uint32_t m_StartLightRevision = 0;
  uint32_t m_ClockLightRevision = 0;
  bool m_RemoteHaltPending = false;
  bool m_StartDisarmPending = true;
  bool m_ClockControlReady = false;
  bool m_StateChanged;
  Priority_t m_Priority;  //!< Member variable "m_Priority"
  int m_YellowCardLeft;   //!< Member variable "m_YellowCardLeft"
  int m_YellowCardRight;  //!< Member variable "m_YellowCardRight"
  int m_RedCardLeft;      //!< Member variable "m_RedCardLeft"
  int m_RedCardRight;     //!< Member variable "m_RedCardRight"
  int m_BlackCardLeft;    //!< Member variable "m_RedCardLeft"
  int m_BlackCardRight;   //!< Member variable "m_RedCardRight"
  int m_YellowPCardLeft;  //!< Member variable "m_YellowCardLeft"
  int m_YellowPCardRight; //!< Member variable "m_YellowCardRight"
  int m_RedPCardLeft;     //!< Member variable "m_RedCardLeft"
  int m_RedPCardRight;    //!< Member variable "m_RedCardRight"
  int m_BlackPCardLeft;   //!< Member variable "m_RedCardLeft"
  int m_BlackPCardRight;  //!< Member variable "m_RedCardRight"
  int m_PCardLeft = 0;
  int m_PCardRight = 0;

  unsigned int m_ScoreLeft;    //!< Member variable "m_ScoreLeft"
  unsigned int m_ScoreRight;   //!< Member variable "m_ScoreRight"
  weapon_t m_MachineWeapon;    //!< Member variable "m_MachineWeapon"
  bool m_WeaponChanged = true; //!< Member variable "m_StateChanged"
  uint32_t m_Lights = 0;
  bool m_LightsChanged = true; //!< Member variable "m_LightsChanged"
  bool m_StudentCounterMode = false;
  bool m_AutoEpeeScoreMode = false;
  uint16_t m_StudentHitsLeft = 0;
  uint16_t m_StudentHitsRight = 0;
  uint32_t m_StudentHitLights = 0;
  bool m_AutoEpeeExchangePending = false;
  uint32_t m_AutoEpeePendingLights = 0;
  uint32_t m_AutoEpeeHitLights = 0;
  uint32_t m_OvertimeResult = OVERTIME_RESULT_CLEAR;
  TimerState_t m_Timerstate;   //!< Member variable "m_Timerstate"
  uint32_t m_timeToRearm = 0;

  int m_currentRound = 1;
  int m_nrOfRounds = 3;
  bool m_MiniDE = false;
  FencingTimer m_Timer;
  UW2FTimer m_UW2FTimer;
  long m_UW2FSeconds = 0;
  bool m_NoHitsAllowed = false;
  hw_timer_t *timer_FSMPeriod = NULL;
  MultiWeaponSensor *m_TheSensor = NULL;
  long m_NextIdleTime = 0;
  bool m_IsConnectedToRemote = false;

  long m_TimeToBroadcastFullState = 0;
  int m_low_prio_divider = 5;
  int m_low_prio_divider_init = 7;

  bool m_GlobalIdle = false;
  long m_LastLightEventTime = 0;
  bool m_GoToSleep = false;
  bool m_HasBegun = false;
  UI_State_t m_UI_State = UNLOCKED;
  void PublishStudentCounterState();
};

#endif // FENCINGSTATEMACHINE_H
