#ifndef EMG_STREAM_PROTOCOL_H_
#define EMG_STREAM_PROTOCOL_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Shared by the ESP32 sketch, RP2040 firmware, and desktop tests.
// Encode explicitly: never transmit a native struct (padding/endian differences).
namespace emg_stream {
constexpr size_t kPacketBytes = 36;
constexpr uint8_t kRawMode = 3;  // Myo's unfiltered RAW acquisition mode.
enum class PacketType : uint8_t { kData = 1, kReset = 2, kDisconnect = 3 };
struct Packet {
  PacketType type = PacketType::kData;
  uint8_t count = 2;
  uint32_t stream_id = 0;
  uint32_t sequence = 0;  // Index of first sample, not packet number.
  uint32_t source_us = 0;  // ESP32 callback receipt time; may wrap/batch.
  int8_t samples[2][8] = {};
};

inline uint16_t Crc16(const uint8_t* data, size_t size) {
  uint16_t crc = 0xffff;
  for (size_t i = 0; i < size; ++i) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
  }
  return crc;
}
inline void Put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
inline uint32_t Get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline void Encode(const Packet& p, uint8_t out[kPacketBytes]) {
  memset(out, 0, kPacketBytes);
  out[0] = 0xa5; out[1] = 0x5a; out[2] = 1; out[3] = kRawMode;
  out[4] = static_cast<uint8_t>(p.type); out[5] = p.count;
  Put32(out + 6, p.stream_id); Put32(out + 10, p.sequence);
  Put32(out + 14, p.source_us);
  if (p.type == PacketType::kData && p.count >= 1 && p.count <= 2)
    memcpy(out + 18, p.samples, p.count * 8);
  const uint16_t crc = Crc16(out + 2, 32);
  out[34] = static_cast<uint8_t>(crc); out[35] = static_cast<uint8_t>(crc >> 8);
}
inline bool Decode(const uint8_t in[kPacketBytes], Packet* p) {
  if (in[0] != 0xa5 || in[1] != 0x5a || in[2] != 1 || in[3] != kRawMode ||
      Crc16(in + 2, 32) != (static_cast<uint16_t>(in[34]) | (in[35] << 8)))
    return false;
  const auto type = static_cast<PacketType>(in[4]);
  if ((type == PacketType::kData && (in[5] < 1 || in[5] > 2)) ||
      ((type == PacketType::kReset || type == PacketType::kDisconnect) && in[5] != 0) ||
      (type != PacketType::kData && type != PacketType::kReset && type != PacketType::kDisconnect))
    return false;
  p->type = type; p->count = in[5]; p->stream_id = Get32(in + 6);
  p->sequence = Get32(in + 10); p->source_us = Get32(in + 14);
  memcpy(p->samples, in + 18, 16);
  return true;
}

class Parser {
 public:
  enum class Event { kNone, kPacket, kInvalid };
  void Reset() { size_ = 0; }
  Event Push(uint8_t byte, Packet* packet) {
    bytes_[size_++] = byte;
    Resync();
    if (size_ != kPacketBytes) return Event::kNone;
    if (Decode(bytes_, packet)) { size_ = 0; return Event::kPacket; }
    // Preserve a possible next frame embedded in a damaged/truncated frame.
    Shift(); Resync();
    return Event::kInvalid;
  }
 private:
  void Shift() { --size_; memmove(bytes_, bytes_ + 1, size_); }
  void Resync() {
    while (size_ && (bytes_[0] != 0xa5 || (size_ > 1 && bytes_[1] != 0x5a))) Shift();
  }
  uint8_t bytes_[kPacketBytes] = {};
  size_t size_ = 0;
};
}  // namespace emg_stream
#endif
