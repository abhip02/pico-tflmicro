import json
from pathlib import Path
import tempfile
import unittest

from train import validate_initial_model


class InitialModelTest(unittest.TestCase):
    def test_initial_weights_require_matching_labels_and_preprocessing(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'emg_model.keras'
            path.touch()
            metadata = {'labels': ['FIST', 'WRIST_EXTENSION', 'WRIST_FLEXION', 'REST'],
                        'preprocessing_profile': 'RAW', 'window_samples': 80, 'temporal_bins': 4}
            meta = path.with_name('metadata.json')
            meta.write_text(json.dumps(metadata))
            validate_initial_model(path, metadata['labels'], 'RAW', 80, 4)
            with self.assertRaisesRegex(ValueError, 'preprocessing'):
                validate_initial_model(path, metadata['labels'], 'RAW', 40, 0)
            with self.assertRaisesRegex(ValueError, 'labels'):
                validate_initial_model(path, metadata['labels'][:3], 'RAW', 80, 4)


if __name__ == '__main__':
    unittest.main()
