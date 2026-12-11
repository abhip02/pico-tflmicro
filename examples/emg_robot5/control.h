#ifndef EMG_ROBOT5_CONTROL_H_
#define EMG_ROBOT5_CONTROL_H_
#include <algorithm>
#include <cmath>
#include "emg_classifier.h"
#include "drive.h"
#include "stream.h"

namespace robot5 {
constexpr int kClasses = 5;
constexpr const char* kLabels[kClasses] = {"STOP", "FWD", "REV", "LEFT", "RIGHT"};
constexpr float kMinForwardPower = emg_stream::kDrivePower;
inline emg_stream::DriveMode ModeForCommand(unsigned command) {
  using emg_stream::DriveMode;
  switch (command) {
    case 1: return DriveMode::kStraight;
    case 2: return DriveMode::kReverse;
    case 3: return DriveMode::kLeft;
    case 4: return DriveMode::kRight;
    default: return DriveMode::kStopped;
  }
}
// Main-loop writers disable interrupts; the 10 ms timer ISR owns Expire().
// The source timestamp, not inference completion time, bounds motor lifetime.
class MotorDeadline {
 public:
  void Arm(uint32_t source_us) { source_us_ = source_us; armed_ = true; }
  void Disarm() { armed_ = false; }
  bool Expire(uint32_t now) {
    if (!armed_ || static_cast<uint32_t>(now - source_us_) < emg_stream::kStaleUs) return false;
    armed_ = false;
    return true;
  }
 private:
  volatile uint32_t source_us_ = 0;
  volatile bool armed_ = false;
};
class Control {
 public:
  void Stop() {
    stable_.Reset();
    command_ = 0;
    forward_power_ = emg_stream::kDrivePower;
    have_prediction_ = false;
  }
  emg_stream::DriveMode Update(const EmgOutput& out, uint32_t now) {
    if (out.state != EMG_STATE_DRIVING || !out.prediction_valid ||
        out.inference_failed || out.num_classes != kClasses || out.command >= kClasses) {
      Stop();
    } else {
      const int previous = command_;
      command_ = stable_.Update(out.command);
      if (command_ != 1) {
        forward_power_ = emg_stream::kDrivePower;
      } else if (out.command == 1) {
        if (out.fist_intensity_valid && std::isfinite(out.fist_intensity)) {
          const float intensity = std::clamp(out.fist_intensity, 0.0f, 1.0f);
          const float target = kMinForwardPower + intensity * (emg_stream::kMaxForwardPower - kMinForwardPower);
          forward_power_ = previous == 1 ? forward_power_ + 0.35f * (target - forward_power_) : target;
        } else {
          forward_power_ = emg_stream::kDrivePower;
        }
      }
      last_prediction_ = now;
      have_prediction_ = true;
    }
    return mode();
  }
  bool Tick(uint32_t now) {
    if (!have_prediction_ || static_cast<uint32_t>(now - last_prediction_) < emg_stream::kStaleUs)
      return false;
    Stop();
    return true;
  }
  emg_stream::DriveMode mode() const { return ModeForCommand(command_); }
  int command() const { return command_; }
  float forward_power() const { return forward_power_; }
 private:
  emg_stream::StabilityFilter stable_;
  int command_ = 0;
  float forward_power_ = emg_stream::kDrivePower;
  bool have_prediction_ = false;
  uint32_t last_prediction_ = 0;
};
}  // namespace robot5
#endif
