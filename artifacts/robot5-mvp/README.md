# Robot5 MVP firmware

- `emg_robot5_imu_ascii.uf2` is the exact image flashed for the IMU trial. It
  includes the two arm poses, five-gesture OLED calibration, the arm-down
  motor interlock, and 10–20% squeeze-controlled forward duty.
- `emg_robot5_intensity_ascii.uf2` is the last flashed build with squeeze
  intensity and five-gesture OLED calibration. It can be used as a fallback
  without the IMU interlock.
- Each ELF accompanies its UF2. See `manifest.json` for SHA-256 checksums.

The IMU firmware booted, received approximately 50 IMU records per second,
and reported zero PWM before calibration. On-device testing of the arm-down
cutoff in motion is still pending. The robot stores wearer calibration in
RAM, so record it again after flashing or restarting.

See the [Robot5 guide](../../examples/emg_robot5/README.md) for the pose
sequence, terminal command, and build instructions. Earlier calibration
images are in [the orientation calibration snapshot](../robot5-orientation-calibration/).
