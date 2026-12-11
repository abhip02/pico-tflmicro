#include "classifier.h"
#include <new>
#include "emg_model_data.h"
#include "tensorflow/lite/schema/schema_generated.h"

static_assert(kEmgMode == emg::Mode::kRaw, "Streaming firmware requires confirmed RAW weights");
namespace emg_stream {
namespace {
constexpr int kModelFeatureCount = emg::kFeatureCount * (1 + kEmgTemporalBins);
constexpr int kBinDivisor = kEmgTemporalBins ? kEmgTemporalBins : 1;
constexpr int kSamplesPerBin = kEmgWindowSamples / kBinDivisor;
static_assert(kEmgWindowSamples % kBinDivisor == 0, "Window must divide evenly into bins");
bool Shape(const TfLiteTensor* t, int width) {
  return t && t->type == kTfLiteInt8 && t->dims && t->dims->size == 2 &&
         t->dims->data[0] == 1 && t->dims->data[1] == width &&
         std::isfinite(t->params.scale) && t->params.scale > 0;
}
}
bool Classifier::Init() {
  if (interpreter_) return initialized_;
  flatbuffers::Verifier verifier(g_emg_model_data, g_emg_model_data_len);
  if (!tflite::VerifyModelBuffer(verifier)) return false;
  const auto* model = tflite::GetModel(g_emg_model_data);
  if (model->version() != TFLITE_SCHEMA_VERSION ||
      resolver_.AddFullyConnected() != kTfLiteOk || resolver_.AddSoftmax() != kTfLiteOk) return false;
  interpreter_ = new (storage_) tflite::MicroInterpreter(model, resolver_, arena_, sizeof(arena_));
  initialized_ = interpreter_->AllocateTensors() == kTfLiteOk &&
      interpreter_->inputs_size() == 1 && interpreter_->outputs_size() == 1 &&
      Shape(interpreter_->input(0), kModelFeatureCount) && Shape(interpreter_->output(0), kEmgClassCount);
  return initialized_;
}
bool Classifier::Predict(const int8_t (&window)[kEmgWindowSamples][8], Prediction* r) {
  if (!initialized_) return false;
  float features[kModelFeatureCount];
  emg::ExtractFeatures(window, features, kEmgMode, kEmgWindowSamples);
  for (int bin = 0; bin < kEmgTemporalBins; ++bin) {
    emg::ExtractFeatures(window + bin * kSamplesPerBin,
                         features + (bin + 1) * emg::kFeatureCount, kEmgMode, kSamplesPerBin);
  }
  auto* input = interpreter_->input(0);
  if (!emg::QuantizeFeatures(features, input->params.scale, input->params.zero_point,
                             input->data.int8, kModelFeatureCount) ||
      interpreter_->Invoke() != kTfLiteOk) { ResetDecision(); return false; }
  const auto* output = interpreter_->output(0);
  memcpy(r->scores, output->data.int8, kEmgClassCount);
  r->best_class = 0;
  for (int i = 1; i < kEmgClassCount; ++i)
    if (r->scores[i] > r->scores[r->best_class]) r->best_class = i;
  for (int i = 0; i < kEmgClassCount; ++i)
    r->probabilities[i] = (r->scores[i] - output->params.zero_point) * output->params.scale;
  r->confidence = r->probabilities[r->best_class];
  r->activity = emg::ActivityRms(features, kEmgMode);
  r->action = EmgSelectAction(r->scores, output->params.scale, output->params.zero_point, features);
  r->stable_action = stability_.Update(r->action);
  return true;
}
}  // namespace emg_stream
