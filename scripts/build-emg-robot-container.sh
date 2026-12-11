#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
docker build -t pico-tflmicro-dev:local "$repo_dir/.devcontainer"
docker run --rm \
  --mount "type=bind,source=$repo_dir,target=/workspaces/pico-tflmicro" \
  --workdir /workspaces/pico-tflmicro \
  pico-tflmicro-dev:local bash -euo pipefail -c '
    mkdir -p /tmp/pico-tflmicro
    tar --exclude=./build --exclude=./.git -cf - . | tar -xf - -C /tmp/pico-tflmicro
    /tmp/pico-tflmicro/scripts/build-emg-robot.sh
    mkdir -p build/firmware
    for target in emg_stream emg_stream_usb emg_stream_ascii emg_stream_ascii_deep emg_stream_ascii_temporal emg_stream_ascii_temporal_augmented emg_drive_ascii emg_drive_ascii_deep emg_robot5_ascii emg_robot5_drive_ascii emg_robot5_calibrate_ascii; do
      cp /tmp/pico-tflmicro/build/firmware/$target.uf2 build/firmware/
      cp /tmp/pico-tflmicro/build/firmware/$target.elf build/firmware/
    done
  '
printf '\nFirmware is ready in %s/build/firmware (not flashed).\n' "$repo_dir"
