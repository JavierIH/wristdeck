#include "hal/st7789.h"

#include <Arduino.h>
#include <driver/spi_master.h>
#include <math.h>
#include <soc/gpio_reg.h>
#include <string.h>

#include "hal/board.h"
#include "hal/log.h"

namespace hal {

namespace {

// ST7789 command set (subset)
constexpr uint8_t SWRESET = 0x01;
constexpr uint8_t SLPIN = 0x10;
constexpr uint8_t SLPOUT = 0x11;
constexpr uint8_t NORON = 0x13;
constexpr uint8_t INVON = 0x21;
constexpr uint8_t DISPOFF = 0x28;
constexpr uint8_t DISPON = 0x29;
constexpr uint8_t CASET = 0x2A;
constexpr uint8_t RASET = 0x2B;
constexpr uint8_t RAMWR = 0x2C;
constexpr uint8_t MADCTL = 0x36;
constexpr uint8_t COLMOD = 0x3A;
constexpr uint8_t PORCTRL = 0xB2;
constexpr uint8_t GCTRL = 0xB7;
constexpr uint8_t VCOMS = 0xBB;
constexpr uint8_t LCMCTRL = 0xC0;
constexpr uint8_t VDVVRHEN = 0xC2;
constexpr uint8_t VRHS = 0xC3;
constexpr uint8_t VDVSET = 0xC4;
constexpr uint8_t FRCTR2 = 0xC6;
constexpr uint8_t PWCTRL1 = 0xD0;
constexpr uint8_t PVGAMCTRL = 0xE0;
constexpr uint8_t NVGAMCTRL = 0xE1;

constexpr uint8_t MADCTL_MY = 0x80;
constexpr uint8_t MADCTL_MX = 0x40;
constexpr uint8_t MADCTL_BGR = 0x08;

constexpr int kRowOffset = 80;  // see header: panel mounted upside down

constexpr spi_host_device_t kHost = SPI3_HOST;  // a.k.a. VSPI

// The DC line is driven from the SPI pre-transfer callback: t->user carries
// the level (0 = command, 1 = data). It runs in the SPI ISR, so it pokes the
// GPIO set/clear registers directly (IRAM-safe, also while flash is busy).
static_assert(pins::kTftDc < 32, "DC must live in the first GPIO bank");
void IRAM_ATTR preTransfer(spi_transaction_t* t) {
  if (reinterpret_cast<uintptr_t>(t->user)) {
    REG_WRITE(GPIO_OUT_W1TS_REG, 1u << pins::kTftDc);
  } else {
    REG_WRITE(GPIO_OUT_W1TC_REG, 1u << pins::kTftDc);
  }
}

// Transactions for queued pixel chunks (two in flight at most).
spi_transaction_t gChunkTrans[2];
int gChunkNext = 0;

}  // namespace

bool St7789::begin(uint32_t spiHz) {
  gpio_config_t dc = {};
  dc.pin_bit_mask = 1ull << pins::kTftDc;
  dc.mode = GPIO_MODE_OUTPUT;
  gpio_config(&dc);

  spi_bus_config_t bus = {};
  bus.mosi_io_num = pins::kTftMosi;
  bus.miso_io_num = -1;
  bus.sclk_io_num = pins::kTftSclk;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = kMaxChunkBytes;
  esp_err_t err = spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO);
  if (err != ESP_OK) {
    LOGE("TFT", "spi_bus_initialize failed: %d", err);
    return false;
  }

  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = static_cast<int>(spiHz);
  dev.mode = 0;
  dev.spics_io_num = pins::kTftCs;
  dev.queue_size = 4;
  dev.pre_cb = preTransfer;
  // Write-only link: half duplex lifts the 26.6 MHz full-duplex limit of the GPIO matrix.
  dev.flags = SPI_DEVICE_HALFDUPLEX | SPI_DEVICE_NO_DUMMY;
  spi_device_handle_t handle = nullptr;
  err = spi_bus_add_device(kHost, &dev, &handle);
  if (err != ESP_OK) {
    LOGE("TFT", "spi_bus_add_device failed: %d", err);
    return false;
  }
  spi_ = handle;

  // ---- Panel init (values from the panel vendor / LilyGO reference) -------
  command(SWRESET);
  delay(150);
  command(SLPOUT);
  delay(120);
  command(NORON);
  const uint8_t madctl = MADCTL_MX | MADCTL_MY | MADCTL_BGR;
  commandWithData(MADCTL, &madctl, 1);
  const uint8_t colmod = 0x55;  // 16 bit/pixel
  commandWithData(COLMOD, &colmod, 1);
  const uint8_t porch[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
  commandWithData(PORCTRL, porch, sizeof(porch));
  const uint8_t gate = 0x35;
  commandWithData(GCTRL, &gate, 1);
  const uint8_t vcom = 0x28;
  commandWithData(VCOMS, &vcom, 1);
  const uint8_t lcm = 0x0C;
  commandWithData(LCMCTRL, &lcm, 1);
  const uint8_t vdv[] = {0x01, 0xFF};
  commandWithData(VDVVRHEN, vdv, sizeof(vdv));
  const uint8_t vrh = 0x10;
  commandWithData(VRHS, &vrh, 1);
  const uint8_t vdvs = 0x20;
  commandWithData(VDVSET, &vdvs, 1);
  const uint8_t frame = 0x0F;  // 60 Hz
  commandWithData(FRCTR2, &frame, 1);
  const uint8_t pwr[] = {0xA4, 0xA1};
  commandWithData(PWCTRL1, pwr, sizeof(pwr));
  const uint8_t pgam[] = {0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0E, 0x12, 0x14, 0x17};
  commandWithData(PVGAMCTRL, pgam, sizeof(pgam));
  const uint8_t ngam[] = {0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x31, 0x54, 0x47, 0x0E, 0x1C, 0x17, 0x1B, 0x1E};
  commandWithData(NVGAMCTRL, ngam, sizeof(ngam));
  command(INVON);

  fill(0x0000);  // clear the garbage in GRAM before the panel shows it
  command(DISPON);
  delay(20);
  lastSleepOutMs_ = millis();
  asleep_ = false;
  return true;
}

void St7789::command(uint8_t cmd) {
  waitIdle();
  spi_transaction_t t = {};
  t.length = 8;
  t.tx_buffer = &cmd;
  t.user = reinterpret_cast<void*>(0);
  spi_device_polling_transmit(static_cast<spi_device_handle_t>(spi_), &t);
}

void St7789::data(const uint8_t* bytes, size_t len) {
  if (!len) return;
  waitIdle();
  spi_transaction_t t = {};
  t.length = len * 8;
  t.tx_buffer = bytes;
  t.user = reinterpret_cast<void*>(1);
  spi_device_polling_transmit(static_cast<spi_device_handle_t>(spi_), &t);
}

void St7789::commandWithData(uint8_t cmd, const uint8_t* bytes, size_t len) {
  command(cmd);
  data(bytes, len);
}

void St7789::beginPixels(int x, int y, int w, int h) {
  const int x1 = x + w - 1;
  const int y0 = y + kRowOffset;
  const int y1 = y0 + h - 1;
  const uint8_t ca[] = {uint8_t(x >> 8), uint8_t(x), uint8_t(x1 >> 8), uint8_t(x1)};
  const uint8_t ra[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
  commandWithData(CASET, ca, sizeof(ca));
  commandWithData(RASET, ra, sizeof(ra));
  command(RAMWR);
}

void St7789::drainOne() {
  spi_transaction_t* done = nullptr;
  spi_device_get_trans_result(static_cast<spi_device_handle_t>(spi_), &done, portMAX_DELAY);
  --inFlight_;
}

void St7789::pushChunk(const void* px, size_t bytes) {
  if (!bytes) return;
  if (inFlight_ >= 2) drainOne();
  spi_transaction_t& t = gChunkTrans[gChunkNext];
  gChunkNext ^= 1;
  memset(&t, 0, sizeof(t));
  t.length = bytes * 8;
  t.tx_buffer = px;
  t.user = reinterpret_cast<void*>(1);
  spi_device_queue_trans(static_cast<spi_device_handle_t>(spi_), &t, portMAX_DELAY);
  ++inFlight_;
}

void St7789::waitIdle() { throttle(0); }

void St7789::throttle(int maxInFlight) {
  while (inFlight_ > maxInFlight) drainOne();
}

void St7789::fill(uint16_t rgb565) {
  static uint16_t line[kWidth * 8];
  const uint16_t be = static_cast<uint16_t>((rgb565 >> 8) | (rgb565 << 8));
  for (auto& p : line) p = be;
  beginPixels(0, 0, kWidth, kHeight);
  for (int y = 0; y < kHeight; y += 8) pushChunk(line, sizeof(line));
  waitIdle();
}

void St7789::sleep() {
  if (asleep_) return;
  command(DISPOFF);
  command(SLPIN);
  asleep_ = true;
}

void St7789::wake() {
  if (!asleep_) return;
  command(SLPOUT);
  delay(120);  // datasheet: wait 120 ms after SLPOUT before the next command
  command(DISPON);
  lastSleepOutMs_ = millis();
  asleep_ = false;
}

// ---- Backlight -------------------------------------------------------------------

bool Backlight::begin(int pin) {
  pin_ = pin;
  if (pin_ < 0) return false;
  if (!ledcAttach(pin_, 1000, 8)) {
    LOGE("BL", "ledcAttach(%d) failed", pin_);
    pin_ = -1;
    return false;
  }
  ledcWrite(pin_, 0);
  return true;
}

void Backlight::set(uint8_t level) {
  level_ = level;
  if (pin_ < 0) return;
  // Perceptual curve: duty = 255 * (level/255)^2.2, but never 0 for level > 0.
  uint32_t duty = 0;
  if (level) {
    duty = static_cast<uint32_t>(powf(level / 255.0f, 2.2f) * 255.0f + 0.5f);
    if (duty < 1) duty = 1;
  }
  ledcWrite(pin_, duty);
}

}  // namespace hal
