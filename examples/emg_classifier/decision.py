"""An explicit NO_ACTION fallback; rest detection needs labeled rest to validate."""

import numpy as np

from data import CHANNELS


def activity_rms(features, mode):
    channel_rms = np.asarray(features)[..., CHANNELS:].astype(np.float64)
    channel_rms = np.expm1(channel_rms * np.log(65536.0)) if mode == "PREPROCESSED" else channel_rms * 128.0
    return np.sqrt(np.mean(channel_rms * channel_rms, axis=-1))


def make_policy(features, targets, labels, mode, min_confidence=0.8):
    activity = activity_rms(features, mode)
    movement_indices = [i for i, name in enumerate(labels) if name != "NO_ACTION"]
    # Provisional threshold from MOVEMENT TRAINING data only. It cannot measure
    # rest false positives, and deliberately stays below most active examples.
    lower_activity = min(float(np.quantile(activity[targets == i], 0.05)) for i in movement_indices)
    return {
        "output_states": ["NO_ACTION"] + [name for name in labels if name != "NO_ACTION"],
        "min_confidence": min_confidence,
        "min_activity_rms": 0.5 * lower_activity,
        "no_action_is_trained_class": "NO_ACTION" in labels,
        "threshold_method": "half_minimum_per_movement_training_5th_percentile_rms",
        "thresholds_validated_on_rest": False,
        "note": "Low activity or low confidence returns NO_ACTION. Without labeled rest, "
                "this is a provisional rejection rule, not learned or validated rest recognition.",
    }


def decide(probabilities, features, labels, mode, policy):
    probabilities = np.atleast_2d(probabilities)
    best = probabilities.argmax(axis=1)
    confidence = probabilities.max(axis=1)
    activity = np.atleast_1d(activity_rms(features, mode))
    names = np.asarray(labels)[best].astype(object)
    reasons = np.full(len(best), "classified", dtype=object)
    uncertain = confidence < policy["min_confidence"]
    quiet = activity < policy["min_activity_rms"]
    names[uncertain | quiet] = "NO_ACTION"
    reasons[uncertain] = "low_confidence"
    reasons[quiet] = "low_activity"
    return names, reasons, confidence, activity
