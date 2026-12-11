#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "drive.h"
#include "emg_actions.h"
#include "stream.h"

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

// Resolve the exported action IDs so a changed class order cannot reverse turns.
int Action(const char* name) {
  for (int i = 0; i < kEmgActionCount; ++i)
    if (std::strcmp(name, kEmgActionNames[i]) == 0) return i;
  std::abort();
}

int main() {
  using namespace emg_stream;
  StabilityFilter stable;
  auto predict = [&](const char* action) {
    return ModeForAction(kEmgActionNames[stable.Update(Action(action))]);
  };
  CHECK(predict("FIST") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStraight);
  CHECK(predict("WRIST_FLEXION") == DriveMode::kStraight);
  CHECK(predict("WRIST_FLEXION") == DriveMode::kStraight);
  CHECK(predict("WRIST_FLEXION") == DriveMode::kLeft);
  CHECK(predict("WRIST_EXTENSION") == DriveMode::kLeft);
  CHECK(predict("WRIST_EXTENSION") == DriveMode::kLeft);
  CHECK(predict("WRIST_EXTENSION") == DriveMode::kRight);
  CHECK(predict("NO_ACTION") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStopped);
  stable.Reset();  // Link loss must require a new full confirmation streak.
  CHECK(predict("FIST") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStopped);
  CHECK(predict("FIST") == DriveMode::kStraight);
  CHECK(ModeForAction("REST") == DriveMode::kStopped);
  CHECK(ModeForAction("UNKNOWN") == DriveMode::kStopped);

  // Positive is forward. A left pivot reverses the left wheel, and vice versa.
  auto power = PowersForMode(DriveMode::kStopped);
  CHECK(power.left == 0 && power.right == 0);
  power = PowersForMode(DriveMode::kStraight);
  CHECK(power.left > 0 && power.left == power.right && power.left <= 1);
  power = PowersForMode(DriveMode::kLeft);
  CHECK(power.left < 0 && power.right > 0 && power.left == -power.right);
  power = PowersForMode(DriveMode::kRight);
  CHECK(power.left > 0 && power.right < 0 && power.left == -power.right);
  std::puts("Gesture confirmation, driving directions and reset behavior passed");
}
