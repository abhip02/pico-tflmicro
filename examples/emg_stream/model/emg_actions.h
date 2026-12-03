#ifndef EMG_ACTIONS_H_
#define EMG_ACTIONS_H_
#include "emg_preprocessing.h"
#include "emg_labels.h"

// Provisional thresholds; see metadata.json for rest-validation status.
constexpr float kEmgMinConfidence = 8.000000000e-01f;
constexpr float kEmgMinActivityRms = 5.003498687e+00f;
constexpr int kEmgActionCount = 4;
constexpr const char* kEmgActionNames[] = {"NO_ACTION", "FIST", "WRIST_EXTENSION", "WRIST_FLEXION"};
constexpr int kEmgClassToAction[] = {1, 2, 3};
inline int EmgSelectAction(const int8_t* scores, float output_scale, int output_zero_point,
                           const float features[emg::kFeatureCount]) {
  const float activity = emg::ActivityRms(features, kEmgMode);
  if (!std::isfinite(activity) || activity < kEmgMinActivityRms ||
      !std::isfinite(output_scale) || output_scale <= 0.0f) return 0;
  int best = 0;
  for (int i = 1; i < kEmgClassCount; ++i) if (scores[i] > scores[best]) best = i;
  const float confidence = (scores[best] - output_zero_point) * output_scale;
  return confidence < kEmgMinConfidence ? 0 : kEmgClassToAction[best];
}
#endif
