# Starter EMG command classifier

This example trains the model on your computer and exports weights for the
robot's existing TensorFlow Lite Micro runtime. The default RAW-mode architecture is:

```text
40 samples × 8 channels (200 ms at 200 Hz)
  → 16 features: mean absolute value and RMS for each channel
  → Dense(32, ReLU) → Dense(16, ReLU) → Dense(5, Softmax)
```

There are 1,157 trainable parameters. Output indices are fixed:

| Index | Label | Intended action |
| --- | --- | --- |
| 0 | STOP | Stop both motors |
| 1 | FORWARD | Drive forward |
| 2 | REVERSE | Drive backward |
| 3 | LEFT | Turn left |
| 4 | RIGHT | Turn right |

Choose a distinct held gesture for each action and use it consistently when
labeling recordings. STOP should include a relaxed hand. This is a starting
architecture to evaluate with your recordings; it has not been validated on real
EMG. The example produces predictions and model files. Sensor transport, command
smoothing, and motor control are future integration work. The hello_world
firmware continues to use its existing sine model.

**Already using pyomyo's examples?** See [PYOMYO.md](PYOMYO.md) for direct import
of its `Channel_1`…`Channel_8` CSVs and `vals*.dat` binary files, a live callback
adapter, and mode-specific preprocessing. The upstream CSV collector defaults
to 50 Hz PREPROCESSED data; this example now supports that mode and FILTERED
as well as RAW. Each model must use the same mode during training and deployment.

## Recording format for your partner

For the original RAW path, use **`pyomyo.emg_mode.RAW`, 200 Hz, all eight channels**, in the same channel
order throughout recording and deployment. Do not mix this with the 50 Hz
preprocessed mode or the filtered mode. See the
[pyomyo mode descriptions](https://github.com/PerlinWarp/pyomyo#myo-modes-explained).

Record one row per eight-channel sample, with this CSV header:

```csv
session_id,trial_id,sample_index,label,ch0,ch1,ch2,ch3,ch4,ch5,ch6,ch7
wearer1_session1,forward_01,0,FORWARD,-5,3,12,-8,2,7,-1,4
wearer1_session1,forward_01,1,FORWARD,-6,4,11,-7,3,8,-2,5
```

- `session_id`: identifies an actual recording session. Use a new ID after
  removing/repositioning the armband or starting a separate session. Include a
  wearer ID when recording more than one person. Keep one session's ID unchanged
  even if it spans multiple files.
- `trial_id`: identifies one uninterrupted repetition of a held gesture within
  a session. Start a new trial for each repetition, label change, or interruption.
- `sample_index`: nonnegative integer, increasing by one for each sample within
  a trial. It can restart for a new trial. Preserve known gaps; the loader will
  not create windows across them. If a transport interruption is detected but
  the number of missing samples is unknown, start a new trial. A local counter
  alone cannot detect lost Bluetooth samples.
- `label`: exactly one of the five uppercase labels above; constant within a
  trial. Only label the steady portion after reaching the intended gesture.
  Exclude ambiguous transition periods from this initial dataset.
- `ch0`…`ch7`: signed integer readings in `[-128, 127]`, without rectification,
  averaging, normalization, or conversion to unsigned bytes.

The illustrative two rows above are not enough to train. Each usable trial
needs at least 40 consecutive samples. As a collection starting point, record
5–10 repetitions of each command, each held for 2–5 seconds, in **at least three
separate sessions**, with all five commands in each session. Start with one
wearer. More sessions and variation will be needed to assess robustness.

Your partner's logger should write both samples delivered by pyomyo's raw data
path; the library dispatches them as separate EMG callbacks. Callback receipt
times can be batched, so do not assume each callback arrives exactly 5 ms apart.
Additional CSV columns, such as timestamps, are allowed but ignored by training.

## Set up training

From the repository root, using Python 3.10–3.13. With `uv` installed:

```bash
uv venv --python 3.10 build/emg-venv
uv pip install --python build/emg-venv/bin/python -r examples/emg_classifier/requirements.txt
```

Alternatively, create the environment with `python3 -m venv build/emg-venv`
and install requirements with `build/emg-venv/bin/python -m pip install -r
examples/emg_classifier/requirements.txt`.

## Check the pipeline before real data arrives

```bash
build/emg-venv/bin/python examples/emg_classifier/generate_demo_data.py \
  --output build/emg-demo/samples.csv

build/emg-venv/bin/python examples/emg_classifier/train.py \
  --data build/emg-demo/samples.csv \
  --validation-session synthetic_validation \
  --test-session synthetic_test \
  --output build/emg-demo/artifacts \
  --synthetic
```

The generator refuses to overwrite an existing file. The artificial signals are
deliberately easy to separate; their accuracy says nothing about recognition of
real gestures. Synthetic exports are marked in `metadata.json`. Do not use those
weights to control the robot.

## Train on recorded data

Store recordings under `examples/emg_classifier/data/` (gitignored). For example:

```bash
build/emg-venv/bin/python examples/emg_classifier/train.py \
  --data examples/emg_classifier/data/*.csv \
  --validation-session wearer1_session2 \
  --test-session wearer1_session3 \
  --output build/emg-recorded/artifacts
```

All other sessions are used for training. Sessions are split **before** making
overlapping windows, preventing neighboring windows from leaking across splits.
Validation controls early stopping; the test session is reserved for final
evaluation. Do not turn one continuous recording into three artificial session
IDs. All splits must have complete windows for all five commands. Training uses
class weights to compensate for different numbers of examples per command.

The script trains for up to 60 epochs by default (`--epochs` changes this),
restores the weights with the best validation loss, and calibrates quantization
using only training windows. It reports float and int8 test accuracy, confusion
matrices, and agreement between float and int8 predictions. Review per-command
errors, especially unintended movement during STOP, on real recordings before
integrating motor control. Softmax scores alone are not reliable unknown-gesture
detection; untrained gestures can receive high scores.

For the four-class model used by the live Myo firmware, train from the
repetition CSVs in `sample_data/`, including `rest.csv`:

```bash
build/emg-venv/bin/python examples/emg_classifier/train.py \
  --repetition-data sample_data --mode RAW --epochs 80 \
  --output build/emg-recorded-rest/model
```

This uses repetitions 1–15 for training, 16–20 for validation, and 21–25 for
testing in each class. The model learns **FIST**, **WRIST_EXTENSION**,
**WRIST_FLEXION**, and **REST**. The decision layer maps `REST` to `NO_ACTION`.
See the [live model details](../emg_stream/README.md#model-and-validation-limits)
for the deployed export.

For the live model variant with a third hidden layer, add
`--extra-dense-units 16` to the same command and set
`--output build/emg-recorded-rest-deep/model`. That trains a
16 → 32 → 16 → 16 → 4 network on the same repetitions.

For the longer-input three-gesture model, use:

```bash
build/emg-venv/bin/python examples/emg_classifier/train.py \
  --repetition-data sample_data --mode RAW --epochs 80 --temporal-context \
  --output build/emg-temporal/model
```

This variant uses 80 samples per channel and 80 MAV/RMS features per
prediction. It keeps the two original hidden layers and compares to
the three-gesture model on the same held-out repetitions.

For the paired augmented run, add `--augment-copies 2` and use
`--output build/emg-temporal-augmented/model`. Each training repetition
contributes its original recording and two copies with modest gain changes
and Gaussian noise. The split happens first. Repetitions 16–20 are used for
validation and 21–25 for testing, with the original recordings in both splits.
The int8 representative dataset also uses the original training recordings.

Each output directory contains:

| File | Purpose |
| --- | --- |
| `emg_model.keras` | Trained float model for Python |
| `emg_model_int8.tflite` | Integer-only model with one output score per trained class |
| `emg_model_data.cpp` / `.h` | Aligned C++ model byte array for firmware |
| `emg_preprocessing.h` | Recording mode, sample type, window length and stride for firmware |
| `metadata.json` | Labels, features, split IDs, quantization, provenance, metrics |
| `verification.csv` | Held-out sensor windows and expected desktop int8 outputs |

Use a new output directory to retain earlier experiments; training overwrites
model files in the selected directory. Keep metadata with its corresponding
weights. Verification vectors contain recorded EMG and should be treated like
the original recordings.

## Verify against this repository's runtime

```bash
build/emg-venv/bin/python -m unittest discover -s examples/emg_classifier -p 'test_*.py' -v

cmake -S . -B "build/host-$(uname -s)-$(uname -m)" \
  -DTFLM_BUILD_HOST=ON -DCMAKE_BUILD_TYPE=Release
cmake --build "build/host-$(uname -s)-$(uname -m)" --target emg_model_check --parallel 4
"build/host-$(uname -s)-$(uname -m)/emg_model_check" \
  build/emg-demo/artifacts/emg_model_int8.tflite \
  build/emg-demo/artifacts/verification.csv
```

Substitute `build/emg-recorded/artifacts` when checking recorded-data models.
The checker runs sensor samples through the C++ feature extractor and this repo's
TFLite Micro kernels, comparing against desktop outputs within two int8 steps.
It reports actual **host** tensor-arena use; RAM use and timing must also be
measured on the RP2040. A 32 kB arena is only an initial allocation budget.
For other acquisition modes append `FILTERED` or `PREPROCESSED` to the checker
command; see PYOMYO.md for a complete PREPROCESSED example.

## Robot integration contract

`emg_features.h` implements the same preprocessing as `data.py`. Use the exported
`emg_preprocessing.h` to select the buffer type, length and update stride. RAW
and FILTERED use 40 samples with a 10-sample stride; PREPROCESSED uses 10 samples
with a 2-sample stride. Reset the buffer after an interruption so it never
combines disconnected streams.

Feature order is **all eight MAV values, then all eight RMS values**. Both
groups are divided by 128 for RAW/FILTERED. PREPROCESSED uses
`log1p(feature) / log(65536)` for each feature. These fixed transforms need no
learned normalization parameters. The supplied C++ extractor promotes samples
before computing squares to avoid integer overflow.

For the eventual firmware:

1. Compile the exported `emg_model_data.cpp`, load `g_emg_model_data`, and register
   `FullyConnected` and `Softmax` in `MicroMutableOpResolver<2>`. The two hidden
   ReLU activations are fused into their fully connected operations.
2. Include the exported `emg_preprocessing.h`, fill an
   `EmgSample window[kEmgWindowSamples][emg::kChannels]`, and call
   `emg::ExtractFeatures(window, features, kEmgMode)`, then
   `emg::QuantizeFeatures(features, input->params.scale,
   input->params.zero_point, input->data.int8)`. Sensor samples are **not** already
   quantized model features, even when both use int8 storage.
3. Invoke the interpreter and select the largest output. Convert a score to a
   probability using `(score - output_zero_point) * output_scale` from the
   output tensor's parameters. Check initialization and inference failures.
4. Add confidence/stability rules, a stale-data stop, and bounded motor commands.
   Keep STOP responsive. Tune thresholds on recorded/live data and verify
   predictions before connecting them to moving motors.

The model predicts intent; robot firmware translates that intent into wheel
commands. It does not learn online or update its weights on the robot.

Export follows TensorFlow's
[full integer quantization workflow](https://ai.google.dev/edge/litert/models/post_training_integer_quant).
