#include <cstdio>
#include <cstdlib>
#include <string>

#include "imu_input.h"

#define CHECK(condition)                                                  \
  do {                                                                    \
    if (!(condition)) {                                                   \
      std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition);         \
      std::exit(1);                                                       \
    }                                                                     \
  } while (0)

namespace {

using robot5::ImuInput;
using robot5::ImuSample;
using Event = ImuInput::Event;

void ExpectFrame(ImuInput& input, ImuSample& sample, const std::string& bytes,
                 Event expected) {
  CHECK(!bytes.empty());
  for (size_t i = 0; i + 1 < bytes.size(); ++i) {
    CHECK(input.Push(bytes[i], sample) == Event::kNone);
  }
  CHECK(input.Push(bytes.back(), sample) == expected);
}

void CheckSample(const ImuSample& sample, uint32_t counter, int16_t x, int16_t y,
                 int16_t z) {
  CHECK(sample.counter == counter);
  CHECK(sample.x == x && sample.y == y && sample.z == z);
}

void TestMixedStream() {
  ImuInput input;
  ImuSample sample{};
  ExpectFrame(input, sample, "6788,-5,2,5,2,1,3,1,1\n", Event::kNone);
  ExpectFrame(input, sample, "A,2,-128,256,-512\r", Event::kSample);
  CheckSample(sample, 2, -128, 256, -512);
  ExpectFrame(input, sample, "\n", Event::kNone);
  ExpectFrame(input, sample, "6789,-2,-16,-7,-5,-4,-4,-4,31 ", Event::kNone);
  ExpectFrame(input, sample, "A,3,11,-17,2053\t", Event::kSample);
  CheckSample(sample, 3, 11, -17, 2053);
  ExpectFrame(input, sample, "A,4,18,-25,2036 ", Event::kSample);
  CheckSample(sample, 4, 18, -25, 2036);
  ExpectFrame(input, sample, "IMU,1,2,3,4,5,6,7,8,9,10\n", Event::kNone);
  ExpectFrame(input, sample, "ABC,1,2,3,4\n", Event::kNone);
  ExpectFrame(input, sample, "A\n", Event::kNone);
  CheckSample(sample, 4, 18, -25, 2036);
}

void TestNumericBounds() {
  ImuInput input;
  ImuSample sample{};
  ExpectFrame(input, sample, "A,4294967295,-32768,+32767,0\n", Event::kSample);
  CheckSample(sample, UINT32_MAX, INT16_MIN, INT16_MAX, 0);
  ExpectFrame(input, sample, "A,0,+0,-0,-32768\n", Event::kSample);
  CheckSample(sample, 0, 0, 0, INT16_MIN);
  ExpectFrame(input, sample, "A,4294967296,1,2,3\n", Event::kInvalid);
  ExpectFrame(input, sample, "A,1,-32769,2,3\n", Event::kInvalid);
  ExpectFrame(input, sample, "A,1,1,32768,3\n", Event::kInvalid);
  ExpectFrame(input, sample, "A,1,1,2,+32768\n", Event::kInvalid);
  CheckSample(sample, 0, 0, 0, INT16_MIN);
}

void TestMalformedFrames() {
  ImuInput input;
  ImuSample sample{9, 1, 2, 3};
  for (const char* frame : {"A,\n", "A,,1,2,3\n", "A,-1,1,2,3\n",
                            "A,+1,1,2,3\n", "A,1,1,2\n", "A,1,1,2,\n",
                            "A,1,1,,3\n", "A,1,-,2,3\n", "A,1,1.0,2,3\n",
                            "A,1,1,2,3,4\n", "A,1,1,2,3x\n"}) {
    ExpectFrame(input, sample, frame, Event::kInvalid);
    CheckSample(sample, 9, 1, 2, 3);
  }
  ExpectFrame(input, sample, "A,1,1,2,3\n", Event::kSample);
  CheckSample(sample, 1, 1, 2, 3);
}

void TestOverlongFrames() {
  ImuInput input;
  ImuSample sample{9, 1, 2, 3};
  const std::string long_payload(256, '0');
  ExpectFrame(input, sample, "A," + long_payload + ",1,2,3\n", Event::kInvalid);
  CheckSample(sample, 9, 1, 2, 3);
  ExpectFrame(input, sample, long_payload + "A,1,1,2,3\n", Event::kNone);
  ExpectFrame(input, sample, "A,2,7,8,9\n", Event::kSample);
  CheckSample(sample, 2, 7, 8, 9);
}

void TestResync() {
  ImuInput input;
  ImuSample sample{9, 1, 2, 3};
  CHECK(input.Push('A', sample) == Event::kNone);
  CHECK(input.Push(',', sample) == Event::kNone);
  input.Resync();
  ExpectFrame(input, sample, "2,5,6,7\r", Event::kNone);
  CheckSample(sample, 9, 1, 2, 3);
  input.Resync();
  ExpectFrame(input, sample, "A,3,5,6,7\t", Event::kNone);
  ExpectFrame(input, sample, "A,4,8,-9,10\n", Event::kSample);
  CheckSample(sample, 4, 8, -9, 10);
}

}  // namespace

int main() {
  TestMixedStream();
  TestNumericBounds();
  TestMalformedFrames();
  TestOverlongFrames();
  TestResync();
  std::puts("Robot5 IMU framing, numeric bounds, and resynchronization passed");
}
