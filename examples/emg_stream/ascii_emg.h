#ifndef EMG_STREAM_ASCII_EMG_H_
#define EMG_STREAM_ASCII_EMG_H_
#include <stddef.h>
#include <stdint.h>

namespace emg_stream {
// Eight signed RAW integers, optionally preceded by one uint32 counter.
// Commas separate fields; space, CR, LF or tab terminate a sample.
class AsciiEmgParser {
 public:
  enum class Event { kNone, kSample, kInvalid };
  void Reset() { size_ = 0; overflow_ = false; has_counter_ = false; counter_ = 0; }
  bool has_counter() const { return has_counter_; }
  uint32_t counter() const { return counter_; }
  Event Push(uint8_t byte, int8_t sample[8]) {
    if (byte == ' ' || byte == '\r' || byte == '\n' || byte == '\t') {
      if (!size_ && !overflow_) return Event::kNone;
      // The receiver interleaves A,counter,x,y,z accelerometer records.
      if (!overflow_ && size_ >= 2 && frame_[0] == 'A' && frame_[1] == ',') {
        size_ = 0;
        return Event::kNone;
      }
      const bool valid = !overflow_ && Decode(sample);
      size_ = 0; overflow_ = false;
      return valid ? Event::kSample : Event::kInvalid;
    }
    if (size_ < sizeof(frame_)) frame_[size_++] = byte;
    else overflow_ = true;
    return Event::kNone;
  }
 private:
  bool Decode(int8_t sample[8]) {
    size_t pos = 0;
    unsigned commas = 0;
    for (size_t i = 0; i < size_; ++i) if (frame_[i] == ',') ++commas;
    if (commas != 7 && commas != 8) return false;
    const bool has_counter = commas == 8;
    uint32_t counter = 0;
    if (has_counter) {
      while (pos < size_ && frame_[pos] >= '0' && frame_[pos] <= '9') {
        const uint32_t digit = frame_[pos++] - '0';
        if (counter > (UINT32_MAX - digit) / 10) return false;
        counter = counter * 10 + digit;
      }
      if (pos == 0 || pos == size_ || frame_[pos++] != ',') return false;
    }
    for (int channel = 0; channel < 8; ++channel) {
      bool negative = false;
      if (pos < size_ && (frame_[pos] == '-' || frame_[pos] == '+'))
        negative = frame_[pos++] == '-';
      const size_t digits = pos;
      int value = 0;
      while (pos < size_ && frame_[pos] >= '0' && frame_[pos] <= '9') {
        value = value * 10 + frame_[pos++] - '0';
        if (value > 128) return false;  // Bound arithmetic before overflow.
      }
      if (digits == pos || (!negative && value > 127)) return false;
      sample[channel] = static_cast<int8_t>(negative ? -value : value);
      if (channel < 7) {
        if (pos == size_ || frame_[pos++] != ',') return false;
      } else if (pos != size_) return false;
    }
    has_counter_ = has_counter; counter_ = counter;
    return true;
  }
  uint8_t frame_[96] = {};
  size_t size_ = 0;
  bool overflow_ = false;
  bool has_counter_ = false;
  uint32_t counter_ = 0;
};
}
#endif
