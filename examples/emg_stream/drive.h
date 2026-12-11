#ifndef EMG_STREAM_DRIVE_H_
#define EMG_STREAM_DRIVE_H_

#include <cstring>

namespace emg_stream {
enum class DriveMode { kStopped, kStraight, kLeft, kRight, kReverse };

// Signed motor power, like my-3pi/src/lib/Motors.lf: -1 reverse, +1 forward.
constexpr float kDrivePower = 0.1f;
constexpr float kMaxForwardPower = 0.2f;
constexpr float kTurnPower = 0.1f;
struct WheelPowers { float left, right; };

inline DriveMode ModeForAction(const char* action) {
  if (std::strcmp(action, "FIST") == 0) return DriveMode::kStraight;
  if (std::strcmp(action, "WRIST_FLEXION") == 0) return DriveMode::kLeft;
  if (std::strcmp(action, "WRIST_EXTENSION") == 0) return DriveMode::kRight;
  return DriveMode::kStopped;
}

inline WheelPowers PowersForMode(DriveMode mode) {
  switch (mode) {
    case DriveMode::kStraight: return {kDrivePower, kDrivePower};
    case DriveMode::kReverse: return {-kDrivePower, -kDrivePower};
    case DriveMode::kLeft: return {-kTurnPower, kTurnPower};
    case DriveMode::kRight: return {kTurnPower, -kTurnPower};
    default: return {0.0f, 0.0f};
  }
}

inline const char* DriveModeName(DriveMode mode) {
  switch (mode) {
    case DriveMode::kStraight: return "STRAIGHT";
    case DriveMode::kReverse: return "REVERSE";
    case DriveMode::kLeft: return "LEFT";
    case DriveMode::kRight: return "RIGHT";
    default: return "STOPPED";
  }
}

// Pico implementation in drive.cpp. Disabled diagnostic builds keep GPIO low.
class Motors {
 public:
  void Init(bool enabled);
  void SetMode(DriveMode mode, float forward_power = kDrivePower);
  DriveMode mode() const { return mode_; }
  float duty() const { return duty_; }
 private:
  bool enabled_ = false;
  DriveMode mode_ = DriveMode::kStopped;
  float duty_ = 0;
};
}  // namespace emg_stream
#endif
