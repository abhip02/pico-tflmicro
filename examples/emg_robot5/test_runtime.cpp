#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "emg_classifier.h"
#include "emg_robot5_model_data.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void Sample(int index, int motion, int8_t sample[8]) {
  for (int c = 0; c < 8; ++c)
    sample[c] = static_cast<int8_t>(((index * (c + 3) + motion * 17) % (12 + motion * 13)) - (6 + motion * 6));
}
int main() {
  auto spec = emg_robot5_model_spec();
  CHECK(spec.num_classes == 5);
  CHECK(strcmp(spec.class_names[2], "OPEN (REV)") == 0);
  EmgOutput out{};
  CHECK(emg_init(&spec, &out));
  CHECK(out.state == EMG_STATE_WAIT_START && out.command == 0);
  printf("robot5 arena=%zu\n", emg_arena_used_bytes());
  int8_t sample[8]{};
  for (int i = 0; i < 80; ++i) CHECK(!emg_on_sample(sample, &out));
  // An interrupted recording must not count its partial data as a whole class.
  emg_on_button_a(&out);
  for (int i = 0; i < 100; ++i) emg_on_sample(sample, &out);
  emg_reset_stream(&out);
  CHECK(out.state == EMG_STATE_WAIT_START && out.command == 0);
  for (int motion = 0; motion < 5; ++motion) {
    emg_on_button_a(&out);
    CHECK(out.state == EMG_STATE_RECORDING && out.command == 0);
    for (int i = 0; i < 600; ++i) {
      Sample(i, motion, sample);
      emg_on_sample_with_preview(sample, &out);
      CHECK(out.command == 0);
      CHECK(!out.inference_failed);
    }
    CHECK(out.state == (motion == 4 ? EMG_STATE_FITTING : EMG_STATE_WAIT_NEXT_MOTION));
    CHECK(out.command == 0);
  }
  CHECK(emg_finish_calibration(&out));
  CHECK(out.state == EMG_STATE_DRIVING && out.beep == EMG_BEEP_READY);
  emg_reset_stream(&out);
  CHECK(out.state == EMG_STATE_DRIVING && !out.prediction_valid && out.command == 0);
  for (int i = 0; i < 51; ++i) CHECK(!emg_on_sample(sample, &out));
  CHECK(emg_on_sample(sample, &out));
  CHECK(out.prediction_valid && out.num_classes == 5 && out.command < 5);
  float total = 0;
  int best = 0;
  for (int i = 0; i < 5; ++i) {
    CHECK(std::isfinite(out.probabilities[i]));
    CHECK(out.probabilities[i] >= 0 && out.probabilities[i] <= 1);
    total += out.probabilities[i];
    if (out.probabilities[i] > out.probabilities[best]) best = i;
  }
  CHECK(std::fabs(total - 1) < 1e-5f && out.command == best);
  CHECK(out.fist_intensity_valid);
  auto predict_amplitude = [&](int amplitude) {
    emg_reset_stream(&out);
    for (int i = 0; i < EMG_WINDOW_SAMPLES; ++i) {
      for (int8_t& channel : sample) channel = 10 + (i % 2 ? amplitude : -amplitude);
      emg_on_sample_with_preview(sample, &out);
    }
    CHECK(out.prediction_valid && out.fist_intensity_valid);
    CHECK(std::fabs(out.activity_rms - amplitude) < .01f);
    return out.fist_intensity;
  };
  CHECK(predict_amplitude(0) == 0);
  const float medium = predict_amplitude(5);
  CHECK(medium > 0 && medium < 1);
  CHECK(predict_amplitude(24) == 1);
  emg_on_button_a(&out);
  CHECK(out.state == EMG_STATE_WAIT_START && out.command == 0 && !out.prediction_valid);
  // Invalid descriptors must not leave a previously initialized runtime driving.
  auto invalid = spec;
  invalid.num_classes = EMG_MAX_CLASSES + 1;
  CHECK(!emg_init(&invalid, &out));
  CHECK(!emg_on_sample(sample, &out));
  CHECK(out.command == 0);
  invalid = spec; invalid.head3_weight = nullptr;
  CHECK(!emg_init(&invalid, &out));
  invalid = spec; invalid.tflite_len = 16;
  CHECK(!emg_init(&invalid, &out));
  CHECK(emg_init(&spec, &out));
  CHECK(out.state == EMG_STATE_WAIT_START);
  for (int i = 0; i < 51; ++i) {
    Sample(i, 1, sample);
    CHECK(!emg_on_sample_with_preview(sample, &out));
  }
  Sample(51, 1, sample);
  CHECK(emg_on_sample_with_preview(sample, &out));
  CHECK(out.prediction_valid && out.num_classes == 5);
  CHECK(out.state == EMG_STATE_WAIT_START && out.command == 0 && out.predicted_class < 5);
  total = 0;
  for (int i = 0; i < 5; ++i) {
    CHECK(std::isfinite(out.probabilities[i]) && out.probabilities[i] >= 0);
    total += out.probabilities[i];
  }
  CHECK(std::fabs(total - 1) < 1e-5f);
  // Bias the exported head so a pretrained prediction has a known motor command.
  const float biases[5] = {0, 1000, 0, 0, 0};
  spec.head3_bias = biases;
  CHECK(emg_init(&spec, &out));
  CHECK(emg_start_pretrained(&out));
  CHECK(out.state == EMG_STATE_DRIVING && out.pretrained_drive && out.command == 0);
  for (int i = 0; i < EMG_WINDOW_SAMPLES - 1; ++i)
    CHECK(!emg_on_sample_with_preview(sample, &out));
  CHECK(emg_on_sample_with_preview(sample, &out));
  CHECK(out.prediction_valid && out.predicted_class == 1 && out.command == 1);
  for (int i = 0; i < EMG_LIVE_STRIDE - 1; ++i)
    CHECK(!emg_on_sample_with_preview(sample, &out));
  CHECK(emg_on_sample_with_preview(sample, &out));
  emg_restart_calibration(&out);
  CHECK(out.state == EMG_STATE_WAIT_START && !out.pretrained_drive && out.command == 0);
  puts("robot5 five-output runtime and calibration checks passed");
}
