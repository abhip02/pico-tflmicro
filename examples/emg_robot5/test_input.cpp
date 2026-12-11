#include <cstdio>
#include <cstdlib>
#include "sample_input.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main() {
  robot5::SampleInput input;
  int8_t sample[1][8];
  auto feed = [&](const char* line, uint32_t time) {
    while (*line) input.Push(*line++, time);
  };
  feed("0,1,2,3,4,5,6,7,8\n", 1);
  CHECK(input.TakeWindow(sample) && sample[0][7] == 8);
  feed("1,1,2,3,4,5,6,7,8\n", 5001);
  CHECK(input.TakeWindow(sample));
  // Extra IMU lines must not interrupt inference or refresh the EMG clock.
  feed("A,2,-128,256,-512\n", 6001);
  CHECK(!input.TakeWindow(sample));
  feed("IMU,1,2,3,4,5,6,7,8,9,10\n", 6001);
  CHECK(!input.TakeWindow(sample));
  feed("4,1,2,3,4,5,6,7,8\n", 10001);
  CHECK(input.TakeWindow(sample));
  feed("4,1,2,3,4,5,6,7,8\n", 15001);
  CHECK(input.TakeWindow(sample));
  feed("0,1,2,3,4,5,6,7,8\n", 20001);
  CHECK(input.TakeWindow(sample) && input.last_sequence() == 0);
  feed("1,2,3,4,5,6,7,8\n", 25001);
  CHECK(input.TakeWindow(sample) && sample[0][0] == 1);
  feed("IMU,1,2,3,4,5,6,7,8,9,10\n", 275000);
  CHECK(!input.Fresh(275001));
  input.Reset();
  feed("10,1,2,3,4,5,6,7,8\n", 520001);
  CHECK(input.TakeWindow(sample));
  input.Reset();
  feed("invalid\n", 525001);
  CHECK(!input.TakeWindow(sample));
  feed("11,1,2,3,4,5,6,7,8\n", 530001);
  CHECK(input.TakeWindow(sample));
  CHECK(input.Tick(780001));
  CHECK(!input.Fresh(780001));
  feed("\n12,1,2,3,4,5,6,7,8\n", 785001);
  CHECK(input.TakeWindow(sample));
  input.Resync();  // A USB command can clear the RX queue halfway through a frame.
  feed("4,5,6,7,8\n", 790001);
  CHECK(!input.TakeWindow(sample));
  feed("13,1,2,3,4,5,6,7,8\n", 795001);
  CHECK(input.TakeWindow(sample));
  input.Resync();  // Also discard a suffix that looks like a complete counted frame.
  feed("3,1,2,3,4,5,6,7,8\n", 800001);
  CHECK(!input.TakeWindow(sample));
  feed("14,1,2,3,4,5,6,7,8\n", 805001);
  CHECK(input.TakeWindow(sample));
  CHECK(input.stats().samples == 11 && input.stats().ignored >= 3);
  puts("Robot5 accepts EMG through ignored frames and counter changes, and expires stale data");
}
