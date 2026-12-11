#ifndef ROBOT5_IMU_GATE_H_
#define ROBOT5_IMU_GATE_H_

#include <cmath>
#include <cstdint>

#include "imu_input.h"

namespace robot5 {
class ImuGate {
 public:
  enum class Stage { kWaitDown, kCaptureDown, kWaitRaised, kCaptureRaised, kReady };
  static constexpr uint32_t kStaleUs = 150000;
  static constexpr uint32_t kPoseTimeoutUs = 3000000;
  static constexpr unsigned kPoseSamples = 20;
  static constexpr unsigned kRearmSamples = 5;

  Stage stage() const { return stage_; }
  bool ready() const { return stage_ == Stage::kReady; }
  unsigned captured() const { return captured_; }
  uint32_t last_sample_us() const { return last_sample_us_; }
  bool Fresh(uint32_t now) const { return have_sample_ && now - last_sample_us_ < kStaleUs; }
  bool AllowsDrive(uint32_t now) const { return ready() && armed_ && Fresh(now); }
  bool PredatesExpiry(uint32_t received_us, uint32_t now) const {
    return have_sample_ && !Fresh(now) && received_us - last_sample_us_ < kStaleUs;
  }

  void Reset() { *this = ImuGate{}; }

  // A transport failure or an untrusted orientation clears permission and any
  // partial pose, but preserves poses that have already been recorded.
  void Inhibit() {
    armed_ = false;
    raised_streak_ = 0;
    captured_ = 0;
    sum_ = {};
  }

  bool BeginCapture(uint32_t now) {
    if (stage_ != Stage::kWaitDown && stage_ != Stage::kWaitRaised) return false;
    Inhibit();
    stage_ = stage_ == Stage::kWaitDown ? Stage::kCaptureDown : Stage::kCaptureRaised;
    capture_started_us_ = now;
    return true;
  }

  void CancelCapture() {
    if (stage_ == Stage::kCaptureDown) stage_ = Stage::kWaitDown;
    if (stage_ == Stage::kCaptureRaised) stage_ = Stage::kWaitRaised;
    Inhibit();
  }

  void Tick(uint32_t now) {
    if (!Fresh(now)) Inhibit();
    if (!Capturing() || now - capture_started_us_ < kPoseTimeoutUs) return;
    CancelCapture();
  }

  void Observe(const ImuSample& sample, uint32_t received_us) {
    Tick(received_us);
    Vec gravity{static_cast<float>(sample.x), static_cast<float>(sample.y),
                static_cast<float>(sample.z)};
    constexpr float kRawCountsPerG = 2048.0f;
    constexpr float kMinGravity = 0.65f * kRawCountsPerG;
    constexpr float kMaxGravity = 1.35f * kRawCountsPerG;
    const float norm2 = Dot(gravity, gravity);
    if (norm2 < kMinGravity * kMinGravity || norm2 > kMaxGravity * kMaxGravity) {
      Inhibit();
      return;
    }
    gravity = Scale(gravity, 1.0f / std::sqrt(norm2));

    // A repeated counter cannot refresh the lease or advance calibration.
    // An unsafe vector still revokes permission if the frame is duplicated.
    if (have_sample_ && last_counter_ == sample.counter) {
      if (ready() && !LooksRaised(gravity, armed_)) Inhibit();
      return;
    }
    if (Fresh(received_us) && !CounterAdvances(sample.counter, last_counter_)) {
      Inhibit();
      last_counter_ = sample.counter;  // Rebase a restarted sender without arming on this frame.
      last_sample_us_ = received_us;
      return;
    }
    have_sample_ = true;
    last_counter_ = sample.counter;
    last_sample_us_ = received_us;
    if (Capturing()) {
      Capture(gravity);
    } else if (ready()) {
      if (!LooksRaised(gravity, armed_)) {
        Inhibit();
      } else if (!armed_ && ++raised_streak_ >= kRearmSamples) {
        armed_ = true;
      }
    }
  }

 private:
  struct Vec { float x = 0, y = 0, z = 0; };
  static float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
  static Vec Scale(Vec v, float factor) { return {v.x * factor, v.y * factor, v.z * factor}; }
  static bool CounterAdvances(uint32_t next, uint32_t last) {
    // Accept both a uint16 rollover and uint32 sequence numbers.
    if (next <= UINT16_MAX && last <= UINT16_MAX)
      return static_cast<uint16_t>(next - last) < 0x8000u;
    return next - last < 0x80000000u;
  }
  bool Capturing() const { return stage_ == Stage::kCaptureDown || stage_ == Stage::kCaptureRaised; }

  bool LooksRaised(Vec gravity, bool retaining) const {
    const float raised = Dot(gravity, raised_);
    const float down = Dot(gravity, down_);
    // Re-arm inside a narrower cone than the one needed to retain permission.
    // An orientation close to the recorded down pose always blocks.
    return raised >= (retaining ? 0.78f : 0.87f) && down < 0.80f && raised - down >= 0.20f;
  }

  void Capture(Vec gravity) {
    if (captured_ && Dot(pose_start_, gravity) < 0.985f) Inhibit();
    if (!captured_) pose_start_ = gravity;
    sum_.x += gravity.x;
    sum_.y += gravity.y;
    sum_.z += gravity.z;
    if (++captured_ != kPoseSamples) return;

    const Vec pose = Scale(sum_, 1.0f / std::sqrt(Dot(sum_, sum_)));
    if (stage_ == Stage::kCaptureDown) {
      down_ = pose;
      stage_ = Stage::kWaitRaised;
    } else if (Dot(down_, pose) > 0.70f) {
      // At least about 45 degrees apart is needed to separate the poses.
      stage_ = Stage::kWaitRaised;
    } else {
      raised_ = pose;
      stage_ = Stage::kReady;
    }
    Inhibit();
  }

  Stage stage_ = Stage::kWaitDown;
  Vec down_{}, raised_{}, pose_start_{}, sum_{};
  uint32_t capture_started_us_ = 0;
  uint32_t last_sample_us_ = 0, last_counter_ = 0;
  unsigned captured_ = 0, raised_streak_ = 0;
  bool have_sample_ = false, armed_ = false;
};
}  // namespace robot5
#endif
