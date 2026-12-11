#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
model_dir="$(cd "$1" && pwd)"
output_dir="$(cd "$2" && pwd)"
drive="${3:-OFF}"
case "$drive" in ON|OFF) ;; *) exit 2 ;; esac
cid_file="$output_dir/container.cid"
if [[ -e "$cid_file" ]]; then
  printf 'Use a fresh firmware output directory; container.cid already exists.\n' >&2
  exit 1
fi
cleanup() {
  if [[ -s "$cid_file" ]]; then
    local container_id
    # Docker's cidfile has no trailing newline: read returns 1 even with a
    # complete ID, which must not turn successful compilation into failure.
    read -r container_id < "$cid_file" || true
    if [[ "$container_id" =~ ^[0-9a-f]{64}$ ]]; then
      docker rm -f "$container_id" >/dev/null 2>&1 || true
    fi
  fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
# Stable Linux paths and a persistent volume retain all compiler outputs.
# No downloads/image builds in the timed demo path.
# The fixed container name serializes access even from separate checkouts.
docker run --rm --pull=never --name pico-emg-calibration-build --cidfile "$cid_file" \
  --mount "type=bind,source=$repo_dir,target=/work,readonly" \
  --mount "type=bind,source=$model_dir,target=/model,readonly" \
  --mount "type=bind,source=$output_dir,target=/output" \
  --mount "type=volume,source=pico-emg-calibration-cache,target=/cache" \
  pico-tflmicro-dev:local bash -euo pipefail -c '
    mkdir -p /cache/src /cache/model
    tar -C /work --exclude=./build --exclude=./.git --exclude=./.superpowers \
      --exclude=./.codex --exclude=./.agents --exclude=./sample_data -cf - . |
      tar -xf - -C /cache/src
    # Refresh model mtimes even when preparing an older export. Do not let Ninja
    # reuse a different model object solely because its timestamp is newer.
    cp -R /model/. /cache/model/
    touch /cache/model/*.cpp /cache/model/*.h
    cmake -S /cache/src -B /cache/arm -G Ninja -DTFLM_BUILD_HOST=OFF \
      -DPICO_BOARD=pololu_3pi_2040_robot -DCMAKE_BUILD_TYPE=Release \
      -DEMG_CALIBRATION_MODEL_DIR=/cache/model -DEMG_CALIBRATION_DRIVE="$1"
    cmake --build /cache/arm --target emg_calibration --parallel 4
    cp /cache/arm/examples/emg_stream/emg_calibration.uf2 /output/
    cp /cache/arm/examples/emg_stream/emg_calibration.elf /output/
  ' bash "$drive" &
build_pid=$!
wait "$build_pid"
