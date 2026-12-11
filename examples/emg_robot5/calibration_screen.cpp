#include "calibration_screen.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "hardware/spi.h"
#include "pico/stdlib.h"

namespace robot5 {
namespace {
constexpr int kWidth = 128;
constexpr int kPages = 8;
// Pololu 3pi+ 2040 SH1106 wiring. GP0 is shared with Button C.
constexpr unsigned kDataCommand = 0, kReset = 1, kClock = 2, kData = 3;

void Transfer(bool data, const uint8_t* bytes, size_t count) {
  gpio_put(kDataCommand, data);
  spi_write_blocking(spi0, bytes, count);
}
void BeginTransfer() {
  gpio_set_function(kClock, GPIO_FUNC_SPI);
  gpio_set_function(kData, GPIO_FUNC_SPI);
  gpio_set_function(kDataCommand, GPIO_FUNC_SIO);
  gpio_set_dir(kDataCommand, GPIO_OUT);
}
void EndTransfer() {
  gpio_set_function(kDataCommand, GPIO_FUNC_NULL);
  gpio_set_function(kData, GPIO_FUNC_NULL);
  gpio_set_function(kClock, GPIO_FUNC_SIO);
}
void Show(const uint8_t (&pixels)[kPages][kWidth]) {
  BeginTransfer();
  for (unsigned page = 0; page < kPages; ++page) {
    // The visible 128 pixels start at column 2 of SH1106 display RAM.
    const uint8_t address[] = {static_cast<uint8_t>(0xb0 | page), 0x10, 0x02};
    Transfer(false, address, sizeof(address));
    Transfer(true, pixels[page], sizeof(pixels[page]));
  }
  EndTransfer();
}

// Column bitmaps for the uppercase glyphs used in the calibration screens.
constexpr uint8_t kLetters[26][5] = {
    {0x7e, 0x11, 0x11, 0x11, 0x7e}, {0x7f, 0x49, 0x49, 0x49, 0x36},
    {0x3e, 0x41, 0x41, 0x41, 0x22}, {0x7f, 0x41, 0x41, 0x22, 0x1c},
    {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x09, 0x09, 0x09, 0x01},
    {0x3e, 0x41, 0x49, 0x49, 0x7a}, {0x7f, 0x08, 0x08, 0x08, 0x7f},
    {0x41, 0x41, 0x7f, 0x41, 0x41}, {0x20, 0x40, 0x41, 0x3f, 0x01},
    {0x7f, 0x08, 0x14, 0x22, 0x41}, {0x7f, 0x40, 0x40, 0x40, 0x40},
    {0x7f, 0x02, 0x0c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f},
    {0x3e, 0x41, 0x41, 0x41, 0x3e}, {0x7f, 0x09, 0x09, 0x09, 0x06},
    {0x3e, 0x41, 0x51, 0x21, 0x5e}, {0x7f, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7f, 0x01, 0x01},
    {0x3f, 0x40, 0x40, 0x40, 0x3f}, {0x0f, 0x30, 0x40, 0x30, 0x0f},
    {0x3f, 0x40, 0x38, 0x40, 0x3f}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x03, 0x04, 0x78, 0x04, 0x03}, {0x61, 0x51, 0x49, 0x45, 0x43},
};
constexpr uint8_t kDigits[10][5] = {
    {0x3e, 0x45, 0x49, 0x51, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4b, 0x31},
    {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1e},
};
const uint8_t* Glyph(char ch) {
  constexpr static uint8_t space[5] = {}, period[5] = {0, 0x60, 0x60, 0, 0},
                           colon[5] = {0, 0x36, 0x36, 0, 0},
                           slash[5] = {0x20, 0x10, 0x08, 0x04, 0x02};
  if (ch >= 'A' && ch <= 'Z') return kLetters[ch - 'A'];
  if (ch >= '0' && ch <= '9') return kDigits[ch - '0'];
  if (ch == '.') return period;
  if (ch == ':') return colon;
  if (ch == '/') return slash;
  return space;
}
void Draw(uint8_t (&pixels)[kPages][kWidth], const char* text, int top, int scale) {
  const int width = 6 * scale;
  const int length = std::min<int>(std::strlen(text), kWidth / width);
  const int left = (kWidth - length * width + scale) / 2;
  for (int i = 0; i < length; ++i) {
    const auto* glyph = Glyph(text[i]);
    for (int row = 0; row < 7 * scale; ++row) {
      for (int col = 0; col < 5 * scale; ++col) {
        if (glyph[col / scale] & (1 << (row / scale))) {
          const int y = top + row;
          pixels[y / 8][left + i * width + col] |= 1 << (y % 8);
        }
      }
    }
  }
}
}  // namespace

CalibrationScreen MakeCalibrationScreen(const EmgOutput& output, bool emg_ready, bool model_ok) {
  if (!model_ok) return {"ROBOT5", "ERROR", "MODEL INIT FAILED", "CHECK TERMINAL"};
  if (output.state == EMG_STATE_FITTING) {
    return {"CALIBRATION 5/5", "FITTING", "CALCULATING MODEL", "PLEASE WAIT"};
  }
  if (output.state == EMG_STATE_DRIVING) {
    if (output.pretrained_drive) return {"ROBOT5", "READY", "PRETRAINED MODEL", "A: CALIBRATE"};
    return {"CALIBRATION DONE", "READY", "VIEW LIVE IN TERMINAL", "A: RECALIBRATE"};
  }
  static constexpr const char* poses[] = {"RELAX", "FIST", "OPEN", "FLEX", "EXTEND"};
  static constexpr const char* hints[] = {"REST YOUR HAND", "SQUEEZE FIRMLY", "OPEN YOUR HAND",
                                          "BEND WRIST IN", "BEND WRIST BACK"};
  const unsigned motion = std::min<unsigned>(output.calibration_motion, 4);
  CalibrationScreen screen{};
  std::snprintf(screen.title, sizeof(screen.title), "CALIBRATION %u/5", motion + 1);
  std::strcpy(screen.pose, poses[motion]);
  std::strcpy(screen.hint, hints[motion]);
  if (output.state == EMG_STATE_RECORDING && emg_ready) {
    const unsigned tenths = (output.samples_remaining + 19) / 20;
    std::snprintf(screen.footer, sizeof(screen.footer), "HOLD FOR %u.%u S", tenths / 10, tenths % 10);
  } else {
    std::strcpy(screen.footer, emg_ready ? "PRESS A TO RECORD" : "WAITING FOR MYO");
  }
  return screen;
}

void CalibrationDisplay::Init() {
  spi_init(spi0, 4000000);
  gpio_init(kDataCommand);
  gpio_init(kClock);
  gpio_set_dir(kClock, GPIO_OUT);
  gpio_init(kReset);
  gpio_put(kReset, true);
  gpio_set_dir(kReset, GPIO_OUT);
  sleep_ms(20);
  gpio_put(kReset, false);
  sleep_us(10);
  gpio_put(kReset, true);
  sleep_us(10);
  const uint8_t setup[] = {0xae, 0xa1, 0xc8, 0x81, 0xff, 0xa6};
  BeginTransfer();
  Transfer(false, setup, sizeof(setup));
  EndTransfer();
  const uint8_t empty[kPages][kWidth]{};
  Show(empty);
  const uint8_t on = 0xaf;
  BeginTransfer();
  Transfer(false, &on, 1);
  EndTransfer();
}
void CalibrationDisplay::Update(const CalibrationScreen& screen) {
  if (std::memcmp(&previous_, &screen, sizeof(screen)) == 0) return;
  previous_ = screen;
  uint8_t pixels[kPages][kWidth]{};
  Draw(pixels, screen.title, 3, 1);
  Draw(pixels, screen.pose, 18, 2);
  Draw(pixels, screen.hint, 39, 1);
  Draw(pixels, screen.footer, 54, 1);
  Show(pixels);
}
}  // namespace robot5
