#include "UsageStats.h"
#include "FlashWriteGuard.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include <Arduino.h>
#include <Preferences.h>

namespace UsageStats {
namespace {

constexpr uint32_t FLUSH_INTERVAL_MIN = 15;
constexpr uint32_t MS_PER_MIN = 60000UL;

uint32_t s_boots = 0;
uint32_t s_crashes = 0;
uint32_t s_savedTotalMin = 0;
uint32_t s_longestRunMin = 0;
uint32_t s_flushedSessionMin = 0;
uint32_t s_bootMs = 0;
uint32_t s_lastTickMs = 0;
uint64_t s_sessionMs = 0;
const char *s_lastReset = "UNKNOWN";

const char *resetReasonName(esp_reset_reason_t r) {
  switch (r) {
  case ESP_RST_POWERON:   return "POWERON";
  case ESP_RST_EXT:       return "EXT_RST";
  case ESP_RST_SW:        return "SW_RST";
  case ESP_RST_PANIC:     return "PANIC";
  case ESP_RST_INT_WDT:   return "INT_WDT";
  case ESP_RST_TASK_WDT:  return "TASK_WDT";
  case ESP_RST_WDT:       return "WDT";
  case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
  case ESP_RST_BROWNOUT:  return "BROWNOUT";
  case ESP_RST_SDIO:      return "SDIO";
  default:                return "UNKNOWN";
  }
}

bool isCrashReason(esp_reset_reason_t r) {
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT ||
         r == ESP_RST_TASK_WDT || r == ESP_RST_WDT ||
         r == ESP_RST_BROWNOUT;
}

} // namespace

void begin() {
  const esp_reset_reason_t reason = esp_reset_reason();
  s_lastReset = resetReasonName(reason);
  s_bootMs = millis();
  s_lastTickMs = s_bootMs;
  s_sessionMs = 0;
  s_flushedSessionMin = 0;

  FlashWriteGuard guard;
  Preferences prefs;
  if (prefs.begin("usagestats", false)) {
    s_boots = prefs.getUInt("boots", 0) + 1;
    s_crashes = prefs.getUInt("crashes", 0) + (isCrashReason(reason) ? 1 : 0);
    s_savedTotalMin = prefs.getUInt("totalMin", 0);
    s_longestRunMin = prefs.getUInt("longestMin", 0);
    prefs.putUInt("boots", s_boots);
    prefs.putUInt("crashes", s_crashes);
    prefs.end();
  }
}

void tick() {
  const uint32_t now = millis();
  s_sessionMs += static_cast<uint32_t>(now - s_lastTickMs);
  s_lastTickMs = now;

  const uint32_t sessionMin = static_cast<uint32_t>(s_sessionMs / MS_PER_MIN);
  if (sessionMin - s_flushedSessionMin >= FLUSH_INTERVAL_MIN) {
    const uint32_t delta = sessionMin - s_flushedSessionMin;
    s_savedTotalMin += delta;
    s_flushedSessionMin = sessionMin;
    if (sessionMin > s_longestRunMin)
      s_longestRunMin = sessionMin;

    FlashWriteGuard guard;
    Preferences prefs;
    if (prefs.begin("usagestats", false)) {
      prefs.putUInt("totalMin", s_savedTotalMin);
      prefs.putUInt("longestMin", s_longestRunMin);
      prefs.end();
    }
  }
}

void getSnapshot(Snapshot &out) {
  const uint32_t now = millis();
  const uint64_t liveSessionMs =
      s_sessionMs + static_cast<uint32_t>(now - s_lastTickMs);
  const uint32_t sessionMin = static_cast<uint32_t>(liveSessionMs / MS_PER_MIN);
  const uint32_t unsavedMin =
      (sessionMin > s_flushedSessionMin) ? (sessionMin - s_flushedSessionMin) : 0;

  out.boots = s_boots;
  out.crashes = s_crashes;
  out.totalUptimeMin = s_savedTotalMin + unsavedMin;
  out.longestRunMin =
      (sessionMin > s_longestRunMin) ? sessionMin : s_longestRunMin;
  out.sessionUptimeSec = static_cast<uint32_t>(liveSessionMs / 1000ULL);
  out.freeHeap = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  out.minFreeHeap = esp_get_minimum_free_heap_size();
  out.lastReset = s_lastReset;
}

} // namespace UsageStats
