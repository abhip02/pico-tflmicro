# Using pyomyo recordings

The adapters were checked against PerlinWarp/pyomyo commit
`d3e6720fe0c3996d37b48bc195d977052d1a59f9`. Its checked-in `vals0.dat` through
`vals9.dat` files are empty placeholders, so they do not provide real training
data. The formats below come from the code that writes and reads the files.

## What its EMG data looks like

The [EMG callback](https://github.com/PerlinWarp/pyomyo/blob/d3e6720fe0c3996d37b48bc195d977052d1a59f9/src/pyomyo/pyomyo.py)
receives `handler(emg, movement)`. `emg` is eight channel readings, for example
`(-5, 3, 12, -8, 2, 7, -1, 4)` in RAW mode. These example values are illustrative,
not a recording. `movement` is protocol metadata, **not a gesture label**.
The signed-data path splits each 16-byte payload into two eight-channel samples
and calls the handler twice; the adapter accepts one callback at a time.

The [data collector](https://github.com/PerlinWarp/pyomyo/blob/d3e6720fe0c3996d37b48bc195d977052d1a59f9/examples/data_collector.py)
saves a normal CSV without labels, timestamps, sessions or trial boundaries:

```csv
Channel_1,Channel_2,Channel_3,Channel_4,Channel_5,Channel_6,Channel_7,Channel_8
12,18,95,107,21,10,7,13
14,17,101,99,23,9,8,15
```

These values are also illustrative. Crucially, the collector defaults to
**PREPROCESSED**, whereas the multithreading example selects **FILTERED**.
File headers alone cannot identify which mode was recorded. Use the setting
from the acquisition code, not a guess based on the numbers.

| Acquisition mode | Readings | Rate | Window / update step | Feature scaling |
| --- | --- | --- | --- | --- |
| RAW | Signed int8, −128…127 | 200 Hz | 40 / 10 samples (200 / 50 ms) | MAV and RMS divided by 128 |
| FILTERED | Signed int8, −128…127 | 200 Hz | 40 / 10 samples (200 / 50 ms) | MAV and RMS divided by 128 |
| PREPROCESSED | Rectified/filtered, unsigned 16-bit container | 50 Hz | 10 / 2 samples (200 / 40 ms) | `log1p(MAV or RMS) / log(65536)` |

The PREPROCESSED log transform is our feature choice, not a transformation
performed by pyomyo. It preserves differences among small values while accepting
the complete uint16 range without clipping. No mode is converted into another:
preprocessed data cannot be converted back into raw muscle signals. Train a
separate model for the mode you will use live. The network remains 16 → 32 → 16 → 5.

## Train directly on the collector's CSVs

Create a manifest listing the label, session and trial for each file. Start from
[pyomyo_manifest.example.csv](pyomyo_manifest.example.csv). Paths are relative to
the manifest's directory; change them to your actual recordings. One file must
contain a single uninterrupted held gesture, or provide `start_row,stop_row`
to select its steady portion (zero-based data rows, excluding the header, with
an exclusive stop). Add a row for each repetition.

For example, keep a manifest at `examples/emg_classifier/data/pyomyo/manifest.csv`:

```csv
file,session_id,trial_id,label,mode
session1/forward.csv,wearer1_session1,forward_01,FORWARD,PREPROCESSED
session1/stop.csv,wearer1_session1,stop_01,STOP,PREPROCESSED
```

The two rows only illustrate the format. As with the original training path,
collect all five commands in separate training, validation and test sessions.
The example manifest includes all required command/session combinations.

With the environment from [README.md](README.md) installed:

```bash
build/emg-venv/bin/python examples/emg_classifier/train.py \
  --pyomyo-manifest examples/emg_classifier/data/pyomyo/manifest.csv \
  --mode PREPROCESSED \
  --validation-session wearer1_session2 \
  --test-session wearer1_session3 \
  --output build/emg-pyomyo/artifacts
```

For RAW collection, set the collector itself to `emg_mode.RAW`, put `RAW` in
the manifest and pass `--mode RAW`. Use the same approach for FILTERED.
Simply changing the manifest does not change already-recorded data.

The importer preserves channel order (`Channel_1` → `ch0`, etc.), validates
sample ranges without silently casting uint16 to int8, and rejects overlapping
reuse of the same source-file rows. The files have no timestamps or sequence
numbers: use separate trials after any known pause or interruption. Missing
samples and boundaries cannot be reconstructed from these CSVs alone.

To inspect or share the normalized training CSV first, conversion is also available:

```bash
build/emg-venv/bin/python examples/emg_classifier/pyomyo_input.py \
  --manifest examples/emg_classifier/data/pyomyo/manifest.csv \
  --mode PREPROCESSED \
  --output examples/emg_classifier/data/converted.csv
```

This adds the usual session/trial/index/label fields and a `mode` column.
Training that CSV requires the same `--mode PREPROCESSED`. Use either the
manifest or the converted CSV as the training input, not both copies.

## Binary classifier recordings: vals0.dat … vals9.dat

Despite the README's loose description of NumPy arrays,
[Classifier.py](https://github.com/PerlinWarp/pyomyo/blob/d3e6720fe0c3996d37b48bc195d977052d1a59f9/src/pyomyo/Classifier.py)
actually writes raw little-endian `struct.pack('<8H', *emg)` records: eight
unsigned 16-bit values per row, 16 bytes per sample, with no NumPy file header.
Its default acquisition mode is PREPROCESSED. These are not `.npy` files.

It appends samples to one file per numeric class. The numeric class has no
universal gesture meaning; assign your desired command in the manifest. It also
discards the boundaries between key presses and recording sessions. To use these
files for this windowed model, you must know the original boundaries and supply
a range for each uninterrupted trial:

```csv
file,session_id,trial_id,label,mode,start_row,stop_row
session1/vals2.dat,wearer1_session1,forward_01,FORWARD,PREPROCESSED,0,100
session1/vals2.dat,wearer1_session1,forward_02,FORWARD,PREPROCESSED,100,200
```

Those offsets are examples, not boundaries to assume. If you do not know the
boundaries, collect fresh individual CSV trials; arbitrarily slicing an appended
class file does not recover time continuity. The importer requires explicit
ranges for `.dat` and rejects empty/truncated files.

## Process the live callback

Your partner can reuse the same feature extraction in their acquisition code.
Run this import from `examples/emg_classifier`, or add that directory to their
Python import path:

```python
from pyomyo import Myo, emg_mode
from pyomyo_input import PyomyoWindow

# Select the mode recorded in the trained model's metadata.json.
window = PyomyoWindow("PREPROCESSED")
m = Myo(mode=emg_mode.PREPROCESSED)

def handle_emg(emg, movement):
    features = window(emg, movement)
    if features is not None:
        # Shape (16,): ready for the model's input quantization.
        print(features)

m.add_emg_handler(handle_emg)
m.connect()
try:
    while True:
        m.run()
finally:
    m.disconnect()
```

Pass each returned feature vector through `quantize_features` using the int8
model input's scale and zero point, then invoke the model, as in `train.py`.
Call `window.reset()` after an interruption/reconnect. Invalid samples also
clear the buffer and raise an error. A callback counter cannot detect packet
loss, so the acquisition code must handle connection state.

## Try the upstream format without hardware

```bash
build/emg-venv/bin/python examples/emg_classifier/generate_demo_data.py \
  --pyomyo --mode PREPROCESSED --output build/emg-pyomyo-demo/manifest.csv

build/emg-venv/bin/python examples/emg_classifier/train.py \
  --pyomyo-manifest build/emg-pyomyo-demo/manifest.csv \
  --mode PREPROCESSED \
  --validation-session synthetic_validation --test-session synthetic_test \
  --output build/emg-pyomyo-demo/artifacts --synthetic
```

This creates **artificial** data with the upstream column layout, not recordings
from the repository. Compile the host checker as in README.md and pass its mode:

```bash
"build/host-$(uname -s)-$(uname -m)/emg_model_check" \
  build/emg-pyomyo-demo/artifacts/emg_model_int8.tflite \
  build/emg-pyomyo-demo/artifacts/verification.csv PREPROCESSED
```

Each export also includes `emg_preprocessing.h` with the mode, sample type,
window length and stride for firmware. Include it alongside `emg_features.h`:

```cpp
EmgSample samples[kEmgWindowSamples][emg::kChannels];
// Fill samples with consecutive readings, then:
float features[emg::kFeatureCount];
emg::ExtractFeatures(samples, features, kEmgMode);
```

Preprocessed input requires uint16 transport/buffering. Quantized network input
and output remain int8 in every mode. This work does not connect to a Myo or
enable robot motors; hardware timing and real gesture recognition remain to test.
