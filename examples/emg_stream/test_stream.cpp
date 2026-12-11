#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "stream.h"
#include "rx_queue.h"
using namespace emg_stream;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); std::exit(1); } } while (0)

Packet Data(uint32_t sequence, uint32_t session = 7) {
  Packet p; p.sequence = sequence; p.stream_id = session; p.source_us = sequence * 5000;
  for (int s = 0; s < 2; ++s)
    for (int c = 0; c < 8; ++c) p.samples[s][c] = static_cast<int8_t>((sequence + s + c) % 127);
  return p;
}
void Feed(Stream& stream, const Packet& p, bool corrupt = false) {
  uint8_t bytes[kPacketBytes]; Encode(p, bytes);
  if (corrupt) bytes[18] ^= 1;
  for (auto byte : bytes) stream.Push(byte, p.source_us + 100);
}
void Fill(Stream& stream, uint32_t first, uint32_t end, uint32_t session = 7) {
  for (uint32_t i = first; i < end; i += 2) Feed(stream, Data(i, session));
}
int main() {
  CHECK(Crc16(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0x29b1);
  Packet p = Data(0xfffffffeU), decoded;
  p.samples[0][0] = -128; p.samples[0][1] = 127; p.samples[1][0] = -91; p.samples[1][1] = 90;
  uint8_t encoded[kPacketBytes]; Encode(p, encoded);
  CHECK(Decode(encoded, &decoded)); CHECK(decoded.sequence == p.sequence);
  CHECK(std::memcmp(decoded.samples, p.samples, 16) == 0);
  encoded[3] = 2;
  const auto crc = Crc16(encoded + 2, 32); encoded[34] = crc; encoded[35] = crc >> 8;
  CHECK(!Decode(encoded, &decoded));  // FILTERED refused even with correct CRC.

  // Recover after noise, embedded sync, missing byte and partial packets.
  Encode(p, encoded);
  for (size_t missing = 0; missing < kPacketBytes; ++missing) {
    Parser parser; int packets = 0;
    for (uint8_t b : {0x00, 0xa5, 0x01, 0xa5}) parser.Push(b, &decoded);
    for (size_t i = 0; i < kPacketBytes; ++i) if (i != missing) parser.Push(encoded[i], &decoded);
    for (auto b : encoded) if (parser.Push(b, &decoded) == Parser::Event::kPacket) ++packets;
    CHECK(packets == 1); CHECK(decoded.sequence == p.sequence);
  }
  int8_t window[kWindow][8];
  Stream stream;
  Fill(stream, 0, 38); CHECK(!stream.TakeWindow(window));
  Feed(stream, Data(38)); CHECK(stream.TakeWindow(window));
  CHECK(window[0][0] == 0 && window[39][7] == 46); CHECK(stream.last_sequence() == 39);
  Fill(stream, 40, 48); CHECK(!stream.TakeWindow(window));
  Feed(stream, Data(48)); CHECK(stream.TakeWindow(window));
  CHECK(window[0][0] == 10 && window[39][0] == 49);

  Stream backlog;
  Fill(backlog, 0, 44); CHECK(backlog.TakeWindow(window));
  CHECK(window[0][0] == 0 && window[39][0] == 39 && backlog.last_sequence() == 39);
  Fill(backlog, 44, 72); CHECK(backlog.TakeWindow(window));
  CHECK(window[0][0] == 30 && window[39][0] == 69 && backlog.counters.skipped_windows == 2);

  Feed(stream, Data(52));  // Missing 50,51: do not splice across loss.
  CHECK(stream.buffered_samples() == 2 && stream.counters.gaps == 1);
  Fill(stream, 54, 90); CHECK(!stream.TakeWindow(window));
  Feed(stream, Data(90)); CHECK(stream.TakeWindow(window));
  Feed(stream, Data(92), true); CHECK(stream.buffered_samples() == 0 && stream.counters.invalid == 1);
  Fill(stream, 94, 134); CHECK(stream.TakeWindow(window));
  Feed(stream, Data(132)); CHECK(stream.buffered_samples() == 0);  // duplicate discarded
  CHECK(!stream.TakeWindow(window));
  Fill(stream, 134, 174); CHECK(stream.TakeWindow(window));
  CHECK(!stream.Tick(172 * 5000 + 100 + kStaleUs - 1));
  CHECK(stream.Tick(172 * 5000 + 100 + kStaleUs));
  CHECK(!stream.Tick(172 * 5000 + 100 + kStaleUs + 1));
  CHECK(!stream.TakeWindow(window) && stream.buffered_samples() == 0);

  Fill(stream, 0, 40, 8); CHECK(stream.TakeWindow(window));
  Feed(stream, Data(40, 9)); CHECK(stream.buffered_samples() == 2);  // lost RESET, new session
  Packet disconnect = Data(42, 9); disconnect.type = PacketType::kDisconnect; disconnect.count = 0;
  Feed(stream, disconnect); CHECK(stream.buffered_samples() == 0 && !stream.Fresh(disconnect.source_us + 100));
  Fill(stream, 0, 40, 10); CHECK(stream.TakeWindow(window));
  Packet pause = Data(40, 10); pause.source_us += 110000;
  Feed(stream, pause); CHECK(stream.buffered_samples() == 2);

  Stream wrap;
  Feed(wrap, Data(0xfffffffeU)); Feed(wrap, Data(0));
  CHECK(wrap.buffered_samples() == 4 && wrap.counters.gaps == 0);
  CHECK(wrap.Fresh(1000));
  Stream timer_wrap;
  auto before = Data(0); before.source_us = 0xfffff000U;
  auto after = Data(2); after.source_us = before.source_us + 10000;
  Feed(timer_wrap, before); Feed(timer_wrap, after);
  CHECK(timer_wrap.buffered_samples() == 4 && timer_wrap.counters.gaps == 0);

  RxQueue<3> queue;
  RxByte byte;
  CHECK(!queue.Pop(&byte));
  CHECK(queue.Push({1, 10}) && queue.Push({2, 20}) && queue.Push({3, 30}));
  CHECK(!queue.Push({4, 40}));
  CHECK(queue.Pop(&byte) && byte.value == 10 && byte.received_us == 1);
  CHECK(queue.Push({4, 40}));
  CHECK(queue.Pop(&byte) && byte.value == 20);
  CHECK(queue.Pop(&byte) && byte.value == 30);
  CHECK(queue.Pop(&byte) && byte.value == 40);
  queue.Push({5, 50}); queue.Clear(); CHECK(!queue.Pop(&byte));

  StabilityFilter stable;
  CHECK(stable.Update(1) == 0 && stable.Update(1) == 0 && stable.Update(1) == 1);
  // A brief different gesture must not cause a stop/start twitch.
  CHECK(stable.Update(2) == 1 && stable.Update(2) == 1);
  CHECK(stable.Update(1) == 1);  // Break the candidate's streak.
  CHECK(stable.Update(2) == 1 && stable.Update(2) == 1 && stable.Update(2) == 2);
  CHECK(stable.Update(3) == 2 && stable.Update(1) == 2 && stable.Update(3) == 2);
  CHECK(stable.Update(3) == 2 && stable.Update(3) == 3);
  for (int i = 0; i < 1000; ++i) CHECK(stable.Update(3) == 3);
  // Rest/rejected predictions and transport resets discard all history.
  CHECK(stable.Update(0) == 0 && stable.Update(2) == 0);
  CHECK(stable.Update(0) == 0);
  CHECK(stable.Update(2) == 0 && stable.Update(2) == 0 && stable.Update(2) == 2);
  stable.Reset();
  CHECK(stable.Update(2) == 0 && stable.Update(2) == 0 && stable.Update(2) == 2);
  std::puts("Transport, recovery, window cadence, wraparound, queue overflow and stability passed");
}
