// =============================================================================
//  palette.h - the NEON-32 palette and 256-entry colour table
// -----------------------------------------------------------------------------
//  Index map:
//      0 ..  31   NEON-32 base colours (named below)
//     32 ..  47   ramp: sunset (purple -> magenta -> orange -> yellow)
//     48 ..  63   ramp: black -> cyan
//     64 ..  79   ramp: black -> neon green
//     80 ..  95   ramp: heat (black -> red -> orange -> white)
//     96 .. 111   ramp: black -> magenta
//    112 .. 127   ramp: greys
//    128 .. 255   free for apps (custom gradients, palette-cycling tricks)
//
//  A "master" level fades the whole screen without touching any entry, which
//  gives us free fade-in / fade-out transitions.
// =============================================================================
#pragma once

#include <stdint.h>

namespace gfx {

struct Rgb {
  uint8_t r = 0, g = 0, b = 0;
};

constexpr Rgb hex(uint32_t v) { return Rgb{uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}; }

namespace col {
enum : uint8_t {
  BLACK = 0,
  VOID,
  NIGHT,
  DEEP,
  INDIGO,
  PLUM,
  PURPLE,
  VIOLET,
  MAGENTA,
  HOTPINK,
  ROSE,
  RED,
  BLOOD,
  ORANGE,
  AMBER,
  YELLOW,
  LIME,
  GREEN,
  MATRIX,
  MOSS,
  TEAL,
  CYAN,
  ICE,
  SKY,
  BLUE,
  NAVY,
  WHITE,
  SILVER,
  STEEL,
  GRAPHITE,
  ASH,
  CREAM,
  kBaseCount
};

constexpr uint8_t RAMP_SUNSET = 32;
constexpr uint8_t RAMP_CYAN = 48;
constexpr uint8_t RAMP_GREEN = 64;
constexpr uint8_t RAMP_HEAT = 80;
constexpr uint8_t RAMP_MAGENTA = 96;
constexpr uint8_t RAMP_GRAY = 112;
constexpr uint8_t kRampLen = 16;
constexpr uint8_t APP = 128;
}  // namespace col

Rgb lerp(Rgb a, Rgb b, int t256);  // t256 in 0..256
uint16_t toRgb565(Rgb c);

class Palette {
 public:
  Palette() { loadDefault(); }

  void loadDefault();

  void set(uint8_t i, Rgb c) {
    c_[i] = c;
    ++ver_;
  }
  Rgb get(uint8_t i) const { return c_[i]; }
  const Rgb* data() const { return c_; }

  // Linear gradient a -> b over `count` entries starting at `start`.
  void ramp(uint8_t start, uint8_t count, Rgb a, Rgb b);
  // Gradient a -> b -> c.
  void ramp3(uint8_t start, uint8_t count, Rgb a, Rgb b, Rgb c);
  // Palette cycling: rotates `count` entries by `steps` (positive = forward).
  void rotate(uint8_t start, uint8_t count, int steps);

  void setMaster(uint8_t level) {
    if (level != master_) {
      master_ = level;
      ++ver_;
    }
  }
  uint8_t master() const { return master_; }

  // Changes every time any entry or the master level changes.
  uint32_t version() const { return ver_; }

 private:
  Rgb c_[256];
  uint8_t master_ = 255;
  uint32_t ver_ = 1;
};

// "One step darker" for each NEON-32 colour (identity elsewhere). Handy for
// shadows and for dimming whatever sits behind a pop-up.
const uint8_t* darkerTable();

}  // namespace gfx
