// =============================================================================
//  st7789.h - ST7789V 240x240 IPS panel over SPI with DMA
// -----------------------------------------------------------------------------
//  Minimal on purpose: the UI renders into its own indexed framebuffer, so the
//  panel only needs "open a window" and "stream pixels". Pixel data is queued
//  to the SPI DMA engine; while one chunk is on the wire the CPU fills the next.
//
//  Panel quirks on the T-Watch 2020 (all revisions):
//    * mounted upside down -> MADCTL MX|MY, which moves the visible 240 rows
//      to the bottom of the 320-row controller RAM (row offset 80)
//    * BGR sub-pixel order, display inversion ON (IPS)
//    * no MISO, no reset line: software reset only
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace hal {

class St7789 {
 public:
  static constexpr int kWidth = 240;
  static constexpr int kHeight = 240;
  // Largest single DMA chunk, in bytes (16 full rows).
  static constexpr size_t kMaxChunkBytes = kWidth * 16 * 2;

  bool begin(uint32_t spiHz = 40000000);

  // Opens the drawing window; following pushChunk() calls fill it row-major.
  void beginPixels(int x, int y, int w, int h);

  // Queues `bytes` of big-endian RGB565 pixels for DMA. The buffer must stay
  // untouched until a later pushChunk()/waitIdle() reports it done: with two
  // alternating buffers, pushChunk() blocks until the older one is free.
  void pushChunk(const void* data, size_t bytes);

  // Blocks until every queued chunk has been clocked out.
  void waitIdle();

  // Blocks until at most `maxInFlight` chunks are still queued. Call it before
  // refilling a buffer that an older chunk may still be reading.
  void throttle(int maxInFlight);

  // Panel power: sleep() = DISPOFF + SLPIN (~10 uA), wake() = SLPOUT + DISPON.
  void sleep();
  void wake();
  bool asleep() const { return asleep_; }

  // Fills the whole panel with one RGB565 colour (blocking, used at boot).
  void fill(uint16_t rgb565);

 private:
  void command(uint8_t cmd);
  void data(const uint8_t* bytes, size_t len);
  void commandWithData(uint8_t cmd, const uint8_t* bytes, size_t len);
  void drainOne();

  void* spi_ = nullptr;  // spi_device_handle_t
  int inFlight_ = 0;
  bool asleep_ = false;
  uint32_t lastSleepOutMs_ = 0;
};

// PWM backlight with a perceptual (gamma 2.2) brightness curve.
class Backlight {
 public:
  bool begin(int pin);
  // level: 0 (off) .. 255 (full), perceptually linear.
  void set(uint8_t level);
  uint8_t level() const { return level_; }

 private:
  int pin_ = -1;
  uint8_t level_ = 0;
};

}  // namespace hal
