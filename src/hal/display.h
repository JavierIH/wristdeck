// =============================================================================
//  display.h - turns the indexed 120x120 canvas into photons
// -----------------------------------------------------------------------------
//  present() expands every fat pixel to 2x2 panel pixels through a 256-entry
//  RGB565 lookup table (rebuilt only when the palette changes) and streams the
//  result over SPI DMA in 15 chunks, double-buffered.
//
//  Optional CRT mode: the second panel row of each fat pixel uses a darker
//  table, which draws faint scanlines for free.
// =============================================================================
#pragma once

#include <stdint.h>

#include "core/gfx/canvas.h"
#include "core/gfx/palette.h"
#include "hal/board.h"
#include "hal/st7789.h"

namespace hal {

class Display {
 public:
  bool begin(const BoardInfo& board);

  void present(const gfx::Canvas& canvas, const gfx::Palette& palette);

  void setScanlines(bool on) {
    if (on != scanlines_) {
      scanlines_ = on;
      lutVersion_ = 0;
    }
  }
  bool scanlines() const { return scanlines_; }

  void sleep() { panel_.sleep(); }
  void wake() { panel_.wake(); }
  bool asleep() const { return panel_.asleep(); }

  Backlight& backlight() { return bl_; }
  uint32_t lastPresentMicros() const { return lastPresentUs_; }

 private:
  void rebuildLut(const gfx::Palette& palette);

  St7789 panel_;
  Backlight bl_;
  uint16_t lut_[256] = {};
  uint16_t lutDim_[256] = {};
  uint32_t lutVersion_ = 0;
  uint32_t* bufs_[2] = {nullptr, nullptr};
  bool scanlines_ = false;
  uint32_t lastPresentUs_ = 0;
};

}  // namespace hal
