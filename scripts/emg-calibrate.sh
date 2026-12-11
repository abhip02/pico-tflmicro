#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_dir"
python="$repo_dir/build/emg-venv/bin/python"
if [[ "${1:-}" == prepare ]]; then
  if [[ ! -x "$python" ]]; then
    if command -v uv >/dev/null; then
      uv venv --python 3.10 "$repo_dir/build/emg-venv"
    else
      python3 -m venv "$repo_dir/build/emg-venv"
    fi
  fi
  if command -v uv >/dev/null; then
    uv pip install --python "$python" -r examples/emg_calibration/requirements.txt
  else
    "$python" -m pip install -r examples/emg_calibration/requirements.txt
  fi
fi
if [[ ! -x "$python" ]]; then
  printf 'Run scripts/emg-calibrate.sh prepare first.\n' >&2
  exit 1
fi
exec "$python" examples/emg_calibration/run.py "$@"
