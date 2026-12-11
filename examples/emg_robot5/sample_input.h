#ifndef EMG_ROBOT5_SAMPLE_INPUT_H_
#define EMG_ROBOT5_SAMPLE_INPUT_H_
#include "ascii_emg.h"
#include "stream.h"

namespace robot5 {
class SampleInput {
 public:
  struct Counters {
    uint32_t samples = 0, ignored = 0;
  };

  void Reset() {
    parser_.Reset();
    fresh_ = ready_ = resync_ = false;
  }
  void Resync() { Reset(); resync_ = true; }

  void Push(uint8_t byte, uint32_t received_us) {
    if (resync_) {
      if (byte == ' ' || byte == '\r' || byte == '\n' || byte == '\t') resync_ = false;
      return;
    }
    int8_t sample[8];
    const auto event = parser_.Push(byte, sample);
    if (event == emg_stream::AsciiEmgParser::Event::kInvalid) {
      ++stats_.ignored;
    } else if (event == emg_stream::AsciiEmgParser::Event::kSample) {
      memcpy(sample_, sample, sizeof(sample_));
      sequence_ = parser_.has_counter() ? parser_.counter() : stats_.samples;
      ++stats_.samples;
      received_us_ = received_us;
      fresh_ = ready_ = true;
    }
  }
  bool TakeWindow(int8_t (&out)[1][8]) {
    if (!ready_) return false;
    memcpy(out[0], sample_, sizeof(sample_));
    ready_ = false;
    return true;
  }
  bool Fresh(uint32_t now) const {
    return fresh_ && static_cast<uint32_t>(now - received_us_) < emg_stream::kStaleUs;
  }
  bool Tick(uint32_t now) {
    if (!fresh_ || Fresh(now)) return false;
    Resync();
    return true;
  }
  uint32_t last_sequence() const { return sequence_; }
  const Counters& stats() const { return stats_; }

 private:
  emg_stream::AsciiEmgParser parser_;
  Counters stats_;
  int8_t sample_[8] = {};
  uint32_t received_us_ = 0, sequence_ = 0;
  bool fresh_ = false, ready_ = false, resync_ = false;
};
}
#endif
