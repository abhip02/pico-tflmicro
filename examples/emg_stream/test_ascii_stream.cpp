#include <cstdio>
#include <cstdlib>
#include "ascii_stream.h"
using namespace emg_stream;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); std::exit(1); } } while (0)

void Text(AsciiStream& stream, const char* text, uint32_t time) {
  while (*text) stream.Push(static_cast<uint8_t>(*text++), time);
}
void Sample(AsciiStream& stream, uint32_t counter, uint32_t time) {
  char line[96];
  std::snprintf(line, sizeof(line), "%u,-128,127,1,-2,3,-4,5,-6\n", counter);
  Text(stream, line, time);
}
int main() {
  AsciiStream stream;
  int8_t window[kWindow][8];
  for (unsigned i = 0; i < 40; ++i) Sample(stream, i, i * 5000);
  CHECK(stream.TakeWindow(window));
  CHECK(window[0][0] == -128 && window[39][1] == 127 && window[39][7] == -6);
  CHECK(stream.Fresh(200000));
  CHECK(!stream.Tick(195000 + kStaleUs - 1));
  CHECK(stream.Tick(195000 + kStaleUs));
  CHECK(!stream.Fresh(195000 + kStaleUs) && stream.buffered_samples() == 0);
  CHECK(!stream.Tick(195000 + kStaleUs + 1));
  // Disconnection discards a partial ASCII line as well as the sample window.
  Sample(stream, 0, 500000);
  Text(stream, "1,-128,127,1,", 505000);
  CHECK(stream.Tick(750000));
  Text(stream, "-2,3,-4,5,-6\n", 800000);
  CHECK(stream.stats().invalid == 1 && stream.buffered_samples() == 0);
  for (unsigned i = 0; i < 39; ++i) Sample(stream, i, 810000 + i * 5000);
  CHECK(!stream.TakeWindow(window));
  Sample(stream, 39, 1005000); CHECK(stream.TakeWindow(window));

  // Local receipt pause shorter than stale threshold still breaks continuity.
  Sample(stream, 40, 1110001);
  CHECK(stream.buffered_samples() == 1 && !stream.TakeWindow(window));
  CHECK(stream.stats().gaps == 1);
  stream.Reset();
  CHECK(!stream.Fresh(1110001) && stream.buffered_samples() == 0);

  // Natural counter and microsecond timer wrap do not manufacture a gap.
  AsciiStream wrap;
  Sample(wrap, UINT32_MAX, UINT32_MAX - 2000);
  Sample(wrap, 0, 2999);
  CHECK(wrap.buffered_samples() == 2 && wrap.stats().gaps == 0);
  CHECK(wrap.Fresh(5000));

  // An incomplete line cannot cross a >100 ms byte pause without being reset.
  AsciiStream partial;
  Text(partial, "0,-128,127,1,", 100);
  Text(partial, "-2,3,-4,5,-6\n", 100101);
  CHECK(partial.stats().samples == 0 && partial.stats().invalid == 1);

  // Switching between counter and counterless input cannot splice windows.
  AsciiStream format;
  for (unsigned i = 0; i < 39; ++i) Sample(format, i, i * 5000);
  Text(format, "-128,127,1,-2,3,-4,5,-6 ", 195000);
  CHECK(format.buffered_samples() == 1 && !format.TakeWindow(window));
  Sample(format, 40, 200000);
  CHECK(format.buffered_samples() == 1 && !format.TakeWindow(window));

  // The receiver inserts an acceleration record after every four EMG samples.
  AsciiStream mixed;
  for (uint32_t i = 0; i < kWindow; ++i) {
    Sample(mixed, 22506 + i, 5000 * i);
    if (i % 4 == 3) Text(mixed, "A,21790,-37,-845,1591\n", 5000 * i + 100);
  }
  CHECK(mixed.TakeWindow(window));
  CHECK(mixed.stats().samples == kWindow && mixed.stats().invalid == 0);
  CHECK(mixed.last_sequence() == 22506 + kWindow - 1);

  std::puts("ASCII window, timing and recovery checks passed");
}
