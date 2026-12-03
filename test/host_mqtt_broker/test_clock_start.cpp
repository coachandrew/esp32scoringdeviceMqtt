#include "ClockStartGate.h"
#include "ClockControlProtocol.h"
#include "PCardUndoHistory.h"
#include <assert.h>
#include <stdio.h>

static_assert(ARDUINOJSON_VERSION_MAJOR == 6,
              "Clock wire tests must use the firmware's pinned ArduinoJson 6");

int main() {
  PCardUndoHistory history;
  PCardUndoHistory::Snapshot before = {15, 3, 0, 0, 12500};
  PCardUndoHistory::Snapshot after = {15, 4, 2, 2, 0};
  PCardUndoHistory::Snapshot restored = {};
  assert(!history.consume(after, restored));
  history.record(before, after);
  assert(history.matches(after));
  PCardUndoHistory::Snapshot corrected = {14, 4, 2, 2, 0};
  assert(!history.consume(corrected, restored));
  corrected = {15, 4, 2, 2, 1};
  assert(!history.consume(corrected, restored));
  assert(history.consume(after, restored));
  assert(restored.scoreLeft == 15 && restored.scoreRight == 3);
  assert(restored.cardLeft == 0 && restored.cardRight == 0);
  assert(restored.timerMs == 12500);
  assert(!history.consume(after, restored));
  history.record(before, after);
  history.invalidate();
  assert(!history.consume(after, restored));
  before = {15, 4, 2, 2, 0};
  after = {15, 4, 4, 4, 0};
  history.record(before, after);
  assert(history.consume(after, restored));
  assert(restored.scoreLeft == 15 && restored.scoreRight == 4);
  assert(restored.cardLeft == 2 && restored.cardRight == 2);
  assert(restored.timerMs == 0);
  before = {15, 4, 0, 2, 0};
  after = {15, 5, 2, 2, 0};
  history.record(before, after);
  assert(!history.consume(after, restored));
  before = {3, 3, 0, 0, 0};
  after = {5, 4, 2, 2, 0};
  history.record(before, after);
  assert(!history.consume(after, restored));
  after = {4, 4, 2, 2, 1};
  history.record(before, after);
  assert(!history.consume(after, restored));

  ClockStartGate gate;
  assert(ClockStartGate::eligible(true, true, false, false, true, false, false));
  assert(!ClockStartGate::eligible(false, true, false, false, true, false, false));
  assert(!ClockStartGate::eligible(true, false, false, false, true, false, false));
  assert(!ClockStartGate::eligible(true, true, true, false, true, false, false));
  assert(!ClockStartGate::eligible(true, true, false, true, true, false, false));
  assert(!ClockStartGate::eligible(true, true, false, false, false, false, false));
  assert(!ClockStartGate::eligible(true, true, false, false, true, true, false));
  assert(!ClockStartGate::eligible(true, true, false, false, true, false, true));
  const char *boot = "0123456789abcdef0123456789abcdef";
  const char *token = "abcdef0123456789abcdef0123456789";
  assert(!gate.consume(boot, boot, token, 0, true));
  gate.issue(token, 100);
  assert(gate.remaining(5100) == 25000);
  assert(!gate.consume(boot, "wrong", token, 101, true));
  assert(!gate.consume(boot, boot, "wrong", 101, true));
  assert(!gate.consume(boot, boot, token, 101, false));
  assert(gate.consume(boot, boot, token, 101, true));
  assert(!gate.consume(boot, boot, token, 102, true));
  gate.issue(token, 100);
  assert(!gate.consume(boot, boot, token, 30100, true));
  gate.issue(token, 0xfffffff0U);
  assert(gate.remaining(0x10U) == 29968);
  gate.invalidate();
  assert(!gate.consume(boot, boot, token, 0x11U, true));

  using namespace ClockControlProtocol;
  assert(throttleClockReport(false, 500, 1000));
  assert(!throttleClockReport(true, 500, 1000));
  assert(!throttleClockReport(false, 1000, 1000));
  Request request;
  const std::string start = std::string(
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":4294967295,"
      "\"ts\":18446744073709551615,\"command\":\"CLOCK_START\",\"boot_id\":\"") +
      boot + "\",\"token\":\"" + token + "\"}";
  assert(decode(start.c_str(), start.size(), false, request) == DecodeResult::ACCEPTED);
  assert(request.command == Command::START);
  assert(!strcmp(request.bootId, boot) && !strcmp(request.token, token));
  assert(decode(start.c_str(), start.size(), true, request) == DecodeResult::REJECTED);
  for (const char *name : {"PRIO_DRAW", "PRIO_CLEAR"}) {
    const std::string command = std::string("{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"") + name + "\",\"boot_id\":\"" + boot + "\",\"token\":\"" + token + "\"}";
    assert(decode(command.c_str(), command.size(), false, request) == DecodeResult::ACCEPTED);
    assert(decode(command.c_str(), command.size(), true, request) == DecodeResult::REJECTED);
  }
  const char *uw2fNames[] = {"P_CARD", "P_CARD_UNDO", "UW2F_RESTORE", "UW2F_RESET"};
  const Command uw2fCommands[] = {Command::P_CARD, Command::P_CARD_UNDO,
                                  Command::UW2F_RESTORE, Command::UW2F_RESET};
  for (size_t index = 0; index < 4; ++index) {
    const char *name = uw2fNames[index];
    const std::string prefix = std::string("{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"") + name + "\"";
    const std::string command = prefix + ",\"boot_id\":\"" + boot + "\",\"token\":\"" + token + "\"}";
    assert(decode(command.c_str(), command.size(), false, request) == DecodeResult::ACCEPTED);
    assert(request.command == uw2fCommands[index]);
    assert(decode(command.c_str(), command.size(), true, request) == DecodeResult::REJECTED);
    const std::string missingToken = prefix + "}";
    assert(decode(missingToken.c_str(), missingToken.size(), false, request) == DecodeResult::REJECTED);
    const std::string invalidToken = prefix + ",\"boot_id\":\"" + boot + "\",\"token\":\"wrong\"}";
    assert(decode(invalidToken.c_str(), invalidToken.size(), false, request) == DecodeResult::REJECTED);
  }
  const std::string nextPeriod = std::string(
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,"
      "\"command\":\"NEXT_PERIOD\",\"boot_id\":\"") + boot + "\",\"token\":\"" + token + "\"}";
  assert(decode(nextPeriod.c_str(), nextPeriod.size(), false, request) == DecodeResult::ACCEPTED);
  assert(request.command == Command::NEXT_PERIOD);
  assert(decode(nextPeriod.c_str(), nextPeriod.size(), true, request) == DecodeResult::REJECTED);
  const char *nextPeriodMissingToken =
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"NEXT_PERIOD\"}";
  assert(decode(nextPeriodMissingToken, strlen(nextPeriodMissingToken), false, request) == DecodeResult::REJECTED);
    const std::string resetCommand = std::string(
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,"
      "\"command\":\"RESET\",\"boot_id\":\"") + boot + "\",\"token\":\"" + token + "\"}";
    assert(decode(resetCommand.c_str(), resetCommand.size(), false, request) == DecodeResult::ACCEPTED);
    assert(request.command == Command::RESET);
    assert(decode(resetCommand.c_str(), resetCommand.size(), true, request) == DecodeResult::REJECTED);
    const char *resetMissingToken =
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"RESET\"}";
    assert(decode(resetMissingToken, strlen(resetMissingToken), false, request) == DecodeResult::REJECTED);
    const std::string testLightPrefix = std::string(
        "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,"
        "\"command\":\"HIT_LIGHT_TEST\",\"boot_id\":\"") + boot + "\",\"token\":\"" + token + "\"";
    for (const char *side : {"left", "right", "both"}) {
      const std::string testLightCommand = testLightPrefix + ",\"side\":\"" + side + "\"}";
      assert(decode(testLightCommand.c_str(), testLightCommand.size(), false, request) == DecodeResult::ACCEPTED);
      assert(request.command == Command::HIT_LIGHT_TEST);
      assert(request.testSide == (!strcmp(side, "left") ? 1 : !strcmp(side, "right") ? 2 : 3));
      assert(decode(testLightCommand.c_str(), testLightCommand.size(), true, request) == DecodeResult::REJECTED);
    }
    const std::string invalidSide = testLightPrefix + ",\"side\":\"center\"}";
    assert(decode(invalidSide.c_str(), invalidSide.size(), false, request) == DecodeResult::REJECTED);
    assert(canTestHitLights(true, false, true, false, false));
    assert(!canTestHitLights(false, false, true, false, false));
    assert(!canTestHitLights(true, true, true, false, false));
    assert(!canTestHitLights(true, false, false, false, false));
    assert(!canTestHitLights(true, false, true, true, false));
    assert(!canTestHitLights(true, false, true, false, true));
  assert(canChangePriority(true, false, true, false));
  assert(!canChangePriority(false, false, true, false));
  assert(!canChangePriority(true, true, true, false));
  assert(!canChangePriority(true, false, false, false));
  assert(!canChangePriority(true, false, true, true));
  assert(canApplyPriority(Command::PRIO_DRAW, true, false));
  assert(!canApplyPriority(Command::PRIO_DRAW, true, true));
  assert(canApplyPriority(Command::PRIO_CLEAR, true, true));
  assert(!canApplyPriority(Command::PRIO_CLEAR, true, false));
  assert(!canApplyPriority(Command::PRIO_DRAW, false, false));
  assert(!canApplyPriority(Command::PRIO_CLEAR, false, true));
  assert(!canApplyPriority(Command::START, true, false));
  ClockStartGate startGate;
  ClockStartGate priorityGate;
  const char *priorityToken = "11111111111111111111111111111111";
  startGate.issue(token, 100);
  priorityGate.issue(priorityToken, 100);
  assert(!priorityGate.consume(boot, boot, token, 101, true));
  assert(!startGate.consume(boot, boot, priorityToken, 101, true));
  assert(priorityGate.consume(boot, boot, priorityToken, 101, true));
  assert(!priorityGate.consume(boot, boot, priorityToken, 102, true));
  assert(startGate.remaining(102) > 0);
  priorityGate.issue(priorityToken, 100);
  assert(!priorityGate.consume(boot, boot, priorityToken, 30100, true));
  ClockStartGate uw2fGate;
  const char *uw2fToken = "22222222222222222222222222222222";
  uw2fGate.issue(uw2fToken, 100);
  assert(!uw2fGate.consume(boot, boot, token, 101, true));
  assert(!uw2fGate.consume(boot, boot, priorityToken, 101, true));
  assert(!uw2fGate.consume(boot, boot, uw2fToken, 101, false));
  assert(uw2fGate.consume(boot, boot, uw2fToken, 101, true));
  assert(!uw2fGate.consume(boot, boot, uw2fToken, 102, true));
  uw2fGate.issue(uw2fToken, 100);
  assert(!uw2fGate.consume(boot, boot, uw2fToken, 30100, true));
  ClockStartGate periodGate;
  const char *periodToken = "33333333333333333333333333333333";
  periodGate.issue(periodToken, 100);
  assert(!periodGate.consume(boot, boot, token, 101, true));
  assert(!periodGate.consume(boot, boot, priorityToken, 101, true));
  assert(!periodGate.consume(boot, boot, uw2fToken, 101, true));
  assert(!periodGate.consume(boot, "wrong", periodToken, 101, true));
  assert(!periodGate.consume(boot, boot, periodToken, 101,
                             canChangePriority(true, true, true, false)));
  assert(!periodGate.consume(boot, boot, periodToken, 101,
                             canChangePriority(true, false, false, false)));
  assert(!periodGate.consume(boot, boot, periodToken, 101,
                             canChangePriority(false, false, true, false)));
  assert(periodGate.consume(boot, boot, periodToken, 101,
                            canChangePriority(true, false, true, false)));
  assert(!periodGate.consume(boot, boot, periodToken, 102, true));
  periodGate.issue(periodToken, 100);
  assert(!periodGate.consume(boot, boot, periodToken, 30100, true));
  periodGate.issue(periodToken, 100);
  periodGate.invalidate();
  assert(!periodGate.consume(boot, boot, periodToken, 101, true));
  ClockStartGate resetGate;
  const char *resetToken = "44444444444444444444444444444444";
  resetGate.issue(resetToken, 100);
  assert(!resetGate.consume(boot, boot, periodToken, 101, true));
  assert(!resetGate.consume(boot, boot, resetToken, 101,
                            canChangePriority(true, true, true, false)));
  assert(!resetGate.consume(boot, boot, resetToken, 101,
                            canChangePriority(true, false, false, false)));
  assert(!resetGate.consume(boot, boot, resetToken, 101,
                            canChangePriority(false, false, true, false)));
  assert(resetGate.consume(boot, boot, resetToken, 101,
                           canChangePriority(true, false, true, false)));
  assert(!resetGate.consume(boot, boot, resetToken, 102, true));
  resetGate.issue(resetToken, 100);
  assert(!resetGate.consume(boot, boot, resetToken, 30100, true));
  resetGate.issue(resetToken, 100);
  resetGate.invalidate();
  assert(!resetGate.consume(boot, boot, resetToken, 101, true));
  ClockStartGate hitLightGate;
  const char *hitLightToken = "55555555555555555555555555555555";
  hitLightGate.issue(hitLightToken, 100);
  assert(!hitLightGate.consume(boot, boot, resetToken, 101, true));
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 101,
                               canTestHitLights(true, true, true, false, false)));
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 101,
                               canTestHitLights(true, false, false, false, false)));
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 101,
                               canTestHitLights(true, false, true, false, true)));
  assert(hitLightGate.consume(boot, boot, hitLightToken, 101,
                              canTestHitLights(true, false, true, false, false)));
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 102, true));
  hitLightGate.issue(hitLightToken, 100);
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 30100, true));
  hitLightGate.issue(hitLightToken, 100);
  hitLightGate.invalidate();
  assert(!hitLightGate.consume(boot, boot, hitLightToken, 101, true));
  const char *halt = "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"HALT\"}";
  assert(decode(halt, strlen(halt), false, request) == DecodeResult::ACCEPTED);
  assert(request.command == Command::HALT);
  const char *begin = "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"BEGIN\"}";
  assert(decode(begin, strlen(begin), false, request) == DecodeResult::ACCEPTED);
  assert(request.command == Command::BEGIN);
  const char *end = "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":2,\"ts\":0,\"command\":\"END\"}";
  assert(decode(end, strlen(end), false, request) == DecodeResult::ACCEPTED);
  assert(request.command == Command::END);
  assert(decode(end, strlen(end), true, request) == DecodeResult::REJECTED);
  assert(canEnd(true, false, true));
  assert(!canEnd(false, false, true));
  assert(!canEnd(true, true, true));
  assert(!canEnd(true, false, false));
  assert(!canEnd(false, false, true));
  const char *missing = "{\"command\":\"CLOCK_START\"}";
  assert(decode(missing, strlen(missing), false, request) == DecodeResult::REJECTED);
  const char *unknown = "{\"command\":\"ACK\"}";
  assert(decode(unknown, strlen(unknown), false, request) == DecodeResult::OTHER);
  assert(decode("{", 1, false, request) == DecodeResult::REJECTED);
  assert(!isIdentity("0123456789abcdef0123456789abcdeg"));

  std::string output;
  for (char priority : {'N', 'L', 'R'}) {
    assert(encodePriority(boot, token, true, 25000, UINT32_MAX, UINT64_MAX, priority, output));
    DynamicJsonDocument priorityReport(JSON_OBJECT_SIZE(12) + output.size() + 1);
    assert(!deserializeJson(priorityReport, output));
    assert(priorityReport.size() == 9);
    assert(!strcmp(priorityReport["boot_id"], boot));
    assert(!strcmp(priorityReport["token"], token));
    assert(priorityReport["armed"].as<bool>());
    assert(priorityReport["ttl_ms"].as<uint32_t>() == 25000);
    assert(priorityReport["priority"].as<const char *>()[0] == priority);
    assert(priorityReport["seq"].as<uint32_t>() == UINT32_MAX);
    assert(priorityReport["ts"].as<uint64_t>() == UINT64_MAX);
  }
  assert(encodePriority(boot, token, false, 30000, 1, 0, 'N', output));
  DynamicJsonDocument disarmedReport(JSON_OBJECT_SIZE(12) + output.size() + 1);
  assert(!deserializeJson(disarmedReport, output));
  assert(!disarmedReport["armed"].as<bool>());
  assert(disarmedReport["ttl_ms"].as<uint32_t>() == 0);
  assert(!strcmp(disarmedReport["token"], ""));
  assert(!encodePriority(boot, token, true, 1000, 1, 0, 'X', output));
  assert(encodeStart(boot, token, true, 30000, UINT32_MAX, UINT64_MAX, output));
  DynamicJsonDocument report(JSON_OBJECT_SIZE(12) + output.size() + 1);
  assert(!deserializeJson(report, output));
  assert(report.size() == 8);
  assert(!strcmp(report["protocol"], "OPP2"));
  assert(!strcmp(report["version"], "1.0"));
  assert(!strcmp(report["boot_id"], boot));
  assert(!strcmp(report["token"], token));
  assert(report["seq"].as<uint32_t>() == UINT32_MAX);
  assert(report["ts"].as<uint64_t>() == UINT64_MAX);
  assert(report["armed"].as<bool>() && report["ttl_ms"].as<uint32_t>() == 30000);
  assert(encodeStart(boot, token, false, 30000, 1, 0, output));
  assert(!deserializeJson(report, output));
  assert(!report["armed"].as<bool>() && report["ttl_ms"].as<uint32_t>() == 0);
  assert(!strcmp(report["token"], ""));
  char clock[] = "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"ts\":18446744073709551615,\"running\":true,\"time_ms\":4294967295,\"time\":\"255:59\"}";
  assert(addBootId(clock, boot, output));
  assert(!deserializeJson(report, output));
  assert(report.size() == 7);
  assert(!strcmp(report["boot_id"], boot));
  assert(report["running"].as<bool>());
  assert(report["time_ms"].as<uint32_t>() == UINT32_MAX);
  assert(!strcmp(report["time"], "255:59"));
  assert(report["ts"].as<uint64_t>() == UINT64_MAX);
  char state[] = "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":4294967295,\"ts\":18446744073709551615,\"state\":\"H\"}";
  assert(addBootId(state, boot, output));
  assert(!deserializeJson(report, output));
  assert(report.size() == 6 && !strcmp(report["state"], "H"));
  assert(!strcmp(report["boot_id"], boot));
  const std::string periodPrefix =
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":42,\"ts\":0,"
      "\"command\":\"SET_PERIOD_COUNT\",\"periods\":";
  const uint8_t counts[] = {1, 2, 3, 9};
  for (uint8_t periods : counts) {
    const std::string command = periodPrefix + std::to_string(periods) + "}";
    assert(decode(command.c_str(), command.size(), false, request) == DecodeResult::ACCEPTED);
    assert(request.command == Command::SET_PERIOD_COUNT && request.periods == periods);
    assert(decode(command.c_str(), command.size(), true, request) == DecodeResult::REJECTED);
    assert(canSetPeriods(periods, false, true, false));
    assert(!canSetPeriods(periods, true, true, false));
    assert(!canSetPeriods(periods, false, false, false));
    assert(!canSetPeriods(periods, false, true, true));
  }
  const char *invalidCounts[] = {"0", "4", "8", "10", "256", "-1", "3.5", "\"3\"", "true", "null"};
  for (const char *periods : invalidCounts) {
    const std::string command = periodPrefix + periods + "}";
    assert(decode(command.c_str(), command.size(), false, request) == DecodeResult::REJECTED);
  }
  const char *missingPeriods =
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":1,\"ts\":0,\"command\":\"SET_PERIOD_COUNT\"}";
  assert(decode(missingPeriods, strlen(missingPeriods), false, request) == DecodeResult::REJECTED);
  assert(!canSetPeriods(4, false, true, false));
  char match[] =
      "{\"protocol\":\"OPP2\",\"version\":\"1.0\",\"seq\":4294967295,\"weapon\":\"E\","
      "\"type\":\"I\",\"competition\":\"competition-with-a-long-identifier\",\"phase_type\":\"DE\","
      "\"phase\":\"3\",\"poule\":\"A32\",\"match\":65535,\"round\":1,\"scheduled\":\"23:59\"}";
  assert(addPeriods(match, 9, output));
  DynamicJsonDocument matchReport(JSON_OBJECT_SIZE(13) + output.size() + 1);
  assert(!deserializeJson(matchReport, output));
  assert(matchReport.size() == 13);
  assert(matchReport["periods"].as<uint8_t>() == 9);
  assert(matchReport["round"].as<uint8_t>() == 1);
  assert(matchReport["seq"].as<uint32_t>() == UINT32_MAX);
  assert(matchReport["match"].as<uint16_t>() == 65535);
  assert(!strcmp(matchReport["weapon"], "E"));
  assert(!strcmp(matchReport["type"], "I"));
  assert(!strcmp(matchReport["phase_type"], "DE"));
  assert(!strcmp(matchReport["phase"], "3"));
  assert(!strcmp(matchReport["poule"], "A32"));
  assert(!strcmp(matchReport["scheduled"], "23:59"));
  assert(!strcmp(matchReport["competition"], "competition-with-a-long-identifier"));
  puts("PASS: token replay/expiry/rollover, command decoding, complete start/clock/state JSON");
  puts("PASS: period-count decoding/guards and complete match JSON");
}