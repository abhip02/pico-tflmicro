#pragma once
#include "state.h"
struct pwm_config { unsigned divider = 0, wrap = 0; };
inline unsigned pwm_gpio_to_slice_num(unsigned pin) { return pin / 2; }
inline pwm_config pwm_get_default_config() { return {}; }
inline void pwm_config_set_clkdiv_int_frac(pwm_config* c, uint8_t d, uint8_t) { c->divider = d; }
inline void pwm_config_set_wrap(pwm_config* c, uint16_t wrap) { c->wrap = wrap; }
inline void pwm_init(unsigned, const pwm_config*, bool) { ++test_hal::pwm_calls; }
inline void pwm_set_both_levels(unsigned slice, uint16_t a, uint16_t b) {
  test_hal::duty[slice * 2] = a; test_hal::duty[slice * 2 + 1] = b; ++test_hal::pwm_calls;
}
inline void pwm_set_enabled(unsigned, bool) { ++test_hal::pwm_calls; }
inline void pwm_set_gpio_level(unsigned pin, uint16_t value) { test_hal::duty[pin] = value; ++test_hal::pwm_calls; }
