#include "core/gfx/canvas.h"

#include <stdlib.h>

namespace gfx {

namespace {
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }

// Classic 4x4 Bayer matrix, values 0..15.
constexpr uint8_t kBayer4[4][4] = {
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
};
}  // namespace

void Canvas::setClip(int x, int y, int w, int h) {
  cx0_ = imax(0, x);
  cy0_ = imax(0, y);
  cx1_ = imin(kW, x + w);
  cy1_ = imin(kH, y + h);
  if (cx1_ < cx0_) cx1_ = cx0_;
  if (cy1_ < cy0_) cy1_ = cy0_;
}

void Canvas::hline(int x0, int x1, int y, uint8_t c) {
  if (y < cy0_ || y >= cy1_) return;
  if (x0 > x1) {
    const int t = x0;
    x0 = x1;
    x1 = t;
  }
  x0 = imax(x0, cx0_);
  x1 = imin(x1, cx1_ - 1);
  if (x0 > x1) return;
  memset(px_ + y * kW + x0, c, x1 - x0 + 1);
}

void Canvas::vline(int x, int y0, int y1, uint8_t c) {
  if (x < cx0_ || x >= cx1_) return;
  if (y0 > y1) {
    const int t = y0;
    y0 = y1;
    y1 = t;
  }
  y0 = imax(y0, cy0_);
  y1 = imin(y1, cy1_ - 1);
  for (int y = y0; y <= y1; ++y) px_[y * kW + x] = c;
}

void Canvas::line(int x0, int y0, int x1, int y1, uint8_t c) {
  const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    pset(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void Canvas::rect(int x, int y, int w, int h, uint8_t c) {
  if (w <= 0 || h <= 0) return;
  hline(x, x + w - 1, y, c);
  hline(x, x + w - 1, y + h - 1, c);
  vline(x, y, y + h - 1, c);
  vline(x + w - 1, y, y + h - 1, c);
}

void Canvas::fillRect(int x, int y, int w, int h, uint8_t c) {
  for (int yy = y; yy < y + h; ++yy) hline(x, x + w - 1, yy, c);
}

void Canvas::circle(int cx, int cy, int r, uint8_t c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    pset(cx + x, cy + y, c);
    pset(cx + y, cy + x, c);
    pset(cx - y, cy + x, c);
    pset(cx - x, cy + y, c);
    pset(cx - x, cy - y, c);
    pset(cx - y, cy - x, c);
    pset(cx + y, cy - x, c);
    pset(cx + x, cy - y, c);
    ++y;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      --x;
      err += 2 * (y - x) + 1;
    }
  }
}

void Canvas::fillCircle(int cx, int cy, int r, uint8_t c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    hline(cx - x, cx + x, cy + y, c);
    hline(cx - x, cx + x, cy - y, c);
    hline(cx - y, cx + y, cy + x, c);
    hline(cx - y, cx + y, cy - x, c);
    ++y;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      --x;
      err += 2 * (y - x) + 1;
    }
  }
}

bool Canvas::bayer(int x, int y, int level) { return kBayer4[y & 3][x & 3] < level; }

void Canvas::ditherRect(int x, int y, int w, int h, uint8_t c, int level) {
  if (level <= 0) return;
  const int x0 = imax(x, cx0_), x1 = imin(x + w, cx1_);
  const int y0 = imax(y, cy0_), y1 = imin(y + h, cy1_);
  for (int yy = y0; yy < y1; ++yy) {
    uint8_t* r = px_ + yy * kW;
    for (int xx = x0; xx < x1; ++xx) {
      if (kBayer4[yy & 3][xx & 3] < level) r[xx] = c;
    }
  }
}

void Canvas::remapRect(int x, int y, int w, int h, const uint8_t* table) {
  const int x0 = imax(x, cx0_), x1 = imin(x + w, cx1_);
  const int y0 = imax(y, cy0_), y1 = imin(y + h, cy1_);
  for (int yy = y0; yy < y1; ++yy) {
    uint8_t* r = px_ + yy * kW;
    for (int xx = x0; xx < x1; ++xx) r[xx] = table[r[xx]];
  }
}

}  // namespace gfx
