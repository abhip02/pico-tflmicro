#ifndef EMG_PREPROCESSING_H_
#define EMG_PREPROCESSING_H_
#include "emg_features.h"

constexpr emg::Mode kEmgMode = emg::Mode::kRaw;
using EmgSample = int8_t;
constexpr int kEmgWindowSamples = 40;
constexpr int kEmgStrideSamples = 10;
constexpr int kEmgTemporalBins = 0;
#endif
