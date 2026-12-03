// Passive Pololu UART -> USB diagnostic. No BLE assumptions, no UART writes.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "ascii_emg.h"
#include "esp32_sender/emg_protocol.h"
#include "rx_queue.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"

namespace {
emg_stream::RxQueue<1024> queue;
emg_stream::Parser parser;
emg_stream::AsciiEmgParser text_parser;
volatile uint32_t rx_bytes = 0, rx_errors = 0, queue_drops = 0, last_rx_us = 0;
uint32_t requested_baud = 230400, actual_baud = 0;
uint32_t protocol_packets = 0, protocol_samples = 0, invalid_frames = 0;
uint32_t text_samples = 0, text_invalid = 0, last_sample_us = 0;
uint32_t latest_counter = 0;
bool latest_has_counter = false;
int8_t latest[8] = {};
uint8_t preview[128];
size_t preview_size = 0;

void RxInterrupt() {
  while (uart_is_readable(uart0)) {
    const uint32_t raw = uart_get_hw(uart0)->dr;
    ++rx_bytes; last_rx_us = time_us_32();
    if (raw & (UART_UARTDR_OE_BITS | UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS | UART_UARTDR_FE_BITS)) {
      ++rx_errors; uart_get_hw(uart0)->rsr = 0;
    } else if (!queue.Push({last_rx_us, static_cast<uint8_t>(raw)})) {
      ++queue_drops;
    }
  }
}
void Clear() {
  const uint32_t saved = save_and_disable_interrupts();
  queue.Clear(); rx_bytes = rx_errors = queue_drops = last_rx_us = 0;
  restore_interrupts(saved);
  parser.Reset(); preview_size = 0;
  text_parser.Reset(); text_samples = text_invalid = last_sample_us = 0;
  latest_has_counter = false;
  protocol_packets = protocol_samples = invalid_frames = 0;
}
void SetBaud(uint32_t baud) {
  irq_set_enabled(UART0_IRQ, false);
  uart_set_irq_enables(uart0, false, false);
  uart_deinit(uart0);
  requested_baud = baud; actual_baud = uart_init(uart0, baud);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_hw_flow(uart0, false, false);
  uart_set_fifo_enabled(uart0, true);
  Clear();
  uart_set_irq_enables(uart0, true, false);
  irq_set_enabled(UART0_IRQ, true);
}
void Help() {
  printf("uart_monitor_v2 RX=GP29 TX=disabled format=8N1 motors=OFF baud=%lu actual=%lu\n",
         static_cast<unsigned long>(requested_baud), static_cast<unsigned long>(actual_baud));
  printf("USB commands: baud 230400 | baud 115200 | clear | help\n");
  printf("CSV: optional uint32 counter + eight signed channels -128..127; space or newline terminator.\n");
  printf("hex/ascii show up to the first 128 good bytes each second; counters include all input.\n");
  printf("protocol counters recognize this repo's 36-byte format only; other formats still show bytes.\n");
}
// USB input is consumed locally. Commands are NEVER forwarded to the dev board.
bool Command(const char* text) {
  if (!std::strcmp(text, "help")) { Help(); return false; }
  if (!std::strcmp(text, "clear")) { Clear(); puts("Counters cleared."); return true; }
  if (!std::strncmp(text, "baud ", 5)) {
    char* end = nullptr;
    const unsigned long baud = std::strtoul(text + 5, &end, 10);
    if (end != text + 5 && *end == '\0' && baud >= 300 && baud <= 1000000) {
      SetBaud(static_cast<uint32_t>(baud)); Help(); return true;
    }
  }
  puts("Unknown command. Use: help, clear, or baud <300..1000000>");
  return false;
}
}

int main() {
  for (unsigned pin : {10u, 11u, 14u, 15u}) {
    gpio_init(pin); gpio_put(pin, 0); gpio_set_dir(pin, GPIO_OUT);
  }
  // Keep the return wire high impedance. Only GP29 is connected to UART0.
  gpio_init(28); gpio_set_dir(28, GPIO_IN); gpio_disable_pulls(28);
  gpio_set_function(29, GPIO_FUNC_UART); gpio_pull_up(29);
  stdio_init_all();
  uart_init(uart0, requested_baud);
  irq_set_exclusive_handler(UART0_IRQ, RxInterrupt);
  SetBaud(requested_baud);
  uint32_t last_report = time_us_32(), previous_bytes = 0, previous_samples = 0;
  bool was_connected = false;
  char command[48]; size_t command_size = 0; bool command_overflow = false;
  while (true) {
    const bool connected = stdio_usb_connected();
    if (connected && !was_connected) Help();
    if (!connected) { command_size = 0; command_overflow = false; }
    was_connected = connected;
    for (unsigned i = 0; i < 1024; ++i) {
      emg_stream::RxByte byte;
      const uint32_t saved = save_and_disable_interrupts();
      const bool present = queue.Pop(&byte);
      restore_interrupts(saved);
      if (!present) break;
      if (preview_size < sizeof(preview)) preview[preview_size++] = byte.value;
      int8_t values[8];
      const auto text_event = text_parser.Push(byte.value, values);
      if (text_event == emg_stream::AsciiEmgParser::Event::kSample) {
        ++text_samples; memcpy(latest, values, sizeof(latest)); last_sample_us = byte.received_us;
        latest_has_counter = text_parser.has_counter(); latest_counter = text_parser.counter();
      } else if (text_event == emg_stream::AsciiEmgParser::Event::kInvalid) ++text_invalid;
      emg_stream::Packet packet;
      const auto event = parser.Push(byte.value, &packet);
      if (event == emg_stream::Parser::Event::kPacket) {
        ++protocol_packets;
        if (packet.type == emg_stream::PacketType::kData) protocol_samples += packet.count;
      } else if (event == emg_stream::Parser::Event::kInvalid) ++invalid_frames;
    }
    // Limit USB command processing so serial input cannot starve UART capture.
    for (unsigned i = 0; i < 64; ++i) {
      const int ch = getchar_timeout_us(0);
      if (ch == PICO_ERROR_TIMEOUT) break;
      if (ch == '\r' || ch == '\n') {
        if (command_overflow) puts("Command too long; ignored.");
        else if (command_size) {
          command[command_size] = '\0';
          if (Command(command)) { previous_bytes = previous_samples = 0; last_report = time_us_32(); }
        }
        command_size = 0; command_overflow = false;
      } else if (ch == 8 || ch == 127) {
        if (command_size) --command_size;
      } else if (ch >= 32 && ch <= 126 && !command_overflow) {
        if (command_size + 1 < sizeof(command)) command[command_size++] = static_cast<char>(ch);
        else command_overflow = true;
      }
    }
    const uint32_t now = time_us_32();
    if (static_cast<uint32_t>(now - last_report) >= 1000000) {
      const uint32_t saved = save_and_disable_interrupts();
      const uint32_t bytes = rx_bytes, errors = rx_errors, drops = queue_drops, last_byte = last_rx_us;
      restore_interrupts(saved);
      if (connected) {
        printf("status baud=%lu bytes_total=%lu bytes/s=%.1f csv_samples=%lu samples/s=%.1f csv_invalid=%lu "
               "uart_errors=%lu queue_drops=%lu "
               "protocol_packets=%lu protocol_samples=%lu invalid_frames=%lu idle_ms=%lu\n",
               static_cast<unsigned long>(requested_baud), static_cast<unsigned long>(bytes),
               (bytes - previous_bytes) * 1000000.0 / static_cast<uint32_t>(now - last_report),
               static_cast<unsigned long>(text_samples),
               (text_samples - previous_samples) * 1000000.0 / static_cast<uint32_t>(now - last_report),
               static_cast<unsigned long>(text_invalid),
               static_cast<unsigned long>(errors), static_cast<unsigned long>(drops),
               static_cast<unsigned long>(protocol_packets), static_cast<unsigned long>(protocol_samples),
               static_cast<unsigned long>(invalid_frames),
               static_cast<unsigned long>(bytes ? static_cast<uint32_t>(time_us_32() - last_byte) / 1000 : 0));
        if (text_samples) {
          printf("latest_csv age_ms=%lu ", static_cast<unsigned long>(
              static_cast<uint32_t>(time_us_32() - last_sample_us) / 1000));
          if (latest_has_counter) printf("counter=%lu ", static_cast<unsigned long>(latest_counter));
          printf("channels=");
          for (int i = 0; i < 8; ++i) printf("%s%d", i ? "," : "", static_cast<int>(latest[i]));
          putchar('\n');
        }
        for (size_t i = 0; i < preview_size; i += 16) {
          printf("hex ");
          for (size_t j = 0; j < 16; ++j)
            if (i + j < preview_size) printf("%02X ", preview[i + j]); else printf("   ");
          printf(" | ");
          for (size_t j = i; j < i + 16 && j < preview_size; ++j)
            putchar(preview[j] >= 32 && preview[j] <= 126 ? preview[j] : '.');
          putchar('\n');
        }
      }
      previous_bytes = bytes; previous_samples = text_samples; last_report = now; preview_size = 0;
    }
    tight_loop_contents();
  }
}
