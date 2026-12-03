# Live ASCII Myo inference

The partner's nRF52840 already sends `counter,ch0,...,ch7\n` at 230400 baud
to UART0 RX GP29. Keep that firmware and the frozen RAW model unchanged.
Use the existing 40-sample window, 10-sample stride, features and int8 model.
All robot motor outputs remain low.

1. Add a host replay regression for the actual ASCII format, cadence, counter
   discontinuities and all 150 saved model verification windows. Confirm failure.
2. Adapt validated ASCII samples to the existing stream windowing. Reset on
   malformed input, gaps, counter restarts, stale data and UART loss. Test timeout,
   partial frames and sequence wrap directly.
3. Build `emg_stream_ascii.uf2` at 230400 baud. Print model initialization,
   predictions, class probabilities, inference duration and one-second input health.
4. Add a Mac serial logger with port listing, readable output, raw transcript and
   prediction CSV. Exercise logging with a real pseudo-terminal input.
5. Update build scripts and live-use instructions. Run host tests and cross-compile
   firmware. Hardware validation requires the robot to be attached; no board is
   currently visible. Do not claim measured on-device performance from host tests.
