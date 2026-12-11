#include <cstdio>
#include <cstdlib>
#include "imu_gate.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main() {
  using namespace robot5;
  ImuGate gate;
  uint32_t now = 0xffff0000u, counter = 65530;
  auto send = [&](int16_t x, int16_t y, int16_t z) {
    now += 20000;
    gate.Observe({counter++ & 0xffffu, x, y, z}, now);
  };
  auto hold = [&](int16_t x, int16_t y, int16_t z) {
    for (unsigned i = 0; i < ImuGate::kPoseSamples; ++i) send(x, y, z);
  };

  CHECK(!gate.AllowsDrive(now));
  CHECK(gate.BeginCapture(now));
  hold(0, 0, -1800);
  CHECK(gate.stage() == ImuGate::Stage::kWaitRaised && !gate.AllowsDrive(now));
  CHECK(gate.BeginCapture(now));
  hold(0, 0, -1800);  // Closely matching poses must be retaken.
  CHECK(gate.stage() == ImuGate::Stage::kWaitRaised);
  CHECK(gate.BeginCapture(now));
  hold(1800, 0, 0);
  CHECK(gate.stage() == ImuGate::Stage::kReady && !gate.AllowsDrive(now));
  for (unsigned i = 1; i < ImuGate::kRearmSamples; ++i) {
    send(1800, 0, 0);
    CHECK(!gate.AllowsDrive(now));
  }
  send(1800, 0, 0);
  CHECK(gate.AllowsDrive(now));
  const uint32_t last = gate.last_sample_us();
  CHECK(gate.PredatesExpiry(last + 20000, last + ImuGate::kStaleUs));
  CHECK(!gate.PredatesExpiry(last + ImuGate::kStaleUs, last + ImuGate::kStaleUs));
  for (unsigned i = 0; i < 12; ++i) {
    now += 20000;
    gate.Observe({(counter - 2 + i % 2) & 0xffffu, 1800, 0, 0}, now);
    CHECK(!gate.AllowsDrive(now));
  }
  for (unsigned i = 0; i < ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(gate.AllowsDrive(now));
  send(0, 0, -1800);  // A single down sample stops motion.
  CHECK(!gate.AllowsDrive(now));
  for (unsigned i = 0; i < ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(gate.AllowsDrive(now));
  send(3000, 0, 0);  // Outside the gravity range: dynamic motion cannot arm.
  CHECK(!gate.AllowsDrive(now));
  for (unsigned i = 0; i < ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(gate.AllowsDrive(now));
  for (unsigned i = 0; i < ImuGate::kRearmSamples + 4; ++i) {
    now += 20000;
    gate.Observe({(counter - 1) & 0xffffu, 1800, 0, 0}, now);
    gate.Tick(now);
  }
  CHECK(!gate.AllowsDrive(now));  // Repeated counters do not refresh the lease.
  send(1800, 0, 0);
  CHECK(!gate.AllowsDrive(now));  // A stale interval requires a full fresh streak.
  for (unsigned i = 1; i < ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(gate.AllowsDrive(now));
  gate.Inhibit();
  CHECK(!gate.AllowsDrive(now) && gate.stage() == ImuGate::Stage::kReady);
  gate.Reset();
  CHECK(gate.BeginCapture(now));
  gate.CancelCapture();
  hold(0, 0, -1800);
  CHECK(gate.stage() == ImuGate::Stage::kWaitDown);
  CHECK(gate.BeginCapture(now));
  gate.Tick(now + ImuGate::kPoseTimeoutUs);
  CHECK(gate.stage() == ImuGate::Stage::kWaitDown);
  puts("IMU pose learning, neutral stop, stale/duplicates, rearm and timeout passed");
}
