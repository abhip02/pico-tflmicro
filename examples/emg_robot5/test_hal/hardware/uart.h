#pragma once
#include <cstdint>
inline int uart0 = 0;
constexpr int UART_PARITY_NONE = 0;
constexpr uint32_t UART_UARTDR_OE_BITS = 1 << 11, UART_UARTDR_BE_BITS = 1 << 10,
                   UART_UARTDR_PE_BITS = 1 << 9, UART_UARTDR_FE_BITS = 1 << 8;
struct uart_hw_t { uint32_t dr = 0, rsr = 0; };
inline bool uart_is_readable(int) { return false; }
inline uart_hw_t* uart_get_hw(int) { static uart_hw_t hw; return &hw; }
inline void uart_init(int, unsigned) {}
inline void uart_set_format(int, int, int, int) {}
inline void uart_set_hw_flow(int, bool, bool) {}
inline void uart_set_fifo_enabled(int, bool) {}
inline void uart_set_irq_enables(int, bool, bool) {}
