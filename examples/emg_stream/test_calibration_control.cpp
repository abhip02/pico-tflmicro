#undef NDEBUG
#include <cassert>
#include <cstring>
#include "calibration_control.h"

int main() {
  emg_stream::CalibrationControl control;
  assert(!control.capturing());
  for (char c : "CALIBRATE\n") if (c) control.Command(c);
  assert(control.capturing());
  for (char c : "0,1,2,3,4,5,6,7,8\n") if (c) control.Raw(c);
  assert(std::strcmp(control.line(), "0,1,2,3,4,5,6,7,8") == 0);
  for (int i = 0; i < 300; ++i) control.Raw('1');
  assert(control.Raw('\n') == -1);
  control.Raw('2');
  assert(control.Raw('\n') == 1);
  assert(std::strcmp(control.line(), "2") == 0);
  for (char c : "INFER\n") if (c) control.Command(c);
  assert(!control.capturing());
  for (int i = 0; i < 100; ++i) control.Command('X');
  for (char c : "CALIBRATE\n") if (c) control.Command(c);
  assert(!control.capturing());
  for (char c : "CALIBRATE\n") if (c) control.Command(c);
  assert(control.capturing());
}
