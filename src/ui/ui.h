// =============================================================================
//  ui.h - WRISTDECK shell: swipeable neon screens fed by a telemetry snapshot
// -----------------------------------------------------------------------------
//  Platform independent: screens never touch hardware. main.cpp fills a
//  Telemetry snapshot each frame and implements Services (haptics, LED, GPS
//  power, CRT toggle) so the UI can trigger physical feedback.
// =============================================================================
#pragma once

#include <stdint.h>
#include <time.h>

#include <initializer_list>

#include "core/gfx/canvas.h"
#include "core/gfx/palette.h"

namespace ui {

// DRV2605 ERM library A effect ids the UI uses (see hal/drv2605.h).
namespace hal_fx {
constexpr uint8_t kStrong = 1;
constexpr uint8_t kSharp = 4;
constexpr uint8_t kSoft = 7;
constexpr uint8_t kDouble = 10;
constexpr uint8_t kTriple = 12;
constexpr uint8_t kBuzz = 14;
constexpr uint8_t kPulse = 52;
constexpr uint8_t kTransition = 58;
constexpr uint8_t kRamp = 82;
}  // namespace hal_fx

struct Telemetry {
  uint32_t ms = 0;
  float battMv = 0, battMa = 0, dieC = 0;
  int battPct = 0;
  bool charging = false, usb = false;
  int rails = 0;
  bool timeValid = false;
  struct tm local = {};
  bool gpsPresent = false, gpsOn = false, gpsLock = false;
  int satsUsed = 0, satsView = 0;
  uint32_t nmea = 0;
  double lat = 0, lon = 0;
  uint32_t heapK = 0, cpuMhz = 0;
  bool crt = false;
  uint32_t stepsToday = 0;
  uint32_t stepGoal = 6000;
  // Home Assistant link (see net/home_assistant.h)
  bool haConfigured = false;
  bool haBusy = false;
  bool haLinked = false;
  bool haBackground = false;  // last HA result came from a background poll
  const char* haSsid = "";
  uint8_t haPhase = 0;   // 0 idle, 1 wifi, 2 http, 3 done, 4 error
  uint8_t haLight = 0;   // 0 unknown, 1 on, 2 off, 3 unavailable
  int haRssi = 0;
  uint32_t haSeq = 0;    // bumps when a request finishes
  uint32_t haLastOkMs = 0;
  const char* haMsg = "";
  const char* haLabel = "";
  const char* haEntity = "";
  // Claude plan usage, fetched from WD_QUOTA_URL
  float quotaWeek = -1;        // % of the 7-day limit used, -1 = unknown
  float quota5h = -1;          // % of the 5-hour limit used, -1 = unknown
  uint32_t quotaWeekReset = 0; // unix epoch seconds
  uint32_t quota5hReset = 0;
  uint32_t quotaUpdated = 0;   // when the PC last pushed it (epoch)
  uint32_t nowEpoch = 0;       // 0 while the clock is not synced
};

struct AlarmConfig {
  uint8_t hour = 7, minute = 30;
  bool enabled = false;
};

enum class LedCue : uint8_t { Flash, Heartbeat };

struct Services {
  void (*haptic)(const uint8_t* effects, int count) = nullptr;
  void (*led)(LedCue cue) = nullptr;
  void (*setGps)(bool on) = nullptr;
  void (*setCrt)(bool on) = nullptr;
  void (*saveAlarm)(const AlarmConfig& a) = nullptr;
  // Home Assistant: fire-and-forget, results arrive through Telemetry.
  bool (*haLink)(bool on) = nullptr;
  bool (*haToggle)() = nullptr;
  bool (*haRefresh)() = nullptr;
};

enum class InputKind : uint8_t { Tap, LongPress, SwipeLeft, SwipeRight, SwipeUp, SwipeDown };
struct Input {
  InputKind kind;
  int x, y;
};

// Shared scrolling "system log" shown by the terminal screen.
void termLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

class Shell {
 public:
  void begin(const Services& svc);
  void input(const Input& in, const Telemetry& t);
  // Renders the current screen (and any transition) into the canvas.
  void draw(gfx::Canvas& c, gfx::Palette& p, const Telemetry& t);
  // Desired frame interval: fast while something animates.
  uint32_t frameMs() const { return 50; }

  // ---- alarm clock ----------------------------------------------------------
  void setAlarm(const AlarmConfig& a);
  // Call about once a second, screen on or off. Returns true when the alarm
  // starts ringing (main must wake the screen).
  bool alarmTick(const Telemetry& t);
  bool ringing() const;
  void stopAlarm(bool snooze);
};

}  // namespace ui
