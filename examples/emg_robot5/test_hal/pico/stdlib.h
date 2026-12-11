#pragma once
#include "state.h"
constexpr int GPIO_OUT = 1, GPIO_IN = 0, GPIO_FUNC_PWM = 4, GPIO_FUNC_UART = 2;
constexpr int GPIO_FUNC_SPI = 1, GPIO_FUNC_SIO = 5, GPIO_FUNC_NULL = 31;
constexpr int PICO_ERROR_TIMEOUT = -1;
inline void gpio_init(unsigned pin) { test_hal::functions[pin] = 0; }
inline void gpio_put(unsigned pin, bool value) { test_hal::levels[pin] = value; }
inline void gpio_set_dir(unsigned pin, bool output) { test_hal::outputs[pin] = output; }
inline void gpio_set_function(unsigned pin, int function) { test_hal::functions[pin] = function; }
inline void gpio_pull_up(unsigned) {}
inline bool gpio_get(unsigned pin) { return test_hal::levels[pin]; }
inline uint32_t time_us_32() { return test_hal::now; }
inline uint32_t get_absolute_time() { return test_hal::now; }
inline uint32_t to_ms_since_boot(uint32_t time) { return time / 1000; }
inline void stdio_init_all() {}
inline int getchar_timeout_us(unsigned) { return PICO_ERROR_TIMEOUT; }
inline void tight_loop_contents() {}
inline void sleep_ms(uint32_t) {}
inline void sleep_us(uint64_t) {}
struct repeating_timer_t {};
inline bool add_repeating_timer_ms(int, bool (*)(repeating_timer_t*), void*, repeating_timer_t*) { return true; }
