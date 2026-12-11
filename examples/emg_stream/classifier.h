#ifndef EMG_STREAM_CLASSIFIER_H_
#define EMG_STREAM_CLASSIFIER_H_
#include "emg_actions.h"
#include "stream.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"

namespace emg_stream {
struct Prediction {
  int8_t scores[kEmgClassCount];
  float probabilities[kEmgClassCount];
  int best_class = 0, action = 0, stable_action = 0;
  float confidence = 0, activity = 0;
};
class Classifier {
 public:
  Classifier() = default;
  Classifier(const Classifier&) = delete;
  Classifier& operator=(const Classifier&) = delete;
  ~Classifier() { if (interpreter_) interpreter_->~MicroInterpreter(); }
  bool Init();
  bool Predict(const int8_t (&window)[kEmgWindowSamples][8], Prediction* result);
  void ResetDecision() { stability_.Reset(); }
  size_t arena_used_bytes() const { return interpreter_ ? interpreter_->arena_used_bytes() : 0; }
 private:
  alignas(16) uint8_t arena_[32 * 1024] = {};
  tflite::MicroMutableOpResolver<2> resolver_;
  alignas(tflite::MicroInterpreter) uint8_t storage_[sizeof(tflite::MicroInterpreter)];
  tflite::MicroInterpreter* interpreter_ = nullptr;
  bool initialized_ = false;
  StabilityFilter stability_;
};
}  // namespace emg_stream
#endif
