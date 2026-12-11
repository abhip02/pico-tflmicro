# Optional session-specific model. Never overwrite the normal model exports.
set(EMG_CALIBRATION_MODEL_DIR "" CACHE PATH "Model export for guided calibration")
option(EMG_CALIBRATION_DRIVE "Enable gesture driving in calibration firmware" OFF)
if(TFLM_BUILD_HOST)
  add_executable(emg_calibration_control_test test_calibration_control.cpp)
  add_test(NAME emg_calibration_control COMMAND emg_calibration_control_test)
endif()
if(EMG_CALIBRATION_MODEL_DIR)
  foreach(name emg_model_data.cpp emg_model_data.h emg_model_int8.tflite
               emg_preprocessing.h emg_labels.h emg_actions.h verification.csv)
    if(NOT EXISTS "${EMG_CALIBRATION_MODEL_DIR}/${name}")
      message(FATAL_ERROR "Incomplete calibration export: missing ${name}")
    endif()
  endforeach()
  add_emg_classifier(emg_calibration_classifier "${EMG_CALIBRATION_MODEL_DIR}")
  if(TFLM_BUILD_HOST)
    add_executable(emg_calibration_check calibration_check.cpp)
    target_link_libraries(emg_calibration_check PRIVATE emg_calibration_classifier)
  else()
    file(SHA256 "${EMG_CALIBRATION_MODEL_DIR}/emg_model_int8.tflite" emg_calibration_hash)
    add_executable(emg_calibration main.cpp drive.cpp)
    target_link_libraries(emg_calibration PRIVATE emg_calibration_classifier
      hardware_uart hardware_irq hardware_pwm pico_stdlib)
    target_compile_definitions(emg_calibration PRIVATE EMG_INPUT_ASCII=1 EMG_CALIBRATION_USB=1
      EMG_ENABLE_MOTORS=$<BOOL:${EMG_CALIBRATION_DRIVE}>
      EMG_MODEL_SHA256="${emg_calibration_hash}"
      PICO_STDIO_USB_STDOUT_TIMEOUT_US=1000 PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=0
      PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=1)
    pico_enable_stdio_usb(emg_calibration 1)
    pico_enable_stdio_uart(emg_calibration 0)
    pico_add_extra_outputs(emg_calibration)
  endif()
endif()
