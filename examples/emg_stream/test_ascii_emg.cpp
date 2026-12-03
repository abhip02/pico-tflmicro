#include <cstdio>
#include <cstdlib>
#include <string>
#include "ascii_emg.h"
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
  using Parser = emg_stream::AsciiEmgParser;
  Parser parser; int8_t values[8]; int good = 0, bad = 0;
  auto feed = [&](const std::string& bytes) {
    for (unsigned char byte : bytes) {
      auto result = parser.Push(byte, values);
      if (result == Parser::Event::kSample) ++good;
      if (result == Parser::Event::kInvalid) ++bad;
    }
  };
  feed("-128,127,0,-1"); CHECK(good == 0 && bad == 0);
  feed(",+2,3,4,5 "); CHECK(good == 1 && values[0] == -128 && values[1] == 127 && values[7] == 5);
  feed("\r\n\t 0,0,0,0,0,0,0,0 1,2,3,4,5,6,7,8 "); CHECK(good == 3 && bad == 0);
  feed("1,2,3,4,5,6,7 1,2,3,4,5,6,7,8,9,10 "); CHECK(bad == 2);
  feed("128,2,3,4,5,6,7,8 -129,2,3,4,5,6,7,8 "); CHECK(bad == 4);
  feed("1.5,2,3,4,5,6,7,8 -1,,3,4,5,6,7,8 "); CHECK(bad == 6);
  feed("Myo connected "); CHECK(bad == 8);
  feed(std::string(150, '9') + " "); CHECK(bad == 9);
  feed("1,2,3,4,5,6,7,8\n"); CHECK(good == 4 && bad == 9);
  feed("1,2,3"); parser.Reset(); feed("1,2,3,4,5,6,7,8 "); CHECK(good == 5);
  CHECK(!parser.has_counter());
  // Actual lines from the user's UART capture: counter is never a channel.
  feed("6788,-5,2,5,2,1,3,1,1\n");
  CHECK(good == 6 && parser.has_counter() && parser.counter() == 6788);
  CHECK(values[0] == -5 && values[7] == 1);
  feed("6789,-2,-16,-7,-5,-4,-4,-4,31\n");
  CHECK(good == 7 && parser.counter() == 6789 && values[0] == -2 && values[7] == 31);
  feed("4294967295,-128,127,0,0,0,0,0,1\r\n");
  CHECK(good == 8 && parser.counter() == UINT32_MAX && values[0] == -128);
  feed("0,1,2,3,4,5,6,7,8 "); CHECK(good == 9 && parser.counter() == 0 && values[0] == 1);
  feed("4294967296,1,2,3,4,5,6,7,8 -1,1,2,3,4,5,6,7,8 "); CHECK(bad == 11);
  feed("100,128,2,3,4,5,6,7,8 "); CHECK(bad == 12);
  feed("1,2,3,4,5,6,7,8 "); CHECK(good == 10 && !parser.has_counter());
  std::puts("ASCII framing, captured counter+EMG lines, range checks, fragmentation and recovery passed");
}
