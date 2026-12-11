#include <cstdio>
#include <fstream>
#include <iostream>
#include "classifier.h"
#include "ascii_stream.h"
namespace { emg_stream::Classifier classifier; }
template <typename InputStream>
int Replay(std::istream& input, uint32_t byte_us) {
  InputStream stream;
  uint32_t generation = 0, now = 0, predictions = 0;
  char byte;
  int8_t window[kEmgWindowSamples][8];
  std::printf("last_sample,label,confidence,activity,action,stable_action");
  for (int i = 0; i < kEmgClassCount; ++i) std::printf(",score_%s", kEmgLabels[i]);
  std::puts("");
  while (input.get(byte)) {
    // Simulated UART byte arrival; not a real-time throughput benchmark.
    now += byte_us; stream.Push(static_cast<uint8_t>(byte), now);
    if (generation != stream.generation()) { classifier.ResetDecision(); generation = stream.generation(); }
    if (!stream.TakeWindow(window)) continue;
    emg_stream::Prediction result;
    if (!classifier.Predict(window, &result)) return 1;
    ++predictions;
    std::printf("%u,%s,%.4f,%.3f,%s,%s", stream.last_sequence(), kEmgLabels[result.best_class],
                result.confidence, result.activity, kEmgActionNames[result.action], kEmgActionNames[result.stable_action]);
    for (int i = 0; i < kEmgClassCount; ++i) std::printf(",%d", result.scores[i]);
    std::puts("");
  }
  const auto& stats = stream.stats();
  std::fprintf(stderr, "packets=%u samples=%u predictions=%u invalid=%u gaps=%u arena=%zu (host)\n",
               stats.packets, stats.samples, predictions, stats.invalid,
               stats.gaps, classifier.arena_used_bytes());
  return predictions ? 0 : 1;
}
int main(int argc, char** argv) {
  const bool ascii = argc == 3 && std::string(argv[1]) == "--ascii";
  if (argc != 2 && !ascii) {
    std::fprintf(stderr, "Usage: %s [--ascii] input-file (or - for stdin)\n", argv[0]); return 1;
  }
  const char* path = argv[ascii ? 2 : 1];
  std::ifstream file;
  std::istream* input = &std::cin;
  if (std::string(path) != "-") {
    file.open(path, std::ios::binary); input = &file;
    if (!file) { std::perror(path); return 1; }
  }
  if (!classifier.Init()) return 1;
  return ascii ? Replay<emg_stream::AsciiWindowStream<kEmgWindowSamples, kEmgStrideSamples>>(*input, 44)
               : Replay<emg_stream::WindowStream<kEmgWindowSamples, kEmgStrideSamples>>(*input, 87);
}
