// Execute the production UART command handlers, timer ISR and motor driver
// with an observable GPIO/PWM clock shim. No robot motion is performed here.
#define main robot5_firmware_main
#include "main.cpp"
#undef main
#include <cstdlib>
#include "hardware/spi.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main() {
  using emg_stream::DriveMode;
  motors.Init(false);
  CHECK(Drive(DriveMode::kStraight, 0));
  CHECK(motors.mode() == DriveMode::kStopped && test_hal::pwm_calls == 0);
  Drive(DriveMode::kStopped);
  motors.Init(true);
  CHECK(test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  CHECK(Drive(DriveMode::kReverse, 0));
  CHECK(test_hal::levels[10] && test_hal::levels[11]);
  CHECK(test_hal::duty[14] == 409 && test_hal::duty[15] == 409);
  test_hal::now = 249999;
  MotorTimer(nullptr);
  CHECK(motors.mode() == DriveMode::kReverse);
  test_hal::now = 250000;
  // No main-loop call: the IRQ must zero actual PWM while inference is stalled.
  MotorTimer(nullptr);
  CHECK(motor_cutoff && motors.mode() == DriveMode::kStopped);
  CHECK(test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  CHECK(!Drive(DriveMode::kStraight, test_hal::now));
  CHECK(TakeMotorCutoff());
  Reset("motor_timeout");
  CHECK(!Drive(DriveMode::kStraight, 0));  // Old result cannot refresh its lease.
  CHECK(Drive(DriveMode::kStraight, test_hal::now));
  CHECK(!test_hal::levels[10] && !test_hal::levels[11]);
  CHECK(test_hal::duty[14] == 409 && test_hal::duty[15] == 409);
  CHECK(Drive(DriveMode::kStraight, test_hal::now, 0.15f));
  CHECK(test_hal::duty[14] == 614 && test_hal::duty[15] == 614);
  CHECK(Drive(DriveMode::kStraight, test_hal::now, 1.0f));
  CHECK(test_hal::duty[14] == 819 && test_hal::duty[15] == 819);
  CHECK(Drive(DriveMode::kLeft, test_hal::now));
  CHECK(!test_hal::levels[10] && test_hal::levels[11]);
  CHECK(test_hal::duty[14] == 409 && test_hal::duty[15] == 409);
  CHECK(Drive(DriveMode::kRight, test_hal::now));
  CHECK(test_hal::levels[10] && !test_hal::levels[11]);
  const auto spec = emg_robot5_model_spec();
  model_ok = emg_init(&spec, &output);
  CHECK(model_ok);
  Command(false);
  CHECK(output.state == EMG_STATE_RECORDING && motors.mode() == DriveMode::kStopped);
  for (const char ch : "3,4,5\n") {
    if (!ch) break;
    input.Push(ch, test_hal::now);
  }
  int8_t sample[1][8];
  CHECK(!input.TakeWindow(sample));
  for (const char ch : "1,1,2,3,4,5,6,7,8\n") {
    if (!ch) break;
    input.Push(ch, test_hal::now);
  }
  CHECK(input.TakeWindow(sample));
  emg_on_sample(sample[0], &output);
  CHECK(output.state == EMG_STATE_RECORDING);
  Command(true);
  CHECK(output.state == EMG_STATE_WAIT_START && output.command == 0);
  CHECK(test_hal::duty[14] == 0 && test_hal::duty[15] == 0);
  auto screen = robot5::MakeCalibrationScreen(output, false, true);
  CHECK(std::strcmp(screen.title, "CALIBRATION 1/5") == 0);
  CHECK(std::strcmp(screen.pose, "RELAX") == 0);
  CHECK(std::strcmp(screen.footer, "WAITING FOR MYO") == 0);
  output.state = EMG_STATE_RECORDING;
  output.calibration_motion = 4;
  output.samples_remaining = 210;
  screen = robot5::MakeCalibrationScreen(output, true, true);
  CHECK(std::strcmp(screen.title, "CALIBRATION 5/5") == 0);
  CHECK(std::strcmp(screen.pose, "EXTEND") == 0);
  CHECK(std::strcmp(screen.footer, "HOLD FOR 1.1 S") == 0);
  output.state = EMG_STATE_FITTING;
  screen = robot5::MakeCalibrationScreen(output, true, true);
  CHECK(std::strcmp(screen.pose, "FITTING") == 0);
  robot5::CalibrationDisplay oled;
  const auto before = spi_write_calls;
  oled.Update(screen);
  CHECK(spi_write_calls == before + 16);
  oled.Update(screen);
  CHECK(spi_write_calls == before + 16);
  puts("production motor PWM, independent timeout, stale result rejection and USB calibration controls passed");
}
