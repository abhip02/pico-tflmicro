#ifndef ROBOT5_CALIBRATION_SCREEN_H_
#define ROBOT5_CALIBRATION_SCREEN_H_

#include "emg_classifier.h"

namespace robot5 {
struct CalibrationScreen {
  char title[22];
  char pose[11];
  char hint[22];
  char footer[22];
};

CalibrationScreen MakeCalibrationScreen(const EmgOutput& output, bool emg_ready, bool model_ok);

class CalibrationDisplay {
 public:
  void Init();
  void Update(const CalibrationScreen& screen);

 private:
  CalibrationScreen previous_{};
};
}  // namespace robot5
#endif
