// =============================================================================
//  board.h - LilyGO T-Watch 2020 revision detection and pin map
// -----------------------------------------------------------------------------
//  Three hardware revisions share the same case and most of the wiring:
//
//    V1 (2020)  speaker (MAX98357A) + vibration motor + IR, backlight GPIO12
//    V2 (2021)  GPS (L76K) + microSD + DRV2605 haptics + IR, backlight GPIO25
//    V3 (2021)  speaker + PDM microphone + motor + IR, backlight GPIO15
//
//  Instead of one build per revision, the firmware probes the hardware at boot:
//    1. V2 is the only one with a DRV2605 haptic driver (I2C 0x5A). Its enable
//       pin hangs from AXP202 GPIO0, so we raise it and look for an ACK.
//    2. V3 is the only one whose touch controller reset is wired to GPIO14.
//       Holding GPIO14 low makes the FT6336 vanish from the bus on V3 only.
//    3. Anything else is a V1.
// =============================================================================
#pragma once

#include <stdint.h>

namespace hal {

class Axp202;

enum class BoardRev : uint8_t { Unknown = 0, V1 = 1, V2 = 2, V3 = 3 };

// Pins shared by every T-Watch 2020 revision.
namespace pins {
constexpr int kTftMosi = 19;
constexpr int kTftSclk = 18;
constexpr int kTftCs = 5;
constexpr int kTftDc = 27;
constexpr int kTouchSda = 23;
constexpr int kTouchScl = 32;
constexpr int kTouchInt = 38;
constexpr int kSensorSda = 21;
constexpr int kSensorScl = 22;
constexpr int kRtcInt = 37;
constexpr int kPmuInt = 35;
constexpr int kImuInt = 39;
}  // namespace pins

struct BoardInfo {
  BoardRev rev = BoardRev::Unknown;
  const char* name = "T-WATCH 2020 ??";

  int backlight = -1;
  int touchReset = -1;  // GPIO driving the touch reset (V3 only)
  int motor = -1;       // plain vibration motor (V1/V3)
  int irTx = -1;

  int i2sBck = -1, i2sWs = -1, i2sDout = -1;  // speaker amp (V1/V3)
  int micData = -1, micClk = -1;              // PDM microphone (V3)
  int gpsRx = -1, gpsTx = -1, gpsPps = -1, gpsWake = -1;  // L76K (V2)
  int sdCs = -1, sdMiso = -1, sdMosi = -1, sdSclk = -1;   // microSD (V2)

  bool hasSpeaker = false;
  bool hasMic = false;
  bool hasGps = false;
  bool hasDrv2605 = false;
  bool hasSdCard = false;
};

// Probes the hardware (needs Wire on the sensor bus, Wire1 on the touch bus and
// an initialised PMU). Leaves the touch controller out of reset.
BoardRev detectBoard(Axp202& pmu);

// Pin map / feature set for a given revision.
const BoardInfo& boardInfo(BoardRev rev);

// The revision detected at boot (Unknown before detectBoard() runs).
const BoardInfo& board();

const char* boardRevName(BoardRev rev);

}  // namespace hal
