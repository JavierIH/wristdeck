#include "hal/ft6336.h"

#include <stdlib.h>

#include "hal/log.h"

namespace hal {

namespace {
constexpr uint8_t REG_TD_STATUS = 0x02;
constexpr uint8_t REG_CTRL = 0x86;
constexpr uint8_t REG_PWR_MODE = 0xA5;
constexpr uint8_t REG_CHIP_ID = 0xA3;
constexpr uint8_t REG_FW_VER = 0xA6;

constexpr int kSwipeMin = 22;       // canvas pixels
constexpr int kTapSlop = 8;
constexpr uint32_t kLongMs = 650;
}  // namespace

bool Ft6336::begin(TwoWire& bus) {
  dev_.attach(&bus, kAddress);
  const int id = dev_.read8(REG_CHIP_ID);
  ok_ = id >= 0;
  if (ok_) {
    LOGI("TOUCH", "FocalTech chip 0x%02X fw 0x%02X", id, dev_.read8(REG_FW_VER) & 0xFF);
    activeMode();
  }
  return ok_;
}

void Ft6336::activeMode() {
  if (!ok_) return;
  dev_.write8(REG_PWR_MODE, 0x00);
  dev_.write8(REG_CTRL, 0x01);  // auto-drop to monitor mode when untouched
}

void Ft6336::monitorMode() {
  if (ok_) dev_.write8(REG_PWR_MODE, 0x01);
}

TouchEvent Ft6336::poll(uint32_t now) {
  TouchEvent ev;
  if (!ok_) return ev;
  uint8_t b[5];
  if (!dev_.read(REG_TD_STATUS, b, 5)) return ev;
  const int points = b[0] & 0x0F;
  const bool down = points >= 1 && points <= 2;
  if (down) {
    const int rx = ((b[1] & 0x0F) << 8) | b[2];
    const int ry = ((b[3] & 0x0F) << 8) | b[4];
    curX_ = rx / 2;
    curY_ = ry / 2;
    if (curX_ > 119) curX_ = 119;
    if (curY_ > 119) curY_ = 119;
    if (!down_) {
      down_ = true;
      longSent_ = false;
      startX_ = curX_;
      startY_ = curY_;
      downMs_ = now;
    } else if (!longSent_ && now - downMs_ > kLongMs && abs(curX_ - startX_) < kTapSlop &&
               abs(curY_ - startY_) < kTapSlop) {
      longSent_ = true;
      ev.gesture = Gesture::LongPress;
      ev.x = startX_;
      ev.y = startY_;
    }
    return ev;
  }
  if (!down_) return ev;
  down_ = false;  // released: classify
  if (longSent_) return ev;
  const int dx = curX_ - startX_, dy = curY_ - startY_;
  ev.x = startX_;
  ev.y = startY_;
  ev.dx = dx;
  ev.dy = dy;
  if (abs(dx) >= kSwipeMin && abs(dx) > abs(dy)) {
    ev.gesture = dx < 0 ? Gesture::SwipeLeft : Gesture::SwipeRight;
  } else if (abs(dy) >= kSwipeMin) {
    ev.gesture = dy < 0 ? Gesture::SwipeUp : Gesture::SwipeDown;
  } else if (abs(dx) < kTapSlop && abs(dy) < kTapSlop) {
    ev.gesture = Gesture::Tap;
  }
  return ev;
}

}  // namespace hal
