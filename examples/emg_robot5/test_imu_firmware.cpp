#define EMG_ENABLE_IMU_INTERLOCK 1
#define main robot5_firmware_main
#include "main.cpp"
#undef main

#include <cstdlib>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main() {
  using emg_stream::DriveMode;
  motors.Init(true);
  CHECK(!Drive(DriveMode::kStraight, test_hal::now));
  CHECK(motors.mode() == DriveMode::kStopped);
  unsigned counter = 1;
  auto send = [&](int x, int y, int z) {
    test_hal::now += 20000;
    char line[48];
    std::snprintf(line, sizeof(line), "A,%u,%d,%d,%d\n", counter++, x, y, z);
    for (const char* p = line; *p; ++p) ProcessImuByte({test_hal::now, static_cast<uint8_t>(*p)});
  };
  CHECK(imu_gate.BeginCapture(test_hal::now));
  for (unsigned i = 0; i < robot5::ImuGate::kPoseSamples; ++i) send(0, 0, -1800);
  CHECK(imu_gate.BeginCapture(test_hal::now));
  for (unsigned i = 0; i < robot5::ImuGate::kPoseSamples; ++i) send(1800, 0, 0);
  for (unsigned i = 0; i < robot5::ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(rx_queue.Push({test_hal::now, 'A'}));
  CHECK(!Drive(DriveMode::kStraight, test_hal::now));
  CHECK(test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  ClearQueue();
  CHECK(Drive(DriveMode::kStraight, test_hal::now));
  CHECK(test_hal::duty[14] > 0 && test_hal::duty[15] > 0);

  send(0, 0, -1800);
  CHECK(motors.mode() == DriveMode::kStopped && test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  CHECK(!Drive(DriveMode::kStraight, test_hal::now));
  for (unsigned i = 0; i < robot5::ImuGate::kRearmSamples; ++i) send(1800, 0, 0);
  CHECK(Drive(DriveMode::kStraight, test_hal::now));

  // The timer IRQ must cut motor PWM even when the EMG loop is blocked.
  test_hal::now += robot5::ImuGate::kStaleUs - 1;
  MotorTimer(nullptr);
  CHECK(motors.mode() == DriveMode::kStraight);
  ++test_hal::now;
  MotorTimer(nullptr);
  CHECK(motor_cutoff && motors.mode() == DriveMode::kStopped);
  CHECK(test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  puts("Firmware IMU motor gate, immediate down stop and independent stale cutoff passed");
}
