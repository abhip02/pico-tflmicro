"""Small, label-preserving variations of eight-channel Myo RAW trials."""

from dataclasses import replace

import numpy as np

TRIAL_GAIN = (0.85, 1.15)
CHANNEL_GAIN = (0.95, 1.05)
NOISE_STD = 1.5  # In RAW int8 counts.


def augment_raw_trials(trials, copies, seed):
    """Return copies for training only, preserving channel order and gaps."""
    if copies < 0:
        raise ValueError("Augmentation copies must be nonnegative")
    rng = np.random.default_rng(seed)
    variants = []
    for trial in trials:
        if trial.mode != "RAW" or trial.samples.dtype != np.int8:
            raise ValueError("Augmentation requires RAW int8 trials")
        for _ in range(copies):
            gain = rng.uniform(*TRIAL_GAIN) * rng.uniform(*CHANNEL_GAIN, size=trial.samples.shape[1])
            noisy = trial.samples * gain + rng.normal(0, NOISE_STD, size=trial.samples.shape)
            samples = np.clip(np.rint(noisy), -128, 127).astype(np.int8)
            variants.append(replace(trial, samples=samples))
    return variants
