#include <cstdio>
#include "classifier.h"
#include "ascii_stream.h"
#include "drive.h"
#include "rx_queue.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#ifdef EMG_CALIBRATION_USB
#include "calibration_control.h"
emg_stream::CalibrationControl calibration_control;
#endif

#ifndef EMG_INPUT_USB
#define EMG_INPUT_USB 0
#endif
#ifndef EMG_INPUT_ASCII
#define EMG_INPUT_ASCII 0
#endif
#ifndef EMG_ENABLE_MOTORS
#define EMG_ENABLE_MOTORS 0
#endif
namespace {
emg_stream::Classifier classifier;
emg_stream::Motors motors;
#if EMG_INPUT_ASCII
emg_stream::AsciiWindowStream<kEmgWindowSamples, kEmgStrideSamples> stream;
#else
emg_stream::WindowStream<kEmgWindowSamples, kEmgStrideSamples> stream;
#endif
constexpr unsigned kUartBaud = EMG_INPUT_ASCII ? 230400 : 115200;
emg_stream::RxQueue<1024> rx_queue;
volatile bool rx_fault = false;
volatile uint32_t rx_overflows = 0, uart_errors = 0;

void ApplyDrive(emg_stream::DriveMode mode) {
  const auto previous = motors.mode();
  motors.SetMode(mode);
  if (motors.mode() != previous && stdio_usb_connected()) {
    printf("drive_mode,%s\n", emg_stream::DriveModeName(motors.mode()));
  }
}
void StopDrive() {
  classifier.ResetDecision();
  ApplyDrive(emg_stream::DriveMode::kStopped);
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
  motors.Init(EMG_ENABLE_MOTORS); stdio_init_all();
  const bool model_ok = classifier.Init();
  InitInput();
  uint32_t generation = stream.generation(), predictions = 0, overruns = 0;
  uint32_t old_bytes = 0, last_status = time_us_32();
  uint32_t bytes = 0, previous_bytes = 0, previous_samples = 0, previous_predictions = 0;
  bool usb_was_connected = false;
  int8_t window[kEmgWindowSamples][8];
  while (true) {
    const bool usb_connected = stdio_usb_connected();
    if (usb_connected && !usb_was_connected) {
      printf("emg_stream_v2,input=%s,format=%s,baud=%u,mode=RAW,hz=200,window=%d,stride=%d,motors=%s,model=%s,classes=%d,arena=%u\n",
             EMG_INPUT_USB ? "USB_TEST" : "UART0_GP29", EMG_INPUT_ASCII ? "ASCII" : "BINARY",
             kUartBaud, kEmgWindowSamples, kEmgStrideSamples,
             EMG_ENABLE_MOTORS ? "ENABLED" : "OFF", model_ok ? "OK" : "FAILED", kEmgClassCount,
             static_cast<unsigned>(classifier.arena_used_bytes()));
      if (kEmgTemporalBins) printf("model_variant,temporal_context,bins=%d\n", kEmgTemporalBins);
#ifdef EMG_MODEL_SHA256
      printf("model_sha256,%s\n", EMG_MODEL_SHA256);
#endif
#ifdef EMG_CALIBRATION_USB
      printf("calibration_protocol,1\n");
#endif
#ifdef EMG_AUGMENTED_TRAINING
      printf("training_variant,augmented\n");
#endif
#ifdef EMG_EXTRA_DENSE_LAYER
      printf("model_variant,extra_dense_layer\n");
#endif
      printf("prediction_header,number,uptime_ms,last_sample,label,confidence,activity,action,stable_action,inference_us");
      for (int c = 0; c < kEmgClassCount; ++c) printf(",p_%s", kEmgLabels[c]);
      printf("\n");
    }
    if (EMG_INPUT_USB && usb_was_connected && !usb_connected) stream.Reset();
    usb_was_connected = usb_connected;
#ifdef EMG_CALIBRATION_USB
    for (unsigned i = 0; i < 64; ++i) {
      const int ch = getchar_timeout_us(0);
      if (ch == PICO_ERROR_TIMEOUT) break;
      const int command = calibration_control.Command(static_cast<char>(ch));
      if (command) {
        StopDrive(); stream.Reset();
        printf("calibration,%s\n", command == 1 ? "READY" : "INFERENCE");
      }
    }
#endif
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
      if (fault) {
        stream.Reset(); StopDrive(); Event("uart_loss");
#ifdef EMG_CALIBRATION_USB
        if (calibration_control.capturing()) printf("capture_error,uart_loss\n");
#endif
      }
      if (!present) break;
      ++bytes;
      if (static_cast<uint32_t>(time_us_32() - byte.received_us) > emg_stream::kGapUs) {
#ifdef EMG_CALIBRATION_USB
        if (calibration_control.capturing()) printf("capture_error,old_bytes\n");
#endif
        ++old_bytes; stream.Reset(); StopDrive(); continue;
      }
#ifdef EMG_CALIBRATION_USB
      if (calibration_control.capturing()) {
        const int complete = calibration_control.Raw(static_cast<char>(byte.value));
        if (complete > 0 && usb_connected) printf("raw,%s\n", calibration_control.line());
        if (complete < 0 && usb_connected) printf("capture_error,line_too_long\n");
        continue;
      }
#endif
      stream.Push(byte.value, byte.received_us);
    }
    if (stream.Tick(time_us_32())) { StopDrive(); Event("stale"); }
    if (generation != stream.generation()) {
      generation = stream.generation(); StopDrive(); Event("window_reset");
    }
    if (model_ok && stream.Fresh(time_us_32()) && stream.TakeWindow(window)) {
      emg_stream::Prediction result;
      const uint32_t start = time_us_32();
      const bool ok = classifier.Predict(window, &result);
      const uint32_t elapsed = time_us_32() - start;
      if (elapsed >= 50000) ++overruns;
      if (!ok) { stream.Reset(); StopDrive(); Event("inference_failed"); }
      else if (rx_fault || !stream.Fresh(time_us_32())) {
        StopDrive(); Event("result_expired");
      } else {
        ApplyDrive(emg_stream::ModeForAction(kEmgActionNames[result.stable_action]));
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
                            stream.buffered_samples() < kEmgWindowSamples ? "WARMUP" : "RUNNING";
        printf("status,state=%s,baud=%u,counter=%s,bytes=%lu,bytes_s=%.1f,samples_s=%.1f,inferences_s=%.1f,"
               "predictions=%lu,packets=%lu,samples=%lu,buffered=%d,invalid=%lu,gaps=%lu,resets=%lu,stale=%lu,"
               "rx_overflows=%lu,uart_errors=%lu,old_bytes=%lu,skipped_windows=%lu,overruns=%lu,drive_mode=%s\n",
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
               static_cast<unsigned long>(overruns), emg_stream::DriveModeName(motors.mode()));
      }
      previous_bytes = bytes; previous_samples = c.samples; previous_predictions = predictions;
    }
    tight_loop_contents();
  }
}
