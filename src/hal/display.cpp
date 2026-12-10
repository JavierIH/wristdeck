#include "hal/display.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "hal/log.h"

namespace hal {

namespace {
constexpr int kRowsPerChunk = 8;                       // fat rows per DMA chunk
constexpr int kWordsPerPanelRow = St7789::kWidth / 2;  // 2 pixels per uint32
constexpr size_t kChunkBytes = St7789::kWidth * 2 * kRowsPerChunk * 2;
static_assert(kChunkBytes <= St7789::kMaxChunkBytes, "chunk too large for the SPI bus config");
static_assert(gfx::kH % kRowsPerChunk == 0, "canvas height must be a multiple of the chunk");

inline uint16_t swap16(uint16_t v) { return static_cast<uint16_t>((v >> 8) | (v << 8)); }
}  // namespace

bool Display::begin(const BoardInfo& board) {
  for (auto& b : bufs_) {
    b = static_cast<uint32_t*>(heap_caps_malloc(kChunkBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (!b) {
      LOGE("TFT", "no DMA memory for line buffers");
      return false;
    }
  }
  if (!panel_.begin()) return false;
  bl_.begin(board.backlight);
  return true;
}

void Display::rebuildLut(const gfx::Palette& palette) {
  const uint8_t m = palette.master();
  for (int i = 0; i < 256; ++i) {
    gfx::Rgb c = palette.get(static_cast<uint8_t>(i));
    if (m != 255) {
      c.r = static_cast<uint8_t>((c.r * m) >> 8);
      c.g = static_cast<uint8_t>((c.g * m) >> 8);
      c.b = static_cast<uint8_t>((c.b * m) >> 8);
    }
    lut_[i] = swap16(gfx::toRgb565(c));
    // Scanline row: ~55 % brightness keeps colours but draws the CRT grid.
    gfx::Rgb d{static_cast<uint8_t>((c.r * 140) >> 8), static_cast<uint8_t>((c.g * 140) >> 8),
               static_cast<uint8_t>((c.b * 140) >> 8)};
    lutDim_[i] = swap16(gfx::toRgb565(d));
  }
  lutVersion_ = palette.version();
}

void Display::present(const gfx::Canvas& canvas, const gfx::Palette& palette) {
  if (panel_.asleep()) return;
  const uint32_t t0 = micros();
  if (lutVersion_ != palette.version()) rebuildLut(palette);

  panel_.beginPixels(0, 0, St7789::kWidth, St7789::kHeight);
  for (int chunk = 0; chunk < gfx::kH / kRowsPerChunk; ++chunk) {
    uint32_t* buf = bufs_[chunk & 1];
    panel_.throttle(1);  // the chunk that used `buf` two steps ago must be out
    for (int ly = 0; ly < kRowsPerChunk; ++ly) {
      const uint8_t* src = canvas.row(chunk * kRowsPerChunk + ly);
      uint32_t* row0 = buf + (ly * 2) * kWordsPerPanelRow;
      uint32_t* row1 = row0 + kWordsPerPanelRow;
      for (int x = 0; x < gfx::kW; ++x) {
        const uint32_t v = lut_[src[x]];
        row0[x] = v | (v << 16);
      }
      if (scanlines_) {
        for (int x = 0; x < gfx::kW; ++x) {
          const uint32_t v = lutDim_[src[x]];
          row1[x] = v | (v << 16);
        }
      } else {
        memcpy(row1, row0, kWordsPerPanelRow * sizeof(uint32_t));
      }
    }
    panel_.pushChunk(buf, kChunkBytes);
  }
  panel_.waitIdle();
  lastPresentUs_ = micros() - t0;
}

}  // namespace hal
