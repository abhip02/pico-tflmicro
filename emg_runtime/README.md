# Imported EMG runtime

Imported from `origin/new-model`, commit `d517d32b7817b7797317fcff3c6efd2c9ddac52d`.
`provenance.json` records hashes; every file under `models/` retains the branch's
exact bytes. The robot5 targets link only `emg_robot5_model_data.cpp`.

The runtime processes 52 RAW samples × 8 channels into the backbone's
`[1,52,8,4]` int8 input. Its `[1,1,8,12]` output is a 96-element embedding.
The supplied 96 → 48 → 5 floating-point head, adapted by the branch's
orientation alignment and on-device LDA calibration, produces five logits.
This integration exposes their softmax scores as `EmgOutput::probabilities`.

Integration changes to `emg_classifier.cpp/.h` validate the model descriptor,
FlatBuffer, input/output shapes and scales; expose scores and error status;
reset interrupted windows/recordings; and reject failed calibration/inference.
Timing claims in the imported comments are not used as measured results.

`EmgCalibClassifier.lf` is retained as an upstream reference. The new firmware
uses the Pico C++ entry point in `examples/emg_robot5/main.cpp`, with OLED
calibration prompts, USB controls, and terminal inference. See the
[build and usage guide](../examples/emg_robot5/README.md).
