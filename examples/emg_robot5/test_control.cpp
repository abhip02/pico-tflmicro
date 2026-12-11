#include <cstdio>
#include <cstdlib>
#include "control.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main() {
  using namespace emg_stream;
  using namespace robot5;
  Control c;
  EmgOutput out{};
  out.state = EMG_STATE_DRIVING;
  out.prediction_valid = true;
  out.num_classes = 5;
  const DriveMode modes[] = {DriveMode::kStopped, DriveMode::kStraight,
                            DriveMode::kReverse, DriveMode::kLeft, DriveMode::kRight};
  for (int command = 1; command < 5; ++command) {
    c.Stop();
    out.command = command;
    CHECK(c.Update(out, 100) == DriveMode::kStopped);
    CHECK(c.Update(out, 200) == DriveMode::kStopped);
    CHECK(c.Update(out, 300) == modes[command]);
    CHECK(!c.Tick(250299));
    CHECK(c.Tick(250300));
    CHECK(c.mode() == DriveMode::kStopped);
    CHECK(c.Update(out, 250400) == DriveMode::kStopped);
    c.Update(out, 250500); c.Update(out, 250600);
    out.command = 0;
    CHECK(c.Update(out, 250700) == DriveMode::kStopped);
  }
  out.command = 1;
  c.Update(out, 1); c.Update(out, 2); c.Update(out, 3);
  out.inference_failed = true;
  CHECK(c.Update(out, 4) == DriveMode::kStopped);
  out.inference_failed = false; out.command = 7;
  CHECK(c.Update(out, 5) == DriveMode::kStopped);
  out.command = 1; out.state = EMG_STATE_RECORDING;
  CHECK(c.Update(out, 6) == DriveMode::kStopped);
  auto power = PowersForMode(DriveMode::kReverse);
  CHECK(power.left < 0 && power.left == power.right);
  CHECK(ModeForCommand(255) == DriveMode::kStopped);
  MotorDeadline deadline;
  CHECK(!deadline.Expire(500000));
  deadline.Arm(100);
  CHECK(!deadline.Expire(250099));
  CHECK(deadline.Expire(250100));
  CHECK(!deadline.Expire(250101));
  deadline.Arm(0xfffffff0u);
  CHECK(!deadline.Expire(0));
  CHECK(deadline.Expire(static_cast<uint32_t>(0xfffffff0u + 250000u)));
  deadline.Arm(100); deadline.Disarm();
  CHECK(!deadline.Expire(300000));
  puts("robot5 mapping, reverse, confirmation, failures and timeout checks passed");
}
