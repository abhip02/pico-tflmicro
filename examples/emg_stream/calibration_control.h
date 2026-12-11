#ifndef EMG_CALIBRATION_CONTROL_H_
#define EMG_CALIBRATION_CONTROL_H_
#include <cstring>

namespace emg_stream {
// USB commands are independent of UART sample parsing. Oversized commands and
// raw lines discard through newline, so a suffix cannot become a valid message.
class CalibrationControl {
 public:
  bool capturing() const { return capturing_; }
  int Command(char ch) {
    if (ch == '\r') return 0;
    if (ch != '\n') {
      if (command_size_ < sizeof(command_) - 1) command_[command_size_++] = ch;
      else command_overflow_ = true;
      return 0;
    }
    command_[command_size_] = 0;
    int result = 0;
    if (!command_overflow_ && std::strcmp(command_, "CALIBRATE") == 0) {
      capturing_ = true; result = 1;
    } else if (!command_overflow_ && std::strcmp(command_, "INFER") == 0) {
      capturing_ = false; result = 2;
    }
    command_size_ = 0; command_overflow_ = false;
    if (result) { raw_size_ = 0; raw_overflow_ = false; }
    return result;
  }
  int Raw(char ch) {
    if (ch == '\r') return 0;
    if (ch != '\n') {
      if (raw_size_ < sizeof(raw_) - 1) raw_[raw_size_++] = ch;
      else raw_overflow_ = true;
      return 0;
    }
    raw_[raw_size_] = 0;
    const int result = raw_overflow_ ? -1 : raw_size_ ? 1 : 0;
    raw_size_ = 0; raw_overflow_ = false;
    return result;
  }
  const char* line() const { return raw_; }
 private:
  char command_[32] = {}, raw_[256] = {};
  unsigned command_size_ = 0, raw_size_ = 0;
  bool command_overflow_ = false, raw_overflow_ = false, capturing_ = false;
};
}
#endif
