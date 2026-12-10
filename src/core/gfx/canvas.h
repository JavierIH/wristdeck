// =============================================================================
//  canvas.h - 120x120 indexed-colour framebuffer
// -----------------------------------------------------------------------------
//  The whole UI is drawn at 120x120 "fat pixels" (each one becomes a 2x2 block
//  on the 240x240 panel) with 8-bit palette indices. That is what makes the
//  look genuinely 8-bit, keeps the framebuffer at 14 KB and lets us animate by
//  rewriting the palette instead of redrawing (palette cycling).
//
//  Platform independent: no Arduino, builds on the host for tests/snapshots.
// =============================================================================
#pragma once

#include <stdint.h>
#include <string.h>

namespace gfx {

constexpr int kW = 120;
constexpr int kH = 120;

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

class Canvas {
 public:
  Canvas() { resetClip(); }

  uint8_t* pixels() { return px_; }
  const uint8_t* pixels() const { return px_; }
  uint8_t* row(int y) { return px_ + y * kW; }
  const uint8_t* row(int y) const { return px_ + y * kW; }

  void clear(uint8_t c) { memset(px_, c, sizeof(px_)); }

  // Clipping (all primitives honour it).
  void setClip(int x, int y, int w, int h);
  void resetClip() { setClip(0, 0, kW, kH); }
  Rect clip() const { return {cx0_, cy0_, cx1_ - cx0_, cy1_ - cy0_}; }

  void pset(int x, int y, uint8_t c) {
    if (x >= cx0_ && y >= cy0_ && x < cx1_ && y < cy1_) px_[y * kW + x] = c;
  }
  uint8_t pget(int x, int y) const {
    return (x >= 0 && y >= 0 && x < kW && y < kH) ? px_[y * kW + x] : 0;
  }

  void hline(int x0, int x1, int y, uint8_t c);
  void vline(int x, int y0, int y1, uint8_t c);
  void line(int x0, int y0, int x1, int y1, uint8_t c);
  void rect(int x, int y, int w, int h, uint8_t c);
  void fillRect(int x, int y, int w, int h, uint8_t c);
  void circle(int cx, int cy, int r, uint8_t c);
  void fillCircle(int cx, int cy, int r, uint8_t c);

  // Ordered (Bayer 4x4) dithering: level 0 draws nothing, 16 is solid.
  void ditherRect(int x, int y, int w, int h, uint8_t c, int level);
  static bool bayer(int x, int y, int level);

  // Remaps every pixel through a 256-entry table inside a rectangle
  // (used for darkening, tinting and "ghost" effects).
  void remapRect(int x, int y, int w, int h, const uint8_t* table);

  // Copies another canvas through a per-pixel mask callback-free path.
  void copyFrom(const Canvas& other) { memcpy(px_, other.px_, sizeof(px_)); }

 private:
  uint8_t px_[kW * kH];
  int cx0_ = 0, cy0_ = 0, cx1_ = kW, cy1_ = kH;
};

}  // namespace gfx
