// Compare a session's exported reference vectors with the exact robot classifier.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "classifier.h"

namespace { emg_stream::Classifier classifier; }
int main(int argc, char** argv) {
  if (argc != 2 || !classifier.Init() || kEmgClassCount != 4) return 1;
  std::ifstream csv(argv[1]);
  std::string line;
  if (!std::getline(csv, line)) return 1;
  std::ostringstream header;
  for (int s = 0; s < kEmgWindowSamples; ++s)
    for (int c = 0; c < 8; ++c) header << "sample" << s << "_ch" << c << ',';
  for (int c = 0; c < kEmgClassCount; ++c)
    header << "score_" << kEmgLabels[c] << (c + 1 == kEmgClassCount ? "" : ",");
  if (!line.empty() && line.back() == '\r') line.pop_back();
  if (line != header.str()) return 1;
  int rows = 0, max_error = 0;
  while (std::getline(csv, line)) {
    std::istringstream row(line);
    std::string cell;
    std::vector<int> values;
    while (std::getline(row, cell, ',')) {
      std::istringstream number(cell);
      int value;
      if (!(number >> value) || !(number >> std::ws).eof() || value < -128 || value > 127) return 1;
      values.push_back(value);
    }
    if (values.size() != kEmgWindowSamples * 8 + kEmgClassCount) return 1;
    int8_t window[kEmgWindowSamples][8];
    for (int s = 0; s < kEmgWindowSamples; ++s)
      for (int c = 0; c < 8; ++c) window[s][c] = values[s * 8 + c];
    classifier.ResetDecision();
    emg_stream::Prediction prediction;
    if (!classifier.Predict(window, &prediction)) return 1;
    for (int c = 0; c < kEmgClassCount; ++c)
      max_error = std::max(max_error,
          std::abs(static_cast<int>(prediction.scores[c]) - values[kEmgWindowSamples * 8 + c]));
    ++rows;
  }
  if (!rows || max_error > 2) {
    std::fprintf(stderr, "Calibration verification failed: rows=%d max_error=%d\n", rows, max_error);
    return 1;
  }
  std::printf("Verified %d windows, max int8 difference=%d, host arena=%zu\n",
              rows, max_error, classifier.arena_used_bytes());
}
