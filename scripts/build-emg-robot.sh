#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$repo_dir/build/emg-robot-$(uname -s)-$(uname -m)"
cmake -S "$repo_dir" -B "$build_dir" -G Ninja \
  -DTFLM_BUILD_HOST=OFF -DPICO_BOARD=pololu_3pi_2040_robot -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --target emg_stream emg_stream_usb emg_stream_ascii --parallel 4
mkdir -p "$repo_dir/build/firmware"
for target in emg_stream emg_stream_usb emg_stream_ascii; do
  cp "$build_dir/examples/emg_stream/$target.uf2" "$repo_dir/build/firmware/"
  cp "$build_dir/examples/emg_stream/$target.elf" "$repo_dir/build/firmware/"
  arm-none-eabi-size "$build_dir/examples/emg_stream/$target.elf"
done
printf '\nPartner ASCII UART firmware (230400): %s\nBinary UART firmware (115200): %s\nUSB replay firmware: %s\n' \
  "$repo_dir/build/firmware/emg_stream_ascii.uf2" "$repo_dir/build/firmware/emg_stream.uf2" \
  "$repo_dir/build/firmware/emg_stream_usb.uf2"
