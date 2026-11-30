#include "ClockStartGate.h"
#include "ClockControlProtocol.h"
#include <assert.h>
#include <stdio.h>

static_assert(ARDUINOJSON_VERSION_MAJOR == 6,
              "Clock wire tests must use the firmware's pinned ArduinoJson 6");

int main() {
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