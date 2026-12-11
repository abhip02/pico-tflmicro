#ifndef EMG_STREAM_STREAM_H_
#define EMG_STREAM_STREAM_H_

#include "esp32_sender/emg_protocol.h"

namespace emg_stream {
constexpr int kWindow = 40;
constexpr int kStride = 10;
constexpr uint32_t kGapUs = 100000;
constexpr uint32_t kStaleUs = 250000;

// Single main-loop owner. UART ISR only writes the separate byte queue.
template <int Window = kWindow, int Stride = kStride>
class WindowStream {
 public:
  static_assert(Window > 0 && Stride > 0, "Window and stride must be positive");
  struct Counters {
    uint32_t packets = 0, samples = 0, invalid = 0, gaps = 0;
    uint32_t resets = 0, stale = 0, skipped_windows = 0;
  } counters;

  void Reset() {
    parser_.Reset(); session_ = false; live_ = false; ClearWindow();
  }
  void Push(uint8_t byte, uint32_t received_us) {
    Packet p;
    const auto event = parser_.Push(byte, &p);
    if (event == Parser::Event::kInvalid) {
      ++counters.invalid; ClearWindow(); return;
    }
    if (event != Parser::Event::kPacket) return;
    AcceptPacket(p, received_us);
  }
  // Called only after transport validation (binary CRC or ASCII shape/range).
  void AcceptPacket(const Packet& p, uint32_t received_us) {
    ++counters.packets;
    if (!session_ || p.stream_id != stream_id_ || p.type == PacketType::kReset) {
      ClearWindow(); ++counters.resets;
      stream_id_ = p.stream_id; expected_ = p.sequence;
      session_ = true; live_ = false;
    }
    if (p.type == PacketType::kDisconnect) { Reset(); return; }
    if (p.type != PacketType::kData) return;
    if (p.sequence != expected_) {
      ++counters.gaps; ClearWindow();
      // Drop duplicates/out-of-order data. Permit natural uint32 sequence wrap.
      if (static_cast<uint32_t>(p.sequence - expected_) > 0x7fffffffU) return;
    }
    if (live_ && (static_cast<uint32_t>(received_us - last_received_) > kGapUs ||
                  static_cast<uint32_t>(p.source_us - last_source_) > kGapUs)) {
      ++counters.gaps; ClearWindow();
    }
    expected_ = p.sequence + p.count;
    last_received_ = received_us; last_source_ = p.source_us; live_ = true;
    for (unsigned s = 0; s < p.count; ++s) {
      memcpy(window_[next_], p.samples[s], 8);
      next_ = (next_ + 1) % Window;
      ++counters.samples;
      if (filled_ < Window) {
        if (++filled_ == Window) MarkReady(p.sequence + s);
      } else if (++since_window_ == Stride) {
        since_window_ = 0; MarkReady(p.sequence + s);
      }
    }
  }
  bool Tick(uint32_t now_us) {
    if (!live_ || static_cast<uint32_t>(now_us - last_received_) < kStaleUs) return false;
    ++counters.stale; Reset(); return true;
  }
  bool Fresh(uint32_t now_us) const {
    return live_ && static_cast<uint32_t>(now_us - last_received_) < kStaleUs;
  }
  bool TakeWindow(int8_t (&out)[Window][8]) {
    if (!ready_) return false;
    memcpy(out, ready_window_, sizeof(ready_window_));
    ready_ = false; return true;
  }
  uint32_t generation() const { return generation_; }
  uint32_t last_sequence() const { return window_sequence_; }
  int buffered_samples() const { return filled_; }
  const Counters& stats() const { return counters; }
  const char* counter_source() const { return "sender"; }
 private:
  void ClearWindow() { next_ = filled_ = since_window_ = 0; ready_ = false; ++generation_; }
  void MarkReady(uint32_t sequence) {
    if (ready_) ++counters.skipped_windows;
    for (int i = 0; i < Window; ++i) memcpy(ready_window_[i], window_[(next_ + i) % Window], 8);
    window_sequence_ = sequence; ready_ = true;
  }
  Parser parser_;
  int8_t window_[Window][8] = {};
  int8_t ready_window_[Window][8] = {};
  int next_ = 0, filled_ = 0, since_window_ = 0;
  bool ready_ = false, session_ = false, live_ = false;
  uint32_t stream_id_ = 0, expected_ = 0, last_received_ = 0, last_source_ = 0, generation_ = 0;
  uint32_t window_sequence_ = 0;
};
using Stream = WindowStream<>;

// Hold the confirmed movement through brief changes in gesture classification.
// NO_ACTION clears immediately; starting/switching needs consecutive decisions.
constexpr int kMovementConfirmations = 3;
class StabilityFilter {
 public:
  void Reset() { candidate_ = count_ = stable_ = 0; }
  int Update(int action) {
    if (action == 0) { Reset(); return 0; }
    if (action != candidate_) { candidate_ = action; count_ = 0; }
    if (count_ < kMovementConfirmations) ++count_;
    if (count_ >= kMovementConfirmations) stable_ = action;
    return stable_;
  }
 private:
  int candidate_ = 0, count_ = 0, stable_ = 0;
};
}  // namespace emg_stream
#endif
