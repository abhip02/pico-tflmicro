# TensorFlow Lite Micro

An Open Source Machine Learning Framework for Everyone.

## Introduction

This is a version of the [TensorFlow Lite Micro library](https://www.tensorflow.org/lite/microcontrollers)
for the Raspberry Pi Pico microcontroller. It allows you to run machine 
learning models to do things like voice recognition, detect people in images,
recognize gestures from an accelerometer, and other sensor analysis tasks.
This version has scripts to upstream changes from the Google codebase. It also
takes advantage of the RP2040's dual cores for increased speed on some 
operations.

## Five-output model, motors and live terminal

The `robot5` model from `new-model` is integrated with STOP, forward, reverse,
left and right commands. See [the Robot5 guide](examples/emg_robot5/README.md)
for its calibration prompts, driving firmware, and live five-score USB display.

## Run hello_world on your laptop

The host build runs the bundled int8 sine model through TensorFlow Lite Micro
and prints CSV columns `x,predicted_sin_x,sin_x` for one cycle (120 samples).
It also runs the float and int8 model tests. This runs inference on your CPU;
it does not emulate the robot's motors, sensors, or LED. No Pico SDK, ARM cross
compiler, Python TensorFlow installation, or attached robot is needed.

With CMake 3.20+ and a C/C++ compiler installed, run from this repository:

```bash
./scripts/run-hello-world.sh
```

Builds go into `build/host-<OS>-<architecture>` so macOS and Linux containers
can share this checkout without mixing compiler caches. On Apple Silicon,
rerun just the already-built demo with:

```bash
./build/host-Darwin-arm64/hello_world
```

### Dev container

With Docker running, open this folder in VS Code and select **Dev Containers:
Reopen in Container**. The configuration in `.devcontainer/` installs the C++
build tools and Pico SDK, builds the host example, runs its tests, and prints
the predictions automatically. Run `./scripts/run-hello-world.sh` inside the
container to repeat.

The same container can be used from a terminal without VS Code:

```bash
./scripts/run-hello-world-container.sh
```

### Manual host build

```bash
cmake -S . -B build/host -DTFLM_BUILD_HOST=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/host --target hello_world hello_world_test --parallel 4
ctest --test-dir build/host --output-on-failure
./build/host/hello_world
```

## Build for a Pico or Pololu robot

To build firmware for the Pololu 3pi+ 2040 from your Mac using the container:

```bash
./scripts/build-robot-container.sh
```

Inside the dev container, use `./scripts/build-robot.sh` directly. The container
includes the ARM compiler, its C/C++ libraries, and Pico SDK 2.2.0. Both scripts
produce **`build/firmware/hello_world.uf2`**, ready to drag onto `RPI-RP2` from
Finder. Building does not flash the robot.

For a native firmware build, install an ARM cross compiler with newlib and set
`PICO_SDK_PATH` to an SDK checkout with its TinyUSB submodule initialized. The
firmware build remains the default (`TFLM_BUILD_HOST=OFF`). Use the SDK's Pololu
board definition to select the RP2040 and the robot's flash configuration:

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S . -B build/pico -DPICO_BOARD=pololu_3pi_2040_robot
cmake --build build/pico --target hello_world --parallel 4
```

The manual build produces `build/pico/examples/hello_world/hello_world.uf2`.
On the Pololu robot, hold button B while pressing and releasing RESET, then
release B. Copy the UF2 to the `RPI-RP2` drive. The yellow GP25 LED will smoothly
brighten and dim over approximately six seconds per cycle: 120 fresh model
predictions, with a 50 ms pause after each. The output handler accounts for the
Pololu LED being active-low.
See the [Pololu user interface guide](https://www.pololu.com/docs/0J86/6.2).

To see direct evidence of inference, connect a serial terminal on your Mac:

```bash
ls /dev/cu.usbmodem*
screen /dev/cu.usbmodemXXXX 115200
```

Use the device name printed by `ls`. Twice per second, the robot reports an
increasing inference counter, cycle number, input `x`, model prediction, and
LED brightness. Exit `screen` with Ctrl-A, then K, then Y. The model was trained
beforehand; the robot runs inference using its embedded weights.

### What the container is for

The container packages the ARM cross compiler, Pico SDK (startup code, USB,
timers, and PWM), and UF2 conversion tools. It is convenient for rebuilding
robot firmware without installing those tools on macOS. You can also install
them natively and build without Docker.

The laptop executable uses the Mac's own C++ compiler and needs no Pico SDK
or container. Flashing is a file copy in Finder. After flashing, the RP2040
runs the embedded TensorFlow Lite Micro model independently of your laptop
or Docker; USB is only needed for power or console output.

## Prepare an EMG command classifier

The [starter EMG example](examples/emg_classifier/README.md) provides a small
five-command classifier, a CSV recording format, session-separated training,
int8 TFLite/C++ export, and a host checker using this repository's TFLite Micro
runtime. Synthetic data can exercise the pipeline while real Myo recordings
are being collected. The existing hello_world firmware remains available.

## Stream live Myo data to the robot

For the working SparkFun nRF52840 ASCII stream at 230400 baud, use
**`build/firmware/emg_stream_ascii.uf2`** and the
[live inference/logger guide](examples/emg_stream/LIVE_INFERENCE.md).

The [live EMG receiver](examples/emg_stream/README.md) provides ASCII UART,
binary UART and USB-replay firmware for the Pololu 3pi+ 2040, a frozen copy of the recorded
RAW model, continuous input buffering, 50 ms classification updates, packet-loss
recovery, and USB diagnostics. The `emg_stream*` firmware keeps the motors off;
the [gesture-driving firmware](examples/emg_stream/LIVE_INFERENCE.md#drive-from-gestures)
adds straight/left/right modes after three matching predictions. The guide
includes an ESP32 sender adapter, the shared packet
format, wiring, and replay tools that work before Bluetooth is available.

```bash
./scripts/test-emg-stream.sh
./scripts/build-emg-robot-container.sh
```

These produce `build/firmware/emg_stream_ascii.uf2` (partner ASCII UART input),
`build/firmware/emg_stream.uf2` (binary UART input) and
`build/firmware/emg_stream_usb.uf2` (USB bench-test input), plus
`build/firmware/emg_drive_ascii.uf2` (ASCII input with motors enabled).
The ASCII inference and driving targets also have `_deep` variants for the
extra-dense-layer model.

## Original Pico setup

First you'll need to follow the Pico setup instructions to initialize the
development environment on your machine. Once that is done, make sure that the
`PICO_SDK_PATH` environment variable has been set to the location of the Pico
SDK, either in the shell you're building in, or the CMake configure environment
variable setting of the extension if you're using VS Code.

You should then be able to build the library, tests, and examples. The easiest 
way to build is using VS Code's CMake integration, by loading the project and
choosing the build option at the bottom of the window.

Alternatively you can build the entire project, including tests, by running the
following commands from a terminal once you're in this repo's directory:

```bash
mkdir build
cd build
cmake ..
make
```

## What's Included

There are several example applications included. The simplest one to begin with
is the hello_world project. This demonstrates the fundamentals of deploying an 
ML model on a device, driving the Pico's LED in a learned sine-wave pattern.
Once you have built the project, a UF2 file you can copy to the Pico should be
present at `build/examples/hello_world/hello_world.uf2`.

Another example is the person detector, but since the Pico doesn't come with
image inputs you'll need to write some code to hook up your own sensor. You can
find a fork of TFLM for the Arducam Pico4ML that does this at [arducam.com/pico4ml-an-rp2040-based-platform-for-tiny-machine-learning/](https://www.arducam.com/pico4ml-an-rp2040-based-platform-for-tiny-machine-learning/).

## Contributing

This repository (https://github.com/raspberrypi/pico-tflmicro) is read-only,
because it has been automatically generated from the master TensorFlow 
repository at https://github.com/tensorflow/tensorflow. It's maintained by
@petewarden on a best effort basis, so bugs and PRs may not get addressed. You
can generate an updated version of this generated project by running the command:

```
sync/sync_with_upstream.sh
```

This should create a Pico-compatible project from the latest version of the
TensorFlow repository.

## Learning More

The [TensorFlow website](https://www.tensorflow.org/lite/microcontrollers) has
information on training, tutorials, and other resources.

The [TinyML Book](https://tinymlbook.com) is a guide to using TensorFlow Lite Micro
across a variety of different systems.

[TensorFlowLite Micro: Embedded Machine Learning on TinyML Systems](https://arxiv.org/pdf/2010.08678.pdf)
has more details on the design and implementation of the framework.

## Licensing

The TensorFlow source code is covered by the Apache 2 license described in 
src/tensorflow/LICENSE, components from other libraries have the appropriate
licenses included in their third_party folders.
