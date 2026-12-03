#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "classifier.h"
namespace { emg_stream::Classifier classifier; }
int main(int argc, char** argv) {
  if (argc != 2 || !classifier.Init()) return 1;
  std::ifstream csv(argv[1]); std::string line; std::getline(csv, line);
  int rows = 0, max_error = 0;
  while (std::getline(csv, line)) {
    std::istringstream row(line); std::string cell; std::vector<int> values;
    while (std::getline(row, cell, ',')) {
      std::istringstream number(cell); int v;
      if (!(number >> v) || !(number >> std::ws).eof() || v < -128 || v > 127) return 1;
      values.push_back(v);
    }
    if (values.size() != 320 + kEmgClassCount) return 1;
    emg_stream::Stream stream;
    for (int s = 0; s < 40; s += 2) {
      emg_stream::Packet p; p.stream_id = rows; p.sequence = s; p.source_us = s * 5000;
      for (int pair = 0; pair < 2; ++pair)
        for (int c = 0; c < 8; ++c) p.samples[pair][c] = values[(s + pair) * 8 + c];
      uint8_t bytes[emg_stream::kPacketBytes]; emg_stream::Encode(p, bytes);
      for (auto byte : bytes) stream.Push(byte, p.source_us);
    }
    int8_t window[40][8]; emg_stream::Prediction result;
    classifier.ResetDecision();
    if (!stream.TakeWindow(window) || !classifier.Predict(window, &result)) return 1;
    for (int c = 0; c < kEmgClassCount; ++c)
      max_error = std::max(max_error, std::abs(static_cast<int>(result.scores[c]) - values[320 + c]));
    ++rows;
  }
  if (!rows || max_error > 2) return 1;
  std::printf("%d recorded windows through packets -> buffer -> features -> embedded model; max error=%d; host arena=%zu\n",
              rows, max_error, classifier.arena_used_bytes());
}
