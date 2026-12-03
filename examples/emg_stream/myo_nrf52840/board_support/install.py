#!/usr/bin/env python3
"""Install this sketch's pinned SparkFun variant into Adafruit nRF52 1.7.0."""
import argparse
from pathlib import Path
import shutil

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--core", type=Path, required=True,
                    help="Adafruit nRF52 1.7.0 directory containing platform.txt")
args = parser.parse_args()
core = args.core.expanduser().resolve()
source = Path(__file__).resolve().parent
platform = core / "platform.txt"
if not platform.is_file() or "version=1.7.0" not in platform.read_text().splitlines():
    parser.error("Expected Adafruit nRF52 core 1.7.0; install it with Boards Manager first.")

definition = (source / "sparkfun_boards.txt").read_text()
destination = core / "variants" / "sparkfun_nrf52840_mini"
local = core / "boards.local.txt"
existing = local.read_text() if local.exists() else ""
board_key = "sparkfunnrf52840mini.name="
if board_key in (core / "boards.txt").read_text():
    parser.error("A SparkFun board is already defined in boards.txt; leave it intact and review manually.")
if board_key in existing and definition not in existing:
    parser.error("A different SparkFun definition exists in boards.local.txt; leaving it intact.")

variant_source = source / "variants" / "sparkfun_nrf52840_mini"
for file in variant_source.iterdir():
    target = destination / file.name
    if target.exists() and target.read_bytes() != file.read_bytes():
        parser.error(f"Existing variant differs: {target}; leaving it intact.")

destination.mkdir(parents=True, exist_ok=True)
for file in variant_source.iterdir():
    shutil.copy2(file, destination / file.name)
if definition not in existing:
    local.write_text(existing.rstrip() + "\n\n" + definition)
print(f"Installed SparkFun Pro nRF52840 Mini support in {core}")
print("Restart Arduino IDE, select SparkFun Pro nRF52840 Mini and S140 6.1.1.")
