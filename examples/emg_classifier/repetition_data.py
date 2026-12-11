"""Load Timestamp, Channel_1..8, movement, rep, sample recordings."""

import csv
import hashlib
from collections import defaultdict
from pathlib import Path

import numpy as np

from data import CHANNELS, Trial, get_profile, validate_samples
from pyomyo_input import PYOMYO_COLUMNS

MOVEMENTS = ("FIST", "WRIST_EXTENSION", "WRIST_FLEXION")
REST_NAMES = {"REST", "NONE", "NO_ACTION", "IDLE", "RELAXED"}


def read_repetitions(directory, mode="SIGNED_200HZ", *, include_rest=True):
    """Treat each rep as one recording; never infer rest labels from amplitude."""
    profile = get_profile(mode)
    paths = sorted(Path(directory).glob("*.csv"))
    if not paths:
        raise ValueError(f"No CSV recordings found in {directory}")
    groups = defaultdict(list)
    sources = []
    for path in paths:
        used = False
        with path.open(newline="") as source:
            reader = csv.DictReader(source)
            missing = set(PYOMYO_COLUMNS + ("Timestamp", "movement", "rep", "sample")) - set(reader.fieldnames or ())
            if missing:
                raise ValueError(f"{path}: missing columns {sorted(missing)}")
            for line, row in enumerate(reader, 2):
                try:
                    movement = row["movement"].strip().upper()
                    if movement in REST_NAMES:
                        movement = "REST"
                    if movement not in MOVEMENTS + ("REST",):
                        raise ValueError(f"unrecognized movement {movement!r}")
                    if movement == "REST" and not include_rest:
                        continue
                    rep, sample = int(row["rep"]), int(row["sample"])
                    timestamp = float(row["Timestamp"])
                    if rep < 1 or sample < 0 or not np.isfinite(timestamp):
                        raise ValueError("expected positive rep, nonnegative sample and finite timestamp")
                    values = [int(row[column]) for column in PYOMYO_COLUMNS]
                    key = (movement, rep)
                    if groups[key]:
                        previous = groups[key][-1]
                        if sample <= previous[0] or timestamp < previous[1]:
                            raise ValueError("samples must increase and timestamps must not go backwards within a rep")
                    groups[key].append((sample, timestamp, values))
                    used = True
                except (ValueError, TypeError, AttributeError) as error:
                    raise ValueError(f"{path}:{line}: {error}") from error
        if used:
            sources.append({"file": str(path), "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    observed = {movement for movement, _ in groups}
    if not set(MOVEMENTS).issubset(observed):
        raise ValueError(f"Missing movements: {sorted(set(MOVEMENTS) - observed)}")
    labels = MOVEMENTS + (("REST",) if "REST" in observed else ())
    trials, audit = [], []
    for (movement, rep), rows in sorted(groups.items()):
        indices = np.asarray([row[0] for row in rows], dtype=np.int64)
        timestamps = np.asarray([row[1] for row in rows])
        samples = validate_samples([row[2] for row in rows], mode)
        if len(rows) < profile.window_samples or timestamps[-1] <= timestamps[0]:
            raise ValueError(f"{movement} rep {rep}: too few samples or no positive recording duration")
        duration = float(timestamps[-1] - timestamps[0])
        rate = float((len(rows) - 1) / duration)
        if not 0.8 * profile.sample_rate_hz <= rate <= 1.2 * profile.sample_rate_hz:
            raise ValueError(f"{movement} rep {rep}: observed {rate:.1f} Hz does not match {mode}")
        # Batched callbacks share timestamps. Only substantial pauses split a
        # rep into segments; all its segments still belong to the same split.
        pauses = np.flatnonzero(np.diff(timestamps) > 0.1) + 1
        for segment_id, positions in enumerate(np.split(np.arange(len(rows)), pauses)):
            trials.append(Trial("recorded_session", f"{movement}/rep_{rep:02d}/segment_{segment_id}",
                                labels.index(movement), indices[positions], samples[positions], mode, rep))
        x = samples.astype(np.float64)
        audit.append({
            "label": movement, "rep": rep, "samples": len(rows),
            "duration_seconds": duration, "observed_sample_rate_hz": rate,
            "sample_index_gaps": int(np.sum(np.diff(indices) != 1)),
            "timestamp_pauses": len(pauses),
            "channel_rms": np.sqrt(np.mean(x * x, axis=0)).tolist(),
            "saturation_fraction": float(np.mean((samples == profile.minimum) | (samples == profile.maximum))),
        })
    return trials, labels, {"sources": sources, "repetitions": audit,
                           "has_labeled_rest": "REST" in observed}


def split_repetitions(trials, validation_reps, test_reps):
    validation, test = set(validation_reps), set(test_reps)
    if not validation or not test or validation & test:
        raise ValueError("Validation and test repetition sets must be nonempty and disjoint")
    parts = {"train": [], "validation": [], "test": []}
    for label in {trial.label for trial in trials}:
        present = {trial.rep for trial in trials if trial.label == label}
        if not (validation | test).issubset(present):
            raise ValueError(f"Class {label} is missing requested validation/test repetitions")
        if not present - validation - test:
            raise ValueError(f"No training repetitions remain for class {label}")
    for trial in trials:
        name = "validation" if trial.rep in validation else "test" if trial.rep in test else "train"
        parts[name].append(trial)
    return parts
