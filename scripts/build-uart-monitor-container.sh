#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
docker build -t pico-tflmicro-dev:local "$repo_dir/.devcontainer"
docker run --rm \
  --mount "type=bind,source=$repo_dir,target=/workspaces/pico-tflmicro" \
  --workdir /workspaces/pico-tflmicro pico-tflmicro-dev:local bash -euo pipefail -c '
    mkdir -p /tmp/pico-tflmicro
    tar --exclude=./build --exclude=./.git -cf - . | tar -xf - -C /tmp/pico-tflmicro
    cmake -S /tmp/pico-tflmicro -B /tmp/uart-monitor -G Ninja \
      -DTFLM_BUILD_HOST=OFF -DPICO_BOARD=pololu_3pi_2040_robot -DCMAKE_BUILD_TYPE=Release
    cmake --build /tmp/uart-monitor --target uart_monitor --parallel 4
    mkdir -p build/firmware
    cp /tmp/uart-monitor/examples/emg_stream/uart_monitor.uf2 build/firmware/
    cp /tmp/uart-monitor/examples/emg_stream/uart_monitor.elf build/firmware/
    arm-none-eabi-size /tmp/uart-monitor/examples/emg_stream/uart_monitor.elf
  '
printf '\nReady to flash to the Pololu: %s/build/firmware/uart_monitor.uf2\n' "$repo_dir"
