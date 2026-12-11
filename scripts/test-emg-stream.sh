#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$repo_dir/build/host-$(uname -s)-$(uname -m)"
cmake -S "$repo_dir" -B "$build_dir" -DTFLM_BUILD_HOST=ON -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --target emg_stream_test emg_stream_model_test emg_stream_replay \
  emg_stream_replay_deep emg_stream_replay_temporal emg_stream_replay_temporal_augmented \
  emg_ascii_test emg_ascii_stream_test \
  emg_stream_drive_test_normal emg_stream_drive_test_deep \
  emg_robot5_runtime_test emg_robot5_control_test emg_robot5_input_test emg_robot5_firmware_test \
  emg_robot5_imu_input_test emg_robot5_imu_gate_test emg_robot5_imu_firmware_test --parallel 4
ctest --test-dir "$build_dir" -R '^emg_(stream_|ascii_|robot5_)' --output-on-failure
