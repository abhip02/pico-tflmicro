#pragma once
#include <cstdint>
namespace test_hal {
inline uint32_t now = 0;
inline bool levels[30] = {}, outputs[30] = {};
inline unsigned duty[30] = {}, functions[30] = {};
inline unsigned pwm_calls = 0;
}
