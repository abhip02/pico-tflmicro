#ifndef EMG_STREAM_RX_QUEUE_H_
#define EMG_STREAM_RX_QUEUE_H_
#include <stddef.h>
#include <stdint.h>
namespace emg_stream {
struct RxByte { uint32_t received_us; uint8_t value; };
// Caller must serialize main-loop access against the producer IRQ.
template <size_t Capacity> class RxQueue {
 public:
  bool Push(RxByte byte) {
    if (size_ == Capacity) return false;
    entries_[write_] = byte; write_ = (write_ + 1) % Capacity; ++size_; return true;
  }
  bool Pop(RxByte* byte) {
    if (!size_) return false;
    *byte = entries_[read_]; read_ = (read_ + 1) % Capacity; --size_; return true;
  }
  void Clear() { read_ = write_ = size_ = 0; }
  bool Empty() const { return size_ == 0; }
 private:
  RxByte entries_[Capacity] = {};
  size_t read_ = 0, write_ = 0, size_ = 0;
};
}
#endif
