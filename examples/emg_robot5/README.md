# Five-output EMG motor control and live terminal inference

This build uses the `robot5` model imported from `origin/new-model` at `d517d32`.
It runs the supplied convolutional backbone **and** calibrated classification
head. The backbone `.tflite` alone emits a 96-element embedding; the complete
runtime emits these **five** scores, in this order:

| ID | Terminal label | Gesture from model export | Motor action |
| --- | --- | --- | --- |
| 0 | STOP | STOP / relaxed arm | Stop both wheels immediately |
| 1 | FWD | FIST | Both wheels forward |
| 2 | REV | OPEN | Both wheels reverse |
| 3 | LEFT | FLEX | Left wheel reverse, right forward |
| 4 | RIGHT | EXTEND | Left wheel forward, right reverse |

The motor build uses the existing signed 0.1 power and requires three consecutive
movement predictions before starting or changing direction. STOP, calibration,
UART errors, failed inference, and stale EMG samples stop
movement. A stopped or expired prediction requires a new confirmation streak.
An independent 10 ms timer interrupt clears motor PWM once its source sample
is 250 ms old, even if inference or terminal printing stalls the main loop.
The learned STOP class replaces the older model's activity/confidence rejection
rule; softmax scores are displayed, with no additional confidence threshold.

## Build and flash

```bash
./scripts/build-emg-robot-container.sh
```

With a native Pico SDK and ARM toolchain, use `./scripts/build-emg-robot.sh`.
The resulting files are:

- `build/firmware/emg_robot5_ascii.uf2`: inference, calibration and USB output;
  motors disabled.
- `build/firmware/emg_robot5_drive_ascii.uf2`: the same five-output runtime with
  motor control from the pretrained model as soon as EMG arrives.
- `build/firmware/emg_robot5_calibrate_ascii.uf2`: enables motor control after
  the five calibration recordings complete.

Hold B while resetting the robot to enter BOOTSEL, then copy the chosen UF2 to
its `RPI-RP2` volume. Keep the wheels clear for the first motor check. Neither
the import nor these build scripts flash the robot automatically.

Keep the existing nRF/Myo sender connected to robot **GP29 RX and common ground**.
Input is 230400 baud, 8N1, RAW 200 Hz, eight signed int8 channels per line, with
an optional leading sample counter. For example:

```text
100,-2,5,12,-8,3,1,-4,6
```

The optional counter is shown in the terminal. Counter gaps are accepted.
Standard Robot5 builds skip the receiver's `A,counter,x,y,z` accelerometer
frames. Unrecognized frames are counted as `ignored_frames`. Only valid EMG
refreshes the EMG timeout.

## Experimental arm position interlock

Build `emg_robot5_imu_ascii` explicitly with the Pololu Pico SDK configuration
to try this on a separate firmware image. The target retains Robot5 gesture,
OLED and squeeze intensity behavior. It also requires the receiver's
`A,counter,x,y,z` frames at the same UART baud. These carry a sample counter
and three signed 16-bit Myo acceleration values, nominally 2,048 counts per g.

1. At **ARM POSE 1/2**, let your arm hang down by your side. Press **Button A**
   and hold still until the screen advances.
2. At **ARM POSE 2/2**, hold the arm that wears the Myo in your normal raised
   driving posture. Press **Button A** and hold still. If the screen repeats
   the raised prompt, use a posture with a more distinct forearm angle.
3. Record the five EMG poses as usual. When you operate the robot, lowering
   your arm pauses all motor output. Raising it again requires five fresh
   raised IMU readings and a fresh three-prediction movement confirmation.

The motor timer also clears PWM if the IMU reading expires at 150 ms. A
malformed accelerometer record or an orientation outside the raised range
blocks motor output when processed. New movement decisions wait for the UART
queue to drain so a pending arm-down frame can cancel the decision. The screen
shows **ARM LOCK** during the pause. In the terminal's `imu,status=` line,
`armed=0` means the gate is locked and `fresh=0` means the IMU reading is stale.

The interlock compares the forearm's angle relative to gravity. Raising or
lowering the hand at the same forearm angle cannot distinguish the two
postures. Repeat pose capture after moving the armband on your arm. The
accelerometer scale and the pose thresholds still need verification on the
actual receiver and wearer.

## Forward speed from squeeze intensity

During calibration, relax your hand for STOP and make a firm, comfortable
squeeze for FIST. These recordings set the endpoints for the RMS amplitude
of the eight EMG channels after removing their offsets. A confirmed FIST
scales forward duty from 10% to 20%. The robot smooths
duty over successive predictions. If the recorded amplitudes are too close
or you use the pretrained model, forward uses the fixed 10% duty.

The terminal shows `rms` with the prediction and `duty_pct` in the status line.
Reverse and turns use fixed duty. STOP and stream timeouts still clear PWM.
Actual speed at low duty depends on the motor and surface.

## See all five scores live

Use the existing serial environment:

```bash
build/emg-serial-venv/bin/python examples/emg_stream/monitor_inference.py --list
build/emg-serial-venv/bin/python examples/emg_stream/monitor_inference.py \
  --port /dev/cu.usbmodemXXXX --interactive --display-every 1
```

Replace the port with the robot's listed USB device. If creating a fresh
environment, install `pyserial==3.5` first. `--interactive` supports macOS/Linux;
a basic serial terminal such as `screen PORT 230400` also accepts the controls.
Only one application should open the robot's USB port at a time.

The status line shows total UART bytes, bytes per second, accepted EMG samples,
and ignored frames. Scores appear after 52 valid samples. The monitor build
shows scores in `PREVIEW` with the motors stopped. The motor build starts in
pretrained driving mode. It can move after three matching movement predictions.
Without calibration, the model uses the default armband orientation.

To start terminal calibration on either Robot5 driving build, run:

```bash
./scripts/calibrate-robot5.sh --port /dev/cu.usbmodemXXXX
```

The launcher stops the robot and opens the calibration prompts. For each
prompt, hold the named gesture, type **a + Enter** (or press robot Button A),
and keep holding for the three-second recording. The order is STOP, FIST,
OPEN, FLEX, EXTEND. Completed motions are retained if an interrupted trial must
be repeated. After the fifth recording, wait for alignment and calibration to
finish; their RP2040 duration has not been measured. Motors remain stopped
throughout calibration. The terminal shows a completion message and then resumes
live inference. Calibration is kept in RAM while the robot stays powered.

You can also calibrate directly on the robot. The OLED shows the step number
out of five, the pose, and `PRESS A TO RECORD` when the Myo is streaming. Hold
the pose, press **Button A**, and keep holding until the countdown ends. After
the last pose, wait for `FITTING` to change to `READY`. The terminal continues
to show the five live scores. The display uses the Pololu's
[128×64 SH1106 OLED](https://www.pololu.com/docs/0J86/6.2).

Live output shows the predicted label, score, stable command, inference time,
and all five scores. This example is illustrative:

```text
#    42  REV              90.0%  stable=REV              infer= 12.34 ms  sample=2999  STOP=2.5% FWD=2.5% REV=90.0% LEFT=2.5% RIGHT=2.5%
```

The scores are normalized model outputs, not a measured guarantee of correctness.
`drive_mode,REVERSE` and the periodic status line report the actual commanded
motor mode. The monitor-only build always reports `STOPPED`. The window is 52
samples (260 ms), and the stride is 15 samples (75 ms) to accommodate the
observed inference time of about 62 ms. Firmware reports
inference time, overruns, input loss and stale input so hardware throughput can
be checked. This software test does not establish wearable accuracy or 20 Hz
performance on the robot.

Type **s + Enter** to stop and return to the first calibration prompt.
Typing **a** while driving also stops and returns to calibration. Ctrl-C stops
the logger only; it does not stop the robot. Use `s` before leaving a driving
session. The robot can continue using the UART stream without a USB monitor.

Every received prediction is saved to `build/emg-live/<timestamp>/predictions.csv`
and all USB text to `console.log`. For Robot5, the `activity` column records the
EMG window RMS used to estimate squeeze intensity.

## Verification

```bash
./scripts/test-emg-stream.sh
build/emg-serial-venv/bin/python examples/emg_stream/test_monitor_inference.py
```

Host tests run the real model through five calibration motions, check all five
normalized scores, invalid descriptors and interrupted calibration, motor
mapping/confirmation/timeouts, stream discontinuities, and USB logger controls
using a pseudo-terminal. A GPIO/PWM shim also exercises the production motor
driver, USB command handlers, and timer cutoff without running the main loop.
Synthetic test inputs verify integration, not classification
accuracy. Physical UART timing, calibration quality and wheel direction still
require a connected robot.

Button A uses GP25 as documented in the [Pololu user interface guide](https://www.pololu.com/docs/0J86/6.2).
