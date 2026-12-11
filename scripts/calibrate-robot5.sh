#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_dir"
exec build/emg-serial-venv/bin/python examples/emg_stream/monitor_inference.py \
  --calibrate --display-every 1 "$@"
