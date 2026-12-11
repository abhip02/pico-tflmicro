"""Training commands, acceptance checks, and recorded subprocess execution."""
import json
import csv
from collections import defaultdict
import math
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

from capture import LABELS


def stable_action_gate(path, min_recall=0.70, max_rest_movement=0.05):
    """Replay the firmware's three-confirmation rule on ordered held-out trials."""
    totals, correct = defaultdict(int), defaultdict(int)
    previous_trial = candidate = stable = None
    count = 0
    with Path(path).open() as source:
        for row in csv.DictReader(source):
            if row['trial'] != previous_trial:
                candidate = stable = 'NO_ACTION'
                count = 0
                previous_trial = row['trial']
            action, actual = row['action'], row['actual']
            if action not in (*LABELS[:3], 'NO_ACTION') or actual not in LABELS:
                raise ValueError('Unknown action in held-out predictions')
            if action == 'NO_ACTION':
                candidate = stable = 'NO_ACTION'
                count = 0
            else:
                if action != candidate:
                    candidate, count = action, 0
                count = min(count + 1, 3)
                if count >= 3:
                    stable = action
            totals[actual] += 1
            correct[actual] += stable == ('NO_ACTION' if actual == 'REST' else actual)
    recalls = {label: correct[label] / totals[label] if totals[label] else 0 for label in LABELS}
    if min(recalls.values()) < min_recall or 1 - recalls['REST'] > max_rest_movement:
        raise ValueError(f'Drive validation failed for confirmed stable actions: {recalls}')
    return recalls


def training_command(root, recordings, model, *, repetitions=4, architecture='basic',
                     epochs=80, copies=2, initial_model=None):
    command = [sys.executable, str(root / 'examples/emg_classifier/train.py'),
               '--repetition-data', str(recordings), '--mode', 'RAW', '--include-rest',
               '--validation-reps', str(repetitions - 1), '--test-reps', str(repetitions),
               '--output', str(model), '--epochs', str(epochs), '--batch-size', '64',
               '--augment-copies', str(copies)]
    if architecture == 'deep':
        command += ['--extra-dense-units', '16']
    elif architecture == 'temporal':
        command += ['--temporal-context']
    elif architecture != 'basic':
        raise ValueError(f'Unknown architecture: {architecture}')
    if initial_model:
        command += ['--initial-model', str(initial_model)]
    return command


def quality_gate(metadata, min_accuracy=0.85, min_recall=0.70, max_rest_movement=0.05):
    """Judge held-out original int8 windows, including the actual action policy."""
    if (metadata.get('labels') != list(LABELS) or
            metadata.get('preprocessing_profile') != 'RAW' or
            metadata.get('dataset_kind') != 'recorded_emg'):
        raise ValueError('Model validation requires real RAW recordings of all four classes')
    try:
        result = {}
        for key in ('int8_test', 'decision_test'):
            matrix = metadata['metrics'][key]['confusion_matrix_actual_rows_predicted_columns']
            if len(matrix) != 4 or any(len(row) != 4 for row in matrix):
                raise ValueError('Expected a four-class confusion matrix')
            if any(not math.isfinite(v) or v < 0 for row in matrix for v in row):
                raise ValueError('Invalid confusion matrix')
            totals = [sum(row) for row in matrix]
            if not all(totals):
                raise ValueError('Missing held-out class')
            recalls = [matrix[i][i] / totals[i] for i in range(4)]
            accuracy = sum(matrix[i][i] for i in range(4)) / sum(totals)
            if accuracy < min_accuracy or min(recalls) < min_recall:
                raise ValueError(f'{key}: accuracy={accuracy:.1%}, per-class recall={recalls}')
            result[key] = {'accuracy': accuracy, 'recalls': recalls}
        rest_error = metadata['metrics']['decision_test']['false_action_rate_on_labeled_rest']
        if rest_error is None or not math.isfinite(rest_error) or not 0 <= rest_error <= max_rest_movement:
            raise ValueError(f'REST movement rate={rest_error}; maximum={max_rest_movement}')
        result['accuracy'] = result['int8_test']['accuracy']
        result['rest_false_action_rate'] = rest_error
        return result
    except (KeyError, TypeError, ValueError, ZeroDivisionError) as error:
        raise ValueError(f'Model validation failed; firmware was not flashed: {error}') from error


def run_command(command, log, timeout, *, cwd=None):
    if timeout <= 0:
        raise TimeoutError('Demo time budget exhausted before the next stage')
    log = Path(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    print(f'Running {Path(command[0]).name}; log: {log}', flush=True)
    with log.open('w') as destination:
        destination.write(json.dumps([str(v) for v in command]) + '\n')
        destination.flush()
        process = subprocess.Popen([str(v) for v in command], cwd=cwd, stdout=destination,
                                   stderr=subprocess.STDOUT, start_new_session=True)
        try:
            while True:
                remaining = timeout - (time.monotonic() - started)
                if remaining <= 0:
                    raise TimeoutError(f'Stage timed out; see {log}')
                try:
                    code = process.wait(timeout=min(10, remaining))
                    break
                except subprocess.TimeoutExpired:
                    print(f'  Still running ({time.monotonic() - started:.0f}s); details in {log.name}', flush=True)
            if code:
                tail = '\n'.join(log.read_text(errors='replace').splitlines()[-12:])
                raise RuntimeError(f'Command exited {code}; see {log}\n{tail}')
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait()
    return time.monotonic() - started
