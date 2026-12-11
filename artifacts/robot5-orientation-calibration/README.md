# Robot5 orientation calibration snapshot

`emg_robot5_calibrate_ascii.uf2` is the exact image flashed and verified over
USB. It guides the five calibration poses on the Pololu OLED and waits for
calibration before enabling motion. The other images are the monitor-only and
pretrained-drive builds from the same firmware build. Each ELF accompanies its
UF2. The manifest records checksums for all six artifacts.

The imported model and head are in `emg_runtime/models/`. Provenance is in
`emg_runtime/provenance.json`. The wearer's calibration is computed on the
robot and lives in RAM. It must be repeated after a restart.

See the [Robot5 guide](../../examples/emg_robot5/README.md) for flash,
calibration, and terminal instructions.
