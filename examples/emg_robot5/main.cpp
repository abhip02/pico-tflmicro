#include <cstdio>
#include "calibration_screen.h"
#include "sample_input.h"
#include "control.h"
#include "emg_robot5_model_data.h"
#include "imu_gate.h"
#include "rx_queue.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#ifndef EMG_ENABLE_MOTORS
#define EMG_ENABLE_MOTORS 0
#endif
#ifndef EMG_PRETRAINED_DRIVE
#define EMG_PRETRAINED_DRIVE 0
#endif
#ifndef EMG_ENABLE_IMU_INTERLOCK
#define EMG_ENABLE_IMU_INTERLOCK 0
#endif

namespace {
constexpr unsigned kBaud = 230400, kButtonA = 25;
constexpr bool kImuInterlock = EMG_ENABLE_IMU_INTERLOCK;
emg_stream::Motors motors;
robot5::Control control;
robot5::CalibrationDisplay calibration_display;
robot5::MotorDeadline motor_deadline;
volatile bool motor_cutoff = false;
repeating_timer_t motor_timer;
robot5::ImuInput imu_input;
robot5::ImuGate imu_gate;
volatile uint32_t motor_imu_us = 0;
uint32_t imu_samples = 0, imu_invalid = 0;
// Deliver every validated sample to the imported runtime, which owns its 52x8 ring.
robot5::SampleInput input;
emg_stream::RxQueue<2048> rx_queue;
volatile bool rx_fault = false;
volatile uint32_t rx_bytes = 0, rx_overflows = 0, uart_errors = 0;
EmgOutput output{};
uint32_t predictions = 0;
bool model_ok = false;
struct PendingDrive {
  uint32_t received_us = 0, elapsed_us = 0, sequence = 0;
  bool ready = false;
};
PendingDrive pending_drive;

bool Drive(emg_stream::DriveMode mode, uint32_t source_us = 0,
           float forward_power = emg_stream::kDrivePower) {
  const uint32_t saved = save_and_disable_interrupts();
  const uint32_t now = time_us_32();
  const bool unresolved_uart = kImuInterlock && (rx_fault || !rx_queue.Empty() || uart_is_readable(uart0));
  if (mode != emg_stream::DriveMode::kStopped &&
      (motor_cutoff || now - source_us >= emg_stream::kStaleUs ||
       (kImuInterlock && (!imu_gate.AllowsDrive(now) || unresolved_uart)))) {
    restore_interrupts(saved);
    return false;
  }
  auto previous = motors.mode();
  if (mode == emg_stream::DriveMode::kStopped) motor_deadline.Disarm();
  else motor_deadline.Arm(source_us);
  motors.SetMode(mode, forward_power);
  const auto current = motors.mode();
  restore_interrupts(saved);
  if (current != previous && stdio_usb_connected())
    printf("drive_mode,%s\n", emg_stream::DriveModeName(current));
  return true;
}
bool MotorTimer(repeating_timer_t*) {
  const uint32_t now = time_us_32();
  const bool imu_expired = kImuInterlock && motors.mode() != emg_stream::DriveMode::kStopped &&
                           (rx_fault || now - motor_imu_us >= robot5::ImuGate::kStaleUs);
  if (motor_deadline.Expire(now) || imu_expired) {
    motor_deadline.Disarm();
    motors.SetMode(emg_stream::DriveMode::kStopped);
    motor_cutoff = true;
  }
  return true;
}
bool TakeMotorCutoff() {
  const uint32_t saved = save_and_disable_interrupts();
  const bool cutoff = motor_cutoff; motor_cutoff = false;
  restore_interrupts(saved);
  return cutoff;
}
void RefreshScreen() {
  if constexpr (kImuInterlock) {
    using Stage = robot5::ImuGate::Stage;
    const auto stage = imu_gate.stage();
    const uint32_t now = time_us_32();
    if (model_ok && !imu_gate.ready()) {
      const bool down = stage == Stage::kWaitDown || stage == Stage::kCaptureDown;
      const bool capturing = stage == Stage::kCaptureDown || stage == Stage::kCaptureRaised;
      robot5::CalibrationScreen screen =
          down ? robot5::CalibrationScreen{"ARM POSE 1/2", "ARM DOWN", "LET YOUR ARM HANG", ""}
               : robot5::CalibrationScreen{"ARM POSE 2/2", "ARM UP", "RAISE ARM TO DRIVE", ""};
      std::snprintf(screen.footer, sizeof(screen.footer), "%s",
                    !imu_gate.Fresh(now) ? "WAITING FOR IMU" : capturing ? "HOLD STILL" : "PRESS A TO RECORD");
      calibration_display.Update(screen);
      return;
    }
    if (model_ok && output.state == EMG_STATE_DRIVING && !imu_gate.AllowsDrive(now)) {
      calibration_display.Update({"MOTORS OFF", "ARM LOCK", "RAISE YOUR ARM",
                                  ""});
      return;
    }
  }
  calibration_display.Update(robot5::MakeCalibrationScreen(output, input.Fresh(time_us_32()), model_ok));
}
const char* ImuStageName() {
  using Stage = robot5::ImuGate::Stage;
  switch (imu_gate.stage()) {
    case Stage::kWaitDown: return "RECORD_ARM_DOWN";
    case Stage::kCaptureDown: return "HOLD_ARM_DOWN";
    case Stage::kWaitRaised: return "RECORD_ARM_RAISED";
    case Stage::kCaptureRaised: return "HOLD_ARM_RAISED";
    case Stage::kReady: return "POSES_READY";
  }
  return "UNKNOWN";
}
void ShowCalibration() {
  RefreshScreen();
  if constexpr (kImuInterlock) {
    if (!imu_gate.ready()) {
      if (stdio_usb_connected()) printf("imu_calibration,%s\n", ImuStageName());
      return;
    }
  }
  if (stdio_usb_connected()) printf("calibration,%s,%s\n", output.oled_line1, output.oled_line2);
}
void ApplyImuPermission(uint32_t now) {
  if (imu_gate.AllowsDrive(now)) {
    motor_imu_us = imu_gate.last_sample_us();
  } else {
    pending_drive.ready = false;
    control.Stop();
    if (motors.mode() != emg_stream::DriveMode::kStopped) Drive(emg_stream::DriveMode::kStopped);
  }
}
void ProcessImuByte(emg_stream::RxByte byte) {
  robot5::ImuSample sample{};
  const auto event = imu_input.Push(byte.value, sample);
  if (event == robot5::ImuInput::Event::kNone) return;
  const uint32_t now = time_us_32();
  const auto previous_stage = imu_gate.stage();
  const bool previously_allowed = imu_gate.AllowsDrive(now);
  const bool expired_before_packet = imu_gate.PredatesExpiry(byte.received_us, now);
  imu_gate.Tick(now);
  if (event == robot5::ImuInput::Event::kInvalid ||
      now - byte.received_us >= robot5::ImuGate::kStaleUs || expired_before_packet) {
    ++imu_invalid;
    imu_gate.Inhibit();
  } else {
    ++imu_samples;
    imu_gate.Observe(sample, byte.received_us);
  }
  ApplyImuPermission(now);
  if (imu_gate.stage() != previous_stage) ShowCalibration();
  else if (imu_gate.AllowsDrive(now) != previously_allowed) RefreshScreen();
}
void Stop(const char* reason) {
  pending_drive.ready = false;
  control.Stop(); Drive(emg_stream::DriveMode::kStopped);
  emg_reset_stream(&output);
  if (stdio_usb_connected()) printf("event,%s,STOP\n", reason);
  if (output.state != EMG_STATE_DRIVING) ShowCalibration();
}
void Reset(const char* reason) {
  if constexpr (kImuInterlock) {
    imu_input.Resync();
    imu_gate.Inhibit();
  }
  input.Resync(); Stop(reason);
}
void RxInterrupt() {
  while (uart_is_readable(uart0)) {
    const uint32_t raw = uart_get_hw(uart0)->dr;
    ++rx_bytes;
    if (raw & (UART_UARTDR_OE_BITS | UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS | UART_UARTDR_FE_BITS)) {
      ++uart_errors; rx_fault = true; uart_get_hw(uart0)->rsr = 0;
    } else if (!rx_fault && !rx_queue.Push({time_us_32(), static_cast<uint8_t>(raw)})) {
      ++rx_overflows; rx_fault = true;
    }
  }
}
bool Pop(emg_stream::RxByte* byte, bool* fault) {
  const uint32_t saved = save_and_disable_interrupts();
  *fault = rx_fault;
  if (*fault) { rx_queue.Clear(); rx_fault = false; }
  const bool present = rx_queue.Pop(byte);
  restore_interrupts(saved);
  return present;
}
void ClearQueue() {
  const uint32_t saved = save_and_disable_interrupts();
  rx_queue.Clear(); rx_fault = false;
  restore_interrupts(saved);
}
void Command(bool stop) {
  if (!model_ok) return;
  pending_drive.ready = false;
  control.Stop(); Drive(emg_stream::DriveMode::kStopped);
  ClearQueue();
  input.Resync();
  if constexpr (kImuInterlock) {
    imu_input.Resync();
    if (stop) imu_gate.CancelCapture();
    else imu_gate.Inhibit();
    if (!stop && !imu_gate.ready()) {
      imu_gate.BeginCapture(time_us_32());
      ShowCalibration();
      return;
    }
  }
  // Avoid treating the first valid sample of a new session as an interruption.
  emg_reset_stream(&output);
  if (stop) emg_restart_calibration(&output);
  else emg_on_button_a(&output);
  ShowCalibration();
}
void LogPrediction(uint32_t elapsed, uint32_t sequence) {
  if (!stdio_usb_connected()) return;
  const auto label = output.predicted_class;
  printf("prediction,%lu,%lu,%lu,%s,%.4f,%.3f,%s,%s,%lu",
         static_cast<unsigned long>(predictions),
         static_cast<unsigned long>(to_ms_since_boot(get_absolute_time())),
         static_cast<unsigned long>(sequence), robot5::kLabels[label],
         static_cast<double>(output.probabilities[label]),
         static_cast<double>(output.activity_rms),
         robot5::kLabels[output.command], robot5::kLabels[control.command()],
         static_cast<unsigned long>(elapsed));
  for (int c = 0; c < robot5::kClasses; ++c) printf(",%.4f", static_cast<double>(output.probabilities[c]));
  printf("\n");
}
void ApplyPendingDrive(uint32_t now) {
  if (!pending_drive.ready) return;
  if (rx_fault || motor_cutoff || now - pending_drive.received_us >= emg_stream::kStaleUs) {
    pending_drive.ready = false;
    return;
  }
  auto next_control = control;
  const auto mode = next_control.Update(output, pending_drive.received_us);
  // Drive atomically checks that no received UART bytes remain unprocessed
  // before applying PWM. A queued arm-down frame can revoke this decision.
  if (!Drive(mode, pending_drive.received_us, next_control.forward_power())) return;
  control = next_control;
  pending_drive.ready = false;
  ++predictions;
  LogPrediction(pending_drive.elapsed_us, pending_drive.sequence);
}
}

int main() {
  motors.Init(EMG_ENABLE_MOTORS); stdio_init_all();
  const auto spec = emg_robot5_model_spec();
  const bool timer_ok = add_repeating_timer_ms(-10, MotorTimer, nullptr, &motor_timer);
  model_ok = timer_ok && spec.num_classes == robot5::kClasses && emg_init(&spec, &output);
  if (model_ok && EMG_PRETRAINED_DRIVE) model_ok = emg_start_pretrained(&output);
  calibration_display.Init();
  RefreshScreen();
  gpio_init(kButtonA); gpio_set_dir(kButtonA, GPIO_IN); gpio_pull_up(kButtonA);
  gpio_set_function(28, GPIO_FUNC_UART); gpio_set_function(29, GPIO_FUNC_UART); gpio_pull_up(29);
  uart_init(uart0, kBaud); uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_hw_flow(uart0, false, false); uart_set_fifo_enabled(uart0, true);
  irq_set_exclusive_handler(UART0_IRQ, RxInterrupt);
  irq_set_enabled(UART0_IRQ, true); uart_set_irq_enables(uart0, true, false);
  bool usb_before = false, button_raw = false, button_pressed = false;
  uint32_t button_change = 0, last_status = time_us_32(), previous_bytes = 0, old_bytes = 0, overruns = 0;
  while (true) {
    if (TakeMotorCutoff()) Reset("motor_timeout");
    bool usb = stdio_usb_connected();
    if (usb && !usb_before) {
      printf("emg_robot5_v1,input=UART0_GP29,format=ASCII,baud=%u,mode=RAW,hz=200,window=%d,stride=%d,classes=5,motors=%s,model=%s,arena=%u\n",
             kBaud, EMG_WINDOW_SAMPLES, EMG_LIVE_STRIDE,
             EMG_ENABLE_MOTORS ? "ENABLED" : "OFF", model_ok ? "OK" : "FAILED",
             static_cast<unsigned>(emg_arena_used_bytes()));
      printf("model_variant,robot5,source=new-model,d517d32\n");
      printf("input_policy,ignore_non_emg_and_counter_gaps,preview=pretrained\n");
      if constexpr (kImuInterlock) {
        printf("imu_interlock,arm_down_then_raised,press_A_for_each_pose\n");
      }
      if (output.pretrained_drive) printf("motor_policy,drive=pretrained,calibration=skipped\n");
      else if (EMG_ENABLE_MOTORS) printf("motor_policy,drive=calibrated\n");
      printf("controls,a=record_next_or_recalibrate,s=stop_and_restart_calibration,button_A=record_next\n");
      printf("prediction_header,number,uptime_ms,last_sample,label,confidence,activity,action,stable_action,inference_us,p_STOP,p_FWD,p_REV,p_LEFT,p_RIGHT\n");
      if (output.state != EMG_STATE_DRIVING) ShowCalibration();
    }
    usb_before = usb;
    // USB commands work with a serial terminal; the Python logger also relays stdin.
    for (int n = 0; n < 32; ++n) {
      int ch = getchar_timeout_us(0);
      if (ch == PICO_ERROR_TIMEOUT) break;
      if (ch == 'a' || ch == 'A') Command(false);
      if (ch == 's' || ch == 'S') Command(true);
    }
    uint32_t now = time_us_32();
    const bool pressed = !gpio_get(kButtonA);
    if (pressed != button_raw) { button_raw = pressed; button_change = now; }
    if (button_pressed != button_raw && static_cast<uint32_t>(now - button_change) >= 30000) {
      button_pressed = button_raw;
      if (button_pressed) Command(false);
    }
    for (unsigned n = 0; n < 2048; ++n) {
      emg_stream::RxByte byte{}; bool fault = false;
      const bool present = Pop(&byte, &fault);
      if (fault) Reset("uart_loss");
      if (!present) break;
      if (static_cast<uint32_t>(time_us_32() - byte.received_us) >= emg_stream::kStaleUs) {
        ++old_bytes; ClearQueue(); Reset("old_bytes"); break;
      }
      if (input.Tick(byte.received_us)) Stop("stale");
      if constexpr (kImuInterlock) ProcessImuByte(byte);
      input.Push(byte.value, byte.received_us);
      int8_t sample[1][8];
      if (!model_ok || !input.TakeWindow(sample)) continue;
      if constexpr (kImuInterlock) {
        if (!imu_gate.ready()) continue;
      }
      const uint32_t start = time_us_32();
      const bool updated = emg_on_sample_with_preview(sample[0], &output);
      const uint32_t elapsed = time_us_32() - start;
      if (!updated) continue;
      if (output.inference_failed) { Reset("inference_failed"); continue; }
      if (output.prediction_valid) {
        if (elapsed >= EMG_LIVE_STRIDE * 5000) ++overruns;
        if (output.state == EMG_STATE_DRIVING) {
          if (rx_fault || motor_cutoff || !input.Fresh(time_us_32())) {
            Reset("result_expired"); continue;
          }
          if constexpr (kImuInterlock) {
            const uint32_t now = time_us_32();
            if (imu_gate.AllowsDrive(now)) {
              pending_drive = {byte.received_us, elapsed, input.last_sequence(), true};
              continue;
            }
            ApplyImuPermission(now);
          } else {
            const auto mode = control.Update(output, byte.received_us);
            if (!Drive(mode, byte.received_us, control.forward_power())) {
              Reset("result_expired"); continue;
            }
          }
        }
        ++predictions; LogPrediction(elapsed, input.last_sequence());
      } else {
        control.Stop(); Drive(emg_stream::DriveMode::kStopped); ShowCalibration();
        if (output.state == EMG_STATE_FITTING) {
          // Show the fitting screen before the blocking alignment and LDA pass.
          const bool calibrated = emg_finish_calibration(&output);
          ClearQueue();
          Reset(calibrated ? "calibration_complete" : "calibration_failed");
          RefreshScreen();
        }
      }
    }
    now = time_us_32();
    if constexpr (kImuInterlock) {
      const auto previous_stage = imu_gate.stage();
      imu_gate.Tick(now);
      ApplyImuPermission(now);
      ApplyPendingDrive(now);
      if (imu_gate.stage() != previous_stage) ShowCalibration();
    }
    if (input.Tick(now)) Stop("stale");
    if (control.Tick(now)) Reset("prediction_timeout");
    const uint32_t interval = now - last_status;
    if (interval >= 1000000) {
      last_status = now;
      RefreshScreen();
      const uint32_t bytes = rx_bytes;
      const char* state = !model_ok ? "MODEL_FAILED" : !input.Fresh(now) ? "WAITING" :
          output.state == EMG_STATE_DRIVING ? "RUNNING" :
          output.state == EMG_STATE_RECORDING ? "CALIBRATING" : "PREVIEW";
      if (usb) printf("status,state=%s,calibration_state=%d,bytes=%lu,bytes_s=%.1f,samples=%lu,predictions=%lu,ignored_frames=%lu,rx_overflows=%lu,uart_errors=%lu,old_bytes=%lu,overruns=%lu,drive_mode=%s,duty_pct=%.1f\n",
          state,
          static_cast<int>(output.state), static_cast<unsigned long>(bytes),
          (bytes - previous_bytes) * 1000000.0 / interval,
          static_cast<unsigned long>(input.stats().samples), static_cast<unsigned long>(predictions),
          static_cast<unsigned long>(input.stats().ignored),
          static_cast<unsigned long>(rx_overflows), static_cast<unsigned long>(uart_errors),
          static_cast<unsigned long>(old_bytes), static_cast<unsigned long>(overruns),
          emg_stream::DriveModeName(motors.mode()), 100.0 * motors.duty());
      if constexpr (kImuInterlock) {
        if (usb) printf("imu,status=%s,armed=%d,fresh=%d,frames=%lu,invalid=%lu\n",
            ImuStageName(), imu_gate.AllowsDrive(now), imu_gate.Fresh(now),
            static_cast<unsigned long>(imu_samples), static_cast<unsigned long>(imu_invalid));
      }
      previous_bytes = bytes;
    }
    tight_loop_contents();
  }
}
