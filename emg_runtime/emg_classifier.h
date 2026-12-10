/* SPDX-License-Identifier: Apache-2.0
 *
 * emg_classifier.h — Minimalist RP2040 Myo EMG runtime:
 *   TFLite Micro int8 backbone + Button-A 3s/motion calibration (D16 align + <15ms Shrinkage-LDA).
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
#define EMG_EMBED_DIM      96
#define EMG_HEAD_HIDDEN    48
#define EMG_MAX_CLASSES    7

typedef enum {
  EMG_STATE_WAIT_START = 0,       /* Booted: motors STOP, waiting for Button A */
  EMG_STATE_RECORDING = 1,        /* Recording 3.0 s for current motion */
  EMG_STATE_WAIT_NEXT_MOTION = 2, /* Prompting next motion, waiting for Button A */
  EMG_STATE_DRIVING = 3           /* Live 20 Hz classification */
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
  EmgBeep beep;
  char oled_line1[22];   /* 21-char max for Pololu 3pi+ OLED */
  char oled_line2[22];
} EmgOutput;

/* Initialize TFLite Micro interpreter and enter forced-calibration boot state. */
bool emg_init(const EmgModelSpec* model, EmgOutput* initial_ui);

/* Call when Pololu Button A is pressed (starts 3s recording or restarts calibration). */
void emg_on_button_a(EmgOutput* out);

/* Feed one 200 Hz 8-channel int8 EMG sample. Returns true when `out` is updated. */
bool emg_on_sample(const int8_t sample[EMG_CHANNELS], EmgOutput* out);

/* Optional diagnostic: bytes used in the static TFLM tensor arena. */
size_t emg_arena_used_bytes(void);

#ifdef __cplusplus
}
#endif

#endif /* EMG_CLASSIFIER_H_ */
