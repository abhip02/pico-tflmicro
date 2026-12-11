#include "drive.h"
#include <cmath>
#include <initializer_list>
#include "hardware/pwm.h"
#include "pico/stdlib.h"

namespace emg_stream {
namespace {
// Same pins, 12-bit PWM and active-low forward direction as my-3pi motors.c.
constexpr unsigned kRightDirection = 10, kLeftDirection = 11;
constexpr unsigned kRightSpeed = 14, kLeftSpeed = 15;
constexpr uint16_t kMaxMotorPower = 0x0fff;

void SetPower(float power, unsigned direction, unsigned speed) {
  if (!std::isfinite(power)) power = 0;
  const float magnitude = std::fmin(std::fabs(power), 1.0f);
  gpio_put(direction, power < 0);
  pwm_set_gpio_level(speed, static_cast<uint16_t>(magnitude * kMaxMotorPower));
}
}

void Motors::Init(bool enabled) {
  enabled_ = enabled;
  mode_ = DriveMode::kStopped;
  for (const unsigned pin : {kRightDirection, kLeftDirection, kRightSpeed, kLeftSpeed}) {
    gpio_init(pin); gpio_put(pin, 0); gpio_set_dir(pin, GPIO_OUT);
  }
  if (!enabled_) return;
  // Both speed pins share a PWM slice. Clear its output before connecting pins.
  const unsigned slice = pwm_gpio_to_slice_num(kRightSpeed);
  pwm_config config = pwm_get_default_config();
  pwm_config_set_clkdiv_int_frac(&config, 1, 0);
  pwm_config_set_wrap(&config, kMaxMotorPower);
  pwm_init(slice, &config, false);
  pwm_set_both_levels(slice, 0, 0);
  gpio_set_function(kRightSpeed, GPIO_FUNC_PWM);
  gpio_set_function(kLeftSpeed, GPIO_FUNC_PWM);
  pwm_set_enabled(slice, true);
}

void Motors::SetMode(DriveMode mode) {
  if (!enabled_ || mode == mode_) return;
  const WheelPowers power = PowersForMode(mode);
  SetPower(power.left, kLeftDirection, kLeftSpeed);
  SetPower(power.right, kRightDirection, kRightSpeed);
  mode_ = mode;
}
}  // namespace emg_stream
