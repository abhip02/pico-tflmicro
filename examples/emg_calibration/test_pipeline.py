import json
import csv
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from pipeline import quality_gate, run_command, training_command, stable_action_gate


class PipelineTest(unittest.TestCase):
    def metadata(self):
        return {'dataset_kind': 'recorded_emg', 'labels': ['FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION', 'REST'],
                'preprocessing_profile': 'RAW', 'metrics': {
                    'int8_test': {'confusion_matrix_actual_rows_predicted_columns': [[20, 0, 0, 0], [0, 20, 0, 0], [0, 0, 20, 0], [0, 0, 0, 20]]},
                    'decision_test': {'labels': ['NO_ACTION', 'FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION'],
                                      'confusion_matrix_actual_rows_predicted_columns': [[20, 0, 0, 0], [0, 20, 0, 0], [0, 0, 20, 0], [0, 0, 0, 20]],
                                      'false_action_rate_on_labeled_rest': 0.0}}}

    def test_gate_checks_every_class_and_actual_actions(self):
        m = self.metadata()
        self.assertEqual(quality_gate(m)['accuracy'], 1.0)
        m['metrics']['int8_test']['confusion_matrix_actual_rows_predicted_columns'][2] = [20, 0, 0, 0]
        with self.assertRaisesRegex(ValueError, 'validation'):
            quality_gate(m)
        m = self.metadata()
        m['metrics']['decision_test']['confusion_matrix_actual_rows_predicted_columns'][1] = [20, 0, 0, 0]
        with self.assertRaisesRegex(ValueError, 'validation'):
            quality_gate(m)
        m = self.metadata()
        m['metrics']['decision_test']['false_action_rate_on_labeled_rest'] = 0.2
        with self.assertRaises(ValueError):
            quality_gate(m)

    def test_gate_refuses_missing_rest_synthetic_and_nan(self):
        for mutate in [lambda m: m['labels'].pop(),
                       lambda m: m.update(dataset_kind='synthetic_pipeline_check'),
                       lambda m: m['metrics']['decision_test'].update(false_action_rate_on_labeled_rest=float('nan'))]:
            m = self.metadata()
            mutate(m)
            with self.assertRaises(ValueError):
                quality_gate(m)

    def test_training_uses_independent_last_two_repetitions_and_four_class_temporal(self):
        cmd = training_command(Path('/repo'), Path('/recordings'), Path('/model'),
                               repetitions=5, architecture='temporal', epochs=40, copies=2)
        self.assertIn('--include-rest', cmd)
        self.assertIn('--temporal-context', cmd)
        self.assertEqual(cmd[cmd.index('--validation-reps') + 1], '4')
        self.assertEqual(cmd[cmd.index('--test-reps') + 1], '5')

    def test_failed_command_retains_log_and_blocks_caller(self):
        with tempfile.TemporaryDirectory() as temp:
            log = Path(temp) / 'failed.log'
            with self.assertRaises(RuntimeError):
                run_command([sys.executable, '-c', 'print("failed-stage"); raise SystemExit(7)'], log, 5)
            self.assertIn('failed-stage', log.read_text())

    def test_drive_gate_requires_confirmed_movement_not_just_window_accuracy(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'predictions.csv'
            def write(actions):
                with path.open('w', newline='') as f:
                    writer = csv.writer(f)
                    writer.writerow(['trial', 'actual', 'action'])
                    for label in ('FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION', 'REST'):
                        for i in range(30):
                            action = 'NO_ACTION' if label == 'REST' or not actions[i % len(actions)] else label
                            writer.writerow([label + '/rep_4/segment_0', label, action])
            write([True])
            self.assertGreater(stable_action_gate(path)['FIST'], 0.9)
            write([True, True, False])
            with self.assertRaisesRegex(ValueError, 'stable'):
                stable_action_gate(path)


if __name__ == '__main__':
    unittest.main()
