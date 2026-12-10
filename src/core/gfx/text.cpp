#include <string.h>

#include "core/gfx/fonts.h"
#include "core/gfx/palette.h"

namespace gfx {

namespace {
int glyphIndex(const Font& f, uint8_t ch) {
  if (f.upperOnly && ch >= 'a' && ch <= 'z') ch = static_cast<uint8_t>(ch - 32);
  int i = ch - f.first;
  if (i < 0 || i >= f.count || !f.widths[i]) i = f.fallback - f.first;
  return (i >= 0 && i < f.count && f.widths[i]) ? i : -1;
}
}  // namespace

int textWidth(const Font& f, const char* s, int scale) {
  int w = 0, n = 0;
  for (; *s; ++s) {
    const int g = glyphIndex(f, static_cast<uint8_t>(*s));
    if (g < 0) continue;
    w += f.widths[g];
    ++n;
  }
  if (n > 1) w += (n - 1) * f.spacing;
  return w * scale;
}

int drawText(Canvas& c, const Font& f, int x, int y, const char* s, uint8_t color, int scale) {
  for (; *s; ++s) {
    const int g = glyphIndex(f, static_cast<uint8_t>(*s));
    if (g < 0) continue;
    const int w = f.widths[g];
    const uint16_t* rows = f.rows + f.offsets[g];
    for (int ry = 0; ry < f.height; ++ry) {
      const uint16_t bits = rows[ry];
      if (!bits) continue;
      for (int rx = 0; rx < w; ++rx) {
        if (!(bits & (1u << (w - 1 - rx)))) continue;
        if (scale == 1) {
          c.pset(x + rx, y + ry, color);
        } else {
          c.fillRect(x + rx * scale, y + ry * scale, scale, scale, color);
        }
      }
    }
    x += (w + f.spacing) * scale;
  }
  return x - f.spacing * scale;
}

int drawTextAligned(Canvas& c, const Font& f, int x, int y, const char* s, uint8_t color, Align a, int scale) {
  const int w = textWidth(f, s, scale);
  if (a == Align::Center) x -= w / 2;
  if (a == Align::Right) x -= w;
  return drawText(c, f, x, y, s, color, scale);
}

void drawTextChroma(Canvas& c, const Font& f, int x, int y, const char* s, uint8_t color, int scale) {
  drawText(c, f, x - 1, y, s, col::MAGENTA, scale);
  drawText(c, f, x + 1, y, s, col::CYAN, scale);
  drawText(c, f, x, y, s, color, scale);
}

void drawTextShadow(Canvas& c, const Font& f, int x, int y, const char* s, uint8_t color, uint8_t shadow,
                    int scale) {
  drawText(c, f, x + scale, y + scale, s, shadow, scale);
  drawText(c, f, x, y, s, color, scale);
}

}  // namespace gfx
