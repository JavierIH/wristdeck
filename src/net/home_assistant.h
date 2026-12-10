// =============================================================================
//  home_assistant.h - one-shot Home Assistant REST calls over Wi-Fi
// -----------------------------------------------------------------------------
//  The radio is the biggest power hog on the watch, so it is never left on:
//  each request powers Wi-Fi up, talks to HA and switches the radio off again.
//  Requests run on their own FreeRTOS task; the UI only reads snapshots.
// =============================================================================
#pragma once

#include <stdint.h>

namespace net {

enum class HaPhase : uint8_t { Idle, Connecting, Requesting, Done, Error };
enum class HaLight : uint8_t { Unknown, On, Off, Unavailable };

struct HaStatus {
  HaPhase phase = HaPhase::Idle;
  HaLight light = HaLight::Unknown;
  int rssi = 0;               // dBm of the last connection
  int httpCode = 0;           // last HTTP status (or negative HTTPClient error)
  uint32_t seq = 0;           // bumps every time a request finishes
  uint32_t lastOkMs = 0;      // millis() of the last successful exchange
  char msg[24] = "";          // short human readable result
  // Claude plan usage from sensor.claude_quota (the status line)
  float quotaWeek = -1;       // % of the 7-day limit used, -1 = unknown
  float quota5h = -1;
  uint32_t quotaWeekReset = 0;  // unix epoch seconds
  uint32_t quota5hReset = 0;
};

class HomeAssistant {
 public:
  // Starts the worker task. Returns false when no credentials were compiled in.
  bool begin();
  bool configured() const;
  const char* label() const;
  const char* entity() const;

  // Queue work; ignored while a request is in flight. Return false if dropped.
  bool requestToggle();
  bool requestRefresh();

  HaStatus status() const;  // thread-safe snapshot
  bool busy() const;
};

}  // namespace net
