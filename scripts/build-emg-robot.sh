#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$repo_dir/build/emg-robot-$(uname -s)-$(uname -m)"
cmake -S "$repo_dir" -B "$build_dir" -G Ninja \
  -DTFLM_BUILD_HOST=OFF -DPICO_BOARD=pololu_3pi_2040_robot -DCMAKE_BUILD_TYPE=Release
targets=(emg_stream emg_stream_usb emg_stream_ascii emg_stream_ascii_deep emg_stream_ascii_temporal
         emg_stream_ascii_temporal_augmented emg_drive_ascii emg_drive_ascii_deep
         emg_robot5_ascii emg_robot5_drive_ascii emg_robot5_calibrate_ascii)
cmake --build "$build_dir" --target "${targets[@]}" --parallel 4
mkdir -p "$repo_dir/build/firmware"
for target in "${targets[@]}"; do
  example=emg_stream
  if [[ "$target" == emg_robot5_* ]]; then example=emg_robot5; fi
  cp "$build_dir/examples/$example/$target.uf2" "$repo_dir/build/firmware/"
  cp "$build_dir/examples/$example/$target.elf" "$repo_dir/build/firmware/"
  arm-none-eabi-size "$build_dir/examples/$example/$target.elf"
done
printf '\nPartner ASCII UART firmware (230400): %s\nBinary UART firmware (115200): %s\nUSB replay firmware: %s\n' \
  "$repo_dir/build/firmware/emg_stream_ascii.uf2" "$repo_dir/build/firmware/emg_stream.uf2" \
  "$repo_dir/build/firmware/emg_stream_usb.uf2"
printf 'Partner ASCII UART firmware with an extra dense layer: %s\n' "$repo_dir/build/firmware/emg_stream_ascii_deep.uf2"
printf 'Partner ASCII UART firmware with a longer temporal window: %s\n' "$repo_dir/build/firmware/emg_stream_ascii_temporal.uf2"
printf 'Longer-window firmware with augmented training: %s\n' "$repo_dir/build/firmware/emg_stream_ascii_temporal_augmented.uf2"
printf 'Driving firmware (motors enabled): %s\nDriving firmware with an extra dense layer: %s\n' \
  "$repo_dir/build/firmware/emg_drive_ascii.uf2" "$repo_dir/build/firmware/emg_drive_ascii_deep.uf2"
printf 'Five-output model: %s\nFive-output motor control: %s\n' \
  "$repo_dir/build/firmware/emg_robot5_ascii.uf2" "$repo_dir/build/firmware/emg_robot5_drive_ascii.uf2"
