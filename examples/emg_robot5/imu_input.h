#ifndef EMG_ROBOT5_IMU_INPUT_H_
#define EMG_ROBOT5_IMU_INPUT_H_

#include <stddef.h>
#include <stdint.h>

namespace robot5 {

struct ImuSample {
  uint32_t counter;
  int16_t x, y, z;
};

class ImuInput {
 public:
  enum class Event { kNone, kSample, kInvalid };

  // Begin accepting frames again after the next separator.
  void Resync() {
    size_ = 0;
    overflow_ = false;
    resyncing_ = true;
  }

  Event Push(uint8_t byte, ImuSample& sample) {
    if (byte == ' ' || byte == '\r' || byte == '\n' || byte == '\t') {
      Event event = Event::kNone;
      if (!resyncing_ && size_ >= 2 && frame_[0] == 'A' && frame_[1] == ',') {
        ImuSample decoded;
        if (!overflow_ && Decode(decoded)) {
          sample = decoded;
          event = Event::kSample;
        } else {
          event = Event::kInvalid;
        }
      }
      size_ = 0;
      overflow_ = false;
      resyncing_ = false;
      return event;
    }

    if (!resyncing_) {
      if (size_ < sizeof(frame_)) {
        frame_[size_++] = byte;
      } else {
        overflow_ = true;
      }
    }
    return Event::kNone;
  }

 private:
  bool Decode(ImuSample& sample) const {
    size_t pos = 2;  // Skip the recognized A, prefix.
    return ReadUnsigned(pos, UINT32_MAX, sample.counter) && ReadComma(pos) &&
           ReadAxis(pos, sample.x) && ReadComma(pos) &&
           ReadAxis(pos, sample.y) && ReadComma(pos) &&
           ReadAxis(pos, sample.z) && pos == size_;
  }

  bool ReadUnsigned(size_t& pos, uint32_t limit, uint32_t& value) const {
    const size_t start = pos;
    value = 0;
    while (pos < size_ && frame_[pos] >= '0' && frame_[pos] <= '9') {
      const uint32_t digit = frame_[pos++] - '0';
      if (value > (limit - digit) / 10) return false;
      value = value * 10 + digit;
    }
    return pos != start;
  }

  bool ReadComma(size_t& pos) const {
    return pos < size_ && frame_[pos++] == ',';
  }

  bool ReadAxis(size_t& pos, int16_t& axis) const {
    bool negative = false;
    if (pos < size_ && (frame_[pos] == '-' || frame_[pos] == '+')) {
      negative = frame_[pos++] == '-';
    }
    uint32_t magnitude;
    const uint32_t limit = negative ? -static_cast<int32_t>(INT16_MIN) : INT16_MAX;
    if (!ReadUnsigned(pos, limit, magnitude)) return false;
    const int32_t signed_magnitude = static_cast<int32_t>(magnitude);
    axis = static_cast<int16_t>(negative ? -signed_magnitude : signed_magnitude);
    return true;
  }

  uint8_t frame_[64];
  size_t size_ = 0;
  bool overflow_ = false;
  bool resyncing_ = false;
};

}  // namespace robot5

#endif  // EMG_ROBOT5_IMU_INPUT_H_
