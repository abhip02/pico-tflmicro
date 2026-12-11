#pragma once
constexpr int UART0_IRQ = 20;
inline void irq_set_exclusive_handler(int, void (*)()) {}
inline void irq_set_enabled(int, bool) {}
