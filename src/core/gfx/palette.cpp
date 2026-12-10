#include "core/gfx/palette.h"

namespace gfx {

namespace {

constexpr Rgb kNeon32[col::kBaseCount] = {
    hex(0x000000),  // BLACK
    hex(0x0B0B16),  // VOID
    hex(0x141433),  // NIGHT
    hex(0x1F1B4D),  // DEEP
    hex(0x2E2A75),  // INDIGO
    hex(0x4A1D6E),  // PLUM
    hex(0x7B2FBE),  // PURPLE
    hex(0xB04CFF),  // VIOLET
    hex(0xFF2BD6),  // MAGENTA
    hex(0xFF5FA8),  // HOTPINK
    hex(0xFF9BC8),  // ROSE
    hex(0xFF2A3D),  // RED
    hex(0x8F1030),  // BLOOD
    hex(0xFF7A1A),  // ORANGE
    hex(0xFFB000),  // AMBER
    hex(0xFFE94A),  // YELLOW
    hex(0xB6FF2E),  // LIME
    hex(0x2DFF6A),  // GREEN
    hex(0x00B341),  // MATRIX
    hex(0x0B5A2A),  // MOSS
    hex(0x00A3A3),  // TEAL
    hex(0x00F0FF),  // CYAN
    hex(0x8CF6FF),  // ICE
    hex(0x3D8BFF),  // SKY
    hex(0x2440FF),  // BLUE
    hex(0x0F1F8A),  // NAVY
    hex(0xFFFFFF),  // WHITE
    hex(0xC6CBE0),  // SILVER
    hex(0x7C83A6),  // STEEL
    hex(0x454A66),  // GRAPHITE
    hex(0x2A2D40),  // ASH
    hex(0xFFF3D6),  // CREAM
};

struct DarkerTable {
  uint8_t t[256];
  constexpr DarkerTable() : t() {
    for (int i = 0; i < 256; ++i) t[i] = static_cast<uint8_t>(i);
    using namespace col;
    t[VOID] = BLACK;
    t[NIGHT] = VOID;
    t[DEEP] = NIGHT;
    t[INDIGO] = DEEP;
    t[PLUM] = DEEP;
    t[PURPLE] = PLUM;
    t[VIOLET] = PURPLE;
    t[MAGENTA] = PURPLE;
    t[HOTPINK] = MAGENTA;
    t[ROSE] = HOTPINK;
    t[RED] = BLOOD;
    t[BLOOD] = PLUM;
    t[ORANGE] = RED;
    t[AMBER] = ORANGE;
    t[YELLOW] = AMBER;
    t[LIME] = GREEN;
    t[GREEN] = MATRIX;
    t[MATRIX] = MOSS;
    t[MOSS] = VOID;
    t[TEAL] = NAVY;
    t[CYAN] = TEAL;
    t[ICE] = CYAN;
    t[SKY] = BLUE;
    t[BLUE] = NAVY;
    t[NAVY] = NIGHT;
    t[WHITE] = SILVER;
    t[SILVER] = STEEL;
    t[STEEL] = GRAPHITE;
    t[GRAPHITE] = ASH;
    t[ASH] = VOID;
    t[CREAM] = SILVER;
    // Ramps: shift down by two steps, clamping at the ramp start.
    for (int r = 32; r < 128; r += 16) {
      for (int k = 0; k < 16; ++k) t[r + k] = static_cast<uint8_t>(r + (k >= 2 ? k - 2 : 0));
    }
  }
};
constexpr DarkerTable kDarkerTable{};

}  // namespace

const uint8_t* darkerTable() { return kDarkerTable.t; }

Rgb lerp(Rgb a, Rgb b, int t) {
  if (t < 0) t = 0;
  if (t > 256) t = 256;
  return Rgb{uint8_t(a.r + (((b.r - a.r) * t) >> 8)), uint8_t(a.g + (((b.g - a.g) * t) >> 8)),
             uint8_t(a.b + (((b.b - a.b) * t) >> 8))};
}

uint16_t toRgb565(Rgb c) {
  return static_cast<uint16_t>(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
}

void Palette::loadDefault() {
  for (int i = 0; i < 256; ++i) c_[i] = Rgb{};
  for (int i = 0; i < col::kBaseCount; ++i) c_[i] = kNeon32[i];

  using namespace col;
  ramp3(RAMP_SUNSET, 8, hex(0x2A0845), hex(0x9B1F9E), hex(0xFF2BD6));
  ramp3(RAMP_SUNSET + 8, 8, hex(0xFF4A8D), hex(0xFF8A1A), hex(0xFFE94A));
  ramp(RAMP_CYAN, kRampLen, hex(0x000000), kNeon32[CYAN]);
  ramp(RAMP_GREEN, kRampLen, hex(0x000000), kNeon32[GREEN]);
  ramp3(RAMP_HEAT, 8, hex(0x000000), hex(0x8F1030), hex(0xFF2A3D));
  ramp3(RAMP_HEAT + 8, 8, hex(0xFF5A1A), hex(0xFFB000), hex(0xFFFFFF));
  ramp(RAMP_MAGENTA, kRampLen, hex(0x000000), kNeon32[MAGENTA]);
  ramp(RAMP_GRAY, kRampLen, hex(0x000000), hex(0xFFFFFF));
  master_ = 255;
  ++ver_;
}

void Palette::ramp(uint8_t start, uint8_t count, Rgb a, Rgb b) {
  if (!count) return;
  for (int i = 0; i < count; ++i) {
    const int t = count == 1 ? 0 : (i * 256) / (count - 1);
    c_[(start + i) & 0xFF] = lerp(a, b, t);
  }
  ++ver_;
}

void Palette::ramp3(uint8_t start, uint8_t count, Rgb a, Rgb b, Rgb c) {
  if (count < 3) {
    ramp(start, count, a, c);
    return;
  }
  const int half = count / 2;
  ramp(start, static_cast<uint8_t>(half + 1), a, b);
  ramp(static_cast<uint8_t>(start + half), static_cast<uint8_t>(count - half), b, c);
}

void Palette::rotate(uint8_t start, uint8_t count, int steps) {
  if (count < 2) return;
  steps %= count;
  if (steps < 0) steps += count;
  if (!steps) return;
  Rgb tmp[256];
  for (int i = 0; i < count; ++i) tmp[i] = c_[(start + i) & 0xFF];
  for (int i = 0; i < count; ++i) c_[(start + (i + steps) % count) & 0xFF] = tmp[i];
  ++ver_;
}

}  // namespace gfx
