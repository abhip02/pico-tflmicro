/* SPDX-License-Identifier: Apache-2.0
 *
 * emg_classifier.h — Minimalist RP2040 Myo EMG runtime:
 *   TFLite Micro int8 backbone + Button-A 3s/motion calibration (alignment + Shrinkage-LDA).
 */

#ifndef EMG_CLASSIFIER_H_
#define EMG_CLASSIFIER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMG_CHANNELS       8
#define EMG_WINDOW_SAMPLES 52
#define EMG_LIVE_STRIDE     15
#define EMG_EMBED_DIM      96
#define EMG_HEAD_HIDDEN    48
#define EMG_MAX_CLASSES    7

typedef enum {
  EMG_STATE_WAIT_START = 0,       /* Booted: motors STOP, waiting for Button A */
  EMG_STATE_RECORDING = 1,        /* Recording 3.0 s for current motion */
  EMG_STATE_WAIT_NEXT_MOTION = 2, /* Prompting next motion, waiting for Button A */
  EMG_STATE_DRIVING = 3,          /* Live classification */
  EMG_STATE_FITTING = 4           /* Recorded all poses, ready to fit calibration */
} EmgState;

typedef enum {
  EMG_BEEP_NONE = 0,
  EMG_BEEP_START = 1,   /* Start holding gesture */
  EMG_BEEP_DONE = 2,    /* 3.0 s done, relax */
  EMG_BEEP_READY = 3    /* Calibration complete, ready to drive */
} EmgBeep;

/* Model descriptor provided by emg_robot5_model_data.h or emg_full7_model_data.h */
typedef struct {
  int num_classes;
  const char* const* class_names;
  const unsigned char* tflite_data;
  unsigned int tflite_len;
  const float* head0_weight;  /* [48][96] */
  const float* head0_bias;    /* [48] */
  const float* head3_weight;  /* [num_classes][48] */
  const float* head3_bias;    /* [num_classes] */
} EmgModelSpec;

/* Output emitted on Button A or every 50 ms / 100 ms update */
typedef struct {
  EmgState state;
  uint8_t command;       /* Always 0 (STOP) unless state == EMG_STATE_DRIVING */
  uint8_t predicted_class;
  bool pretrained_drive;
  uint8_t calibration_motion;
  uint16_t samples_remaining;
  bool prediction_valid;
  bool inference_failed;
  bool fist_intensity_valid;
  float activity_rms;    /* RMS across all DC-centered samples and channels. */
  float fist_intensity;  /* Calibrated STOP-to-FIST amplitude, clamped to [0, 1]. */
  uint8_t num_classes;
  float probabilities[EMG_MAX_CLASSES]; /* Softmax of the head logits. */
  EmgBeep beep;
  char oled_line1[22];   /* 21-char max for Pololu 3pi+ OLED */
  char oled_line2[22];
} EmgOutput;

/* Initialize TFLite Micro interpreter and enter forced-calibration boot state. */
bool emg_init(const EmgModelSpec* model, EmgOutput* initial_ui);

/* Drive using the exported head and the default orientation, without calibration. */
bool emg_start_pretrained(EmgOutput* out);

/* Call when Pololu Button A is pressed (starts 3s recording or restarts calibration). */
void emg_on_button_a(EmgOutput* out);

/* Feed one 200 Hz 8-channel int8 EMG sample. Returns true when `out` is updated. */
bool emg_on_sample(const int8_t sample[EMG_CHANNELS], EmgOutput* out);

/* Also emit pretrained scores while waiting for calibration, with command STOP. */
bool emg_on_sample_with_preview(const int8_t sample[EMG_CHANNELS], EmgOutput* out);

/* Finish fitting after the firmware has displayed the fitting screen. */
bool emg_finish_calibration(EmgOutput* out);

/* Discard the rolling window; abort and discard an interrupted calibration trial.
 * Completed calibration is kept, but movement requires a fresh full window. */
void emg_reset_stream(EmgOutput* out);

/* STOP and return to the first calibration prompt. */
void emg_restart_calibration(EmgOutput* out);

/* Optional diagnostic: bytes used in the static TFLM tensor arena. */
size_t emg_arena_used_bytes(void);

#ifdef __cplusplus
}
#endif

#endif /* EMG_CLASSIFIER_H_ */
