#ifndef EMG_STREAM_ASCII_STREAM_H_
#define EMG_STREAM_ASCII_STREAM_H_
#include "ascii_emg.h"
#include "stream.h"

namespace emg_stream {
// Partner's format: optional uint32 counter, eight int8 channels, whitespace.
// No source timestamp or checksum exists in this transport. Arrival times and
// counters detect some loss; they cannot verify the upstream BLE connection.
template <int Window = kWindow, int Stride = kStride>
class AsciiWindowStream {
 public:
  void Reset() {
    parser_.Reset(); windows_.Reset(); tracking_ = have_byte_ = false;
  }
  void Push(uint8_t byte, uint32_t received_us) {
    if (have_byte_ && static_cast<uint32_t>(received_us - last_byte_us_) > kGapUs) {
      ++windows_.counters.gaps;
      Reset();  // Never join two halves of a frame across an interruption.
    }
    last_byte_us_ = received_us; have_byte_ = true;
    Packet packet;
    const auto event = parser_.Push(byte, packet.samples[0]);
    if (event == AsciiEmgParser::Event::kInvalid) {
      ++windows_.counters.invalid; windows_.Reset(); return;
    }
    if (event != AsciiEmgParser::Event::kSample) return;
    const bool has_counter = parser_.has_counter();
    const uint32_t sequence = has_counter ? parser_.counter() : local_sequence_++;
    if (tracking_ && has_counter != had_counter_) windows_.Reset();
    if (tracking_ && has_counter && had_counter_ && sequence != last_counter_ + 1) {
      ++windows_.counters.gaps; windows_.Reset();
      if (sequence == last_counter_) return;  // Duplicate: no new sample or freshness.
      // A backward counter can be a sender restart; warm up from this sample.
    }
    tracking_ = true; had_counter_ = has_counter; last_counter_ = sequence;
    packet.count = 1; packet.sequence = sequence; packet.source_us = received_us;
    windows_.AcceptPacket(packet, received_us);
  }
  bool Tick(uint32_t now_us) {
    if (!windows_.Tick(now_us)) return false;
    parser_.Reset(); tracking_ = have_byte_ = false; return true;
  }
  bool Fresh(uint32_t now_us) const { return windows_.Fresh(now_us); }
  bool TakeWindow(int8_t (&out)[Window][8]) { return windows_.TakeWindow(out); }
  uint32_t generation() const { return windows_.generation(); }
  uint32_t last_sequence() const { return windows_.last_sequence(); }
  int buffered_samples() const { return windows_.buffered_samples(); }
  const auto& stats() const { return windows_.counters; }
  const char* counter_source() const {
    return tracking_ ? (had_counter_ ? "sender" : "local") : "unknown";
  }
 private:
  AsciiEmgParser parser_;
  WindowStream<Window, Stride> windows_;
  bool tracking_ = false, had_counter_ = false, have_byte_ = false;
  uint32_t last_counter_ = 0, local_sequence_ = 0, last_byte_us_ = 0;
};
using AsciiStream = AsciiWindowStream<>;
}  // namespace emg_stream
#endif
