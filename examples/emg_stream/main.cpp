#include <cstdio>
#include <initializer_list>
#include "classifier.h"
#include "ascii_stream.h"
#include "rx_queue.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"

#ifndef EMG_INPUT_USB
#define EMG_INPUT_USB 0
#endif
#ifndef EMG_INPUT_ASCII
#define EMG_INPUT_ASCII 0
#endif
namespace {
emg_stream::Classifier classifier;
#if EMG_INPUT_ASCII
emg_stream::AsciiStream stream;
#else
emg_stream::Stream stream;
#endif
constexpr unsigned kUartBaud = EMG_INPUT_ASCII ? 230400 : 115200;
emg_stream::RxQueue<1024> rx_queue;
volatile bool rx_fault = false;
volatile uint32_t rx_overflows = 0, uart_errors = 0;

// The diagnostic firmware never drives the wheels, including during failures.
void MotorsOff() {
  for (const unsigned pin : {10u, 11u, 14u, 15u}) {
    gpio_init(pin); gpio_put(pin, 0); gpio_set_dir(pin, GPIO_OUT);
  }
}
void RxInterrupt() {
  while (uart_is_readable(uart0)) {
    const uint32_t raw = uart_get_hw(uart0)->dr;
    if (raw & (UART_UARTDR_OE_BITS | UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS | UART_UARTDR_FE_BITS)) {
      ++uart_errors; rx_fault = true; uart_get_hw(uart0)->rsr = 0;
    } else if (!rx_fault && !rx_queue.Push({time_us_32(), static_cast<uint8_t>(raw)})) {
      ++rx_overflows; rx_fault = true;
    }
  }
}
void InitInput() {
  if (EMG_INPUT_USB) return;
  gpio_set_function(28, GPIO_FUNC_UART); gpio_set_function(29, GPIO_FUNC_UART);
  gpio_pull_up(29);  // Defined idle when the sender is disconnected.
  uart_init(uart0, kUartBaud);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_hw_flow(uart0, false, false); uart_set_fifo_enabled(uart0, true);
  irq_set_exclusive_handler(UART0_IRQ, RxInterrupt);
  irq_set_enabled(UART0_IRQ, true); uart_set_irq_enables(uart0, true, false);
}
// Fault and queue changes are atomic with respect to the UART ISR.
bool PopByte(emg_stream::RxByte* byte, bool* fault) {
  const uint32_t saved = save_and_disable_interrupts();
  *fault = rx_fault;
  if (*fault) { rx_queue.Clear(); rx_fault = false; }
  const bool present = rx_queue.Pop(byte);
  restore_interrupts(saved);
  return present;
}
void Event(const char* reason) {
  if (stdio_usb_connected()) printf("event,%s,NO_ACTION\n", reason);
}
}

int main() {
  MotorsOff(); stdio_init_all();
  const bool model_ok = classifier.Init();
  InitInput();
  uint32_t generation = stream.generation(), predictions = 0, overruns = 0;
  uint32_t old_bytes = 0, last_status = time_us_32();
  uint32_t bytes = 0, previous_bytes = 0, previous_samples = 0, previous_predictions = 0;
  bool usb_was_connected = false;
  int8_t window[emg_stream::kWindow][8];
  while (true) {
    const bool usb_connected = stdio_usb_connected();
    if (usb_connected && !usb_was_connected) {
      printf("emg_stream_v2,input=%s,format=%s,baud=%u,mode=RAW,hz=200,window=40,stride=10,motors=OFF,model=%s,arena=%u\n",
             EMG_INPUT_USB ? "USB_TEST" : "UART0_GP29", EMG_INPUT_ASCII ? "ASCII" : "BINARY",
             kUartBaud, model_ok ? "OK" : "FAILED",
             static_cast<unsigned>(classifier.arena_used_bytes()));
      printf("prediction_header,number,uptime_ms,last_sample,label,confidence,activity,action,stable_action,inference_us");
      for (int c = 0; c < kEmgClassCount; ++c) printf(",p_%s", kEmgLabels[c]);
      printf("\n");
    }
    if (EMG_INPUT_USB && usb_was_connected && !usb_connected) stream.Reset();
    usb_was_connected = usb_connected;
    // Bounded work per iteration, even if an invalid sender floods the port.
    for (unsigned i = 0; i < 1024; ++i) {
      emg_stream::RxByte byte;
      bool fault = false, present;
      if (EMG_INPUT_USB) {
        const int ch = getchar_timeout_us(0);
        present = ch != PICO_ERROR_TIMEOUT;
        byte = {time_us_32(), static_cast<uint8_t>(ch)};
      } else {
        present = PopByte(&byte, &fault);
      }
      if (fault) { stream.Reset(); Event("uart_loss"); }
      if (!present) break;
      ++bytes;
      if (static_cast<uint32_t>(time_us_32() - byte.received_us) > emg_stream::kGapUs) {
        ++old_bytes; stream.Reset(); continue;
      }
      stream.Push(byte.value, byte.received_us);
    }
    if (stream.Tick(time_us_32())) Event("stale");
    if (generation != stream.generation()) {
      generation = stream.generation(); classifier.ResetDecision(); Event("window_reset");
    }
    if (model_ok && stream.Fresh(time_us_32()) && stream.TakeWindow(window)) {
      emg_stream::Prediction result;
      const uint32_t start = time_us_32();
      const bool ok = classifier.Predict(window, &result);
      const uint32_t elapsed = time_us_32() - start;
      if (elapsed >= 50000) ++overruns;
      if (!ok) { stream.Reset(); Event("inference_failed"); }
      else if (rx_fault || !stream.Fresh(time_us_32())) {
        classifier.ResetDecision(); Event("result_expired");
      } else {
        ++predictions;
        if (stdio_usb_connected()) {
          printf("prediction,%lu,%lu,%lu,%s,%.4f,%.3f,%s,%s,%lu",
                 static_cast<unsigned long>(predictions), static_cast<unsigned long>(to_ms_since_boot(get_absolute_time())),
                 static_cast<unsigned long>(stream.last_sequence()),
                 kEmgLabels[result.best_class], static_cast<double>(result.confidence),
                 static_cast<double>(result.activity), kEmgActionNames[result.action],
                 kEmgActionNames[result.stable_action], static_cast<unsigned long>(elapsed));
          for (int c = 0; c < kEmgClassCount; ++c) printf(",%.4f", static_cast<double>(result.probabilities[c]));
          printf("\n");
        }
      }
    }
    const uint32_t now = time_us_32(), status_us = now - last_status;
    if (status_us >= 1000000) {
      last_status = now;
      const auto& c = stream.stats();
      if (stdio_usb_connected()) {
        const char* state = !model_ok ? "MODEL_FAILED" : !stream.Fresh(now) ? "WAITING" :
                            stream.buffered_samples() < emg_stream::kWindow ? "WARMUP" : "RUNNING";
        printf("status,state=%s,baud=%u,counter=%s,bytes=%lu,bytes_s=%.1f,samples_s=%.1f,inferences_s=%.1f,"
               "predictions=%lu,packets=%lu,samples=%lu,buffered=%d,invalid=%lu,gaps=%lu,resets=%lu,stale=%lu,"
               "rx_overflows=%lu,uart_errors=%lu,old_bytes=%lu,skipped_windows=%lu,overruns=%lu\n",
               state, kUartBaud, stream.counter_source(), static_cast<unsigned long>(bytes),
               (bytes - previous_bytes) * 1000000.0 / status_us,
               (c.samples - previous_samples) * 1000000.0 / status_us,
               (predictions - previous_predictions) * 1000000.0 / status_us,
               static_cast<unsigned long>(predictions),
               static_cast<unsigned long>(c.packets), static_cast<unsigned long>(c.samples), stream.buffered_samples(),
               static_cast<unsigned long>(c.invalid), static_cast<unsigned long>(c.gaps),
               static_cast<unsigned long>(c.resets), static_cast<unsigned long>(c.stale),
               static_cast<unsigned long>(rx_overflows), static_cast<unsigned long>(uart_errors),
               static_cast<unsigned long>(old_bytes), static_cast<unsigned long>(c.skipped_windows),
               static_cast<unsigned long>(overruns));
      }
      previous_bytes = bytes; previous_samples = c.samples; previous_predictions = predictions;
    }
    tight_loop_contents();
  }
}
