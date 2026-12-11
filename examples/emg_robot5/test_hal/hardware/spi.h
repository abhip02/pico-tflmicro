#pragma once
#include <cstddef>
#include <cstdint>
inline int spi0 = 0;
inline unsigned spi_write_calls = 0;
inline unsigned spi_init(int, unsigned baud) { return baud; }
inline int spi_write_blocking(int, const uint8_t*, std::size_t count) {
  ++spi_write_calls;
  return count;
}
