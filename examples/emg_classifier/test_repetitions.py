"""Recording-boundary, label and NO_ACTION behavior checks without hardware."""

import csv
import tempfile
import unittest
from pathlib import Path

import numpy as np

from data import extract_features, make_windows
from decision import decide, make_policy
from pyomyo_input import PYOMYO_COLUMNS
from repetition_data import MOVEMENTS, read_repetitions, split_repetitions


class RepetitionTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        for label in MOVEMENTS:
            self.record(label)

    def record(self, label, value=10, gap=False):
        with (self.root / f"{label.lower()}.csv").open("w", newline="") as destination:
            writer = csv.writer(destination)
            writer.writerow(("Timestamp",) + PYOMYO_COLUMNS + ("movement", "rep", "sample"))
            for rep in range(1, 4):
                for index in range(50):
                    # The Myo dispatches paired samples with equal timestamps.
                    timestamp = 1000 + rep * 10 + (index // 2) * 0.01
                    writer.writerow([timestamp] + [value] * 8 +
                                    [label.lower(), rep, index + int(gap and index >= 25)])

    def test_rep_and_sample_are_distinct_and_splits_do_not_leak(self):
        trials, labels, audit = read_repetitions(self.root)
        self.assertEqual(labels, MOVEMENTS)
        self.assertFalse(audit["has_labeled_rest"])
        self.assertEqual(len(trials), 9)
        parts = split_repetitions(trials, [2], [3])
        for split, expected_rep in (("train", 1), ("validation", 2), ("test", 3)):
            self.assertEqual({t.rep for t in parts[split]}, {expected_rep})
            windows, targets, groups = make_windows(parts[split], "SIGNED_200HZ", with_groups=True)
            self.assertEqual(windows.shape, (6, 40, 8))
            self.assertEqual(len(groups), 6)
            self.assertEqual(set(targets), {0, 1, 2})
        with self.assertRaisesRegex(ValueError, "disjoint"):
            split_repetitions(trials, [2], [2])
        with self.assertRaisesRegex(ValueError, "missing"):
            split_repetitions(trials, [2], [4])

    def test_rest_is_added_only_when_explicitly_labeled(self):
        self.record("REST", value=1)
        trials, labels, audit = read_repetitions(self.root)
        self.assertEqual(labels, MOVEMENTS + ("REST",))
        self.assertTrue(audit["has_labeled_rest"])
        self.assertEqual(len([t for t in trials if t.label == labels.index("REST")]), 3)
        parts = split_repetitions(trials, [2], [3])
        for split in parts.values():
            self.assertEqual({t.label for t in split}, {0, 1, 2, 3})

    def test_confident_rest_is_a_no_action_decision_even_at_high_activity(self):
        labels = MOVEMENTS + ("REST",)
        features = extract_features(np.full((4, 40, 8), 20, dtype=np.int8), "RAW")
        policy = make_policy(features, np.arange(4), labels, "RAW")
        scores = np.array([[0.01, 0.01, 0.01, 0.97]])
        names, reasons, _, _ = decide(scores, features[:1], labels, "RAW", policy)
        self.assertEqual(names.tolist(), ["NO_ACTION"])
        self.assertEqual(reasons.tolist(), ["classified"])

    def test_temporal_features_keep_time_order_beyond_whole_window_summary(self):
        samples = np.repeat(np.array([2, -4, 8, -16], dtype=np.int8), 20)
        window = np.broadcast_to(samples[:, None], (80, 8))
        features = extract_features(np.stack((window, window[::-1])), "RAW",
                                    window_samples=80, temporal_bins=4)
        self.assertEqual(features.shape, (2, 80))
        np.testing.assert_array_equal(features[0, :16], features[1, :16])
        np.testing.assert_array_equal(features[0, 16::16] * 128, [2, 4, 8, 16])
        np.testing.assert_array_equal(features[1, 16::16] * 128, [16, 8, 4, 2])

    def test_movements_only_excludes_rest_recordings(self):
        self.record("REST", value=1)
        trials, labels, audit = read_repetitions(self.root, include_rest=False)
        self.assertEqual(labels, MOVEMENTS)
        self.assertEqual(len(trials), 9)
        self.assertNotIn("rest.csv", [Path(source["file"]).name for source in audit["sources"]])

    def test_augmentation_preserves_labels_and_indices_and_clips_int8(self):
        from augmentation import augment_raw_trials

        self.record("FIST", value=127, gap=True)
        trials, _, _ = read_repetitions(self.root, "RAW")
        original = next(trial for trial in trials if trial.trial_id.startswith("FIST/"))
        original.samples[:, 1] = 25  # Keep one channel away from saturation.
        samples_before = original.samples.copy()
        variants = augment_raw_trials([original], copies=2, seed=42)
        repeated = augment_raw_trials([original], copies=2, seed=42)
        self.assertEqual(len(variants), 2)
        self.assertFalse(np.array_equal(variants[0].samples, variants[1].samples))
        for variant, result in zip(variants, repeated):
            self.assertEqual((variant.label, variant.rep), (original.label, original.rep))
            np.testing.assert_array_equal(variant.indices, original.indices)
            np.testing.assert_array_equal(variant.samples, result.samples)
            self.assertEqual(variant.samples.dtype, np.int8)
            self.assertTrue(np.all(variant.samples > 0), "Large positive values must not wrap")
        np.testing.assert_array_equal(original.samples, samples_before)

    def test_recorded_sample_gaps_are_preserved(self):
        self.record("FIST", gap=True)
        trials, _, audit = read_repetitions(self.root)
        fist = [t for t in trials if t.trial_id.startswith("FIST/")]
        self.assertTrue(all(np.any(np.diff(t.indices) == 2) for t in fist))
        with self.assertRaisesRegex(ValueError, "No complete windows"):
            make_windows(fist, "SIGNED_200HZ")
        self.assertEqual(sum(r["sample_index_gaps"] for r in audit["repetitions"]), 3)

    def test_mode_and_sample_range_must_fit_recording(self):
        with self.assertRaisesRegex(ValueError, "Hz"):
            read_repetitions(self.root, "PREPROCESSED")
        self.record("FIST", value=128)
        with self.assertRaisesRegex(ValueError, "integer readings"):
            read_repetitions(self.root)

    def test_no_action_does_not_require_network_to_predict_rest(self):
        features = extract_features(np.full((3, 40, 8), 20, dtype=np.int8), "SIGNED_200HZ")
        policy = make_policy(features, np.arange(3), MOVEMENTS, "SIGNED_200HZ")
        self.assertFalse(policy["rest_is_trained_class"])
        self.assertFalse(policy["thresholds_validated_on_rest"])
        self.assertEqual(policy["output_states"], ["NO_ACTION"] + list(MOVEMENTS))
        # A silent window must reject even an overconfident network prediction.
        test_features = features.copy()
        test_features[0] = 0
        scores = np.array([[0.99, 0.005, 0.005], [0.4, 0.3, 0.3], [0.01, 0.98, 0.01]])
        names, reasons, _, _ = decide(scores, test_features, MOVEMENTS, "SIGNED_200HZ", policy)
        self.assertEqual(names.tolist(), ["NO_ACTION", "NO_ACTION", "WRIST_EXTENSION"])
        self.assertEqual(reasons.tolist(), ["low_activity", "low_confidence", "classified"])


if __name__ == "__main__":
    unittest.main()
