// =============================================================================
//  home_assistant.h - one-shot Home Assistant REST calls over Wi-Fi
// -----------------------------------------------------------------------------
//  The user links / unlinks Wi-Fi explicitly; while linked, toggles are
//  instant and the state is polled every 30 s. The radio is the biggest power
//  hog on the watch, so an unused link drops itself after 5 minutes.
//  Requests run on their own FreeRTOS task; the UI only reads snapshots.
// =============================================================================
#pragma once

#include <stdint.h>

namespace net {

enum class HaPhase : uint8_t { Idle, Connecting, Requesting, Done, Error };
enum class HaLight : uint8_t { Unknown, On, Off, Unavailable };

struct HaStatus {
  HaPhase phase = HaPhase::Idle;
  bool linked = false;        // Wi-Fi up and owned by the HA link
  bool background = false;    // last result came from the 30 s poll
  char ssid[20] = "";        // network of the current / last link
  HaLight light = HaLight::Unknown;
  int rssi = 0;               // dBm of the last connection
  int httpCode = 0;           // last HTTP status (or negative HTTPClient error)
  uint32_t seq = 0;           // bumps every time a request finishes
  uint32_t lastOkMs = 0;      // millis() of the last successful exchange
  char msg[24] = "";          // short human readable result
  // Claude plan usage from the quota endpoint
  float quotaWeek = -1;       // % of the 7-day limit used, -1 = unknown
  float quota5h = -1;
  uint32_t quotaWeekReset = 0;  // unix epoch seconds
  uint32_t quota5hReset = 0;
  uint32_t quotaUpdated = 0;  // unix epoch the PC last pushed it
  uint32_t quotaSeq = 0;      // bumps on every fresh quota
  uint32_t clockSeq = 0;      // bumps when NTP set the system clock (UTC)
};

class HomeAssistant {
 public:
  // Starts the worker task. Returns false when no credentials were compiled in.
  bool begin();
  bool configured() const;
  const char* label() const;
  const char* entity() const;

  // Queue work for the worker task. Return false if dropped.
  bool requestConnect();
  bool requestDisconnect();
  bool requestToggle();   // needs the link
  bool requestRefresh();  // needs the link

  HaStatus status() const;  // thread-safe snapshot
  bool busy() const;
};

}  // namespace net
