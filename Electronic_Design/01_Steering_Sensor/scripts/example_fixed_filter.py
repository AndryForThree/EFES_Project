"""Evaluate a second-order analog filter at a fixed cutoff."""

import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from common.filter_calculations import evaluate_filter
from common.noise import first_order_noise
from common.report_output import copy_report_outputs


# Design parameters
ORDER = 2
FC = 1316.9
FB = 60
FS = 10000
BITS = 10
VREF = 3.3
SIGNAL_AMPLITUDE = 0.7
NOISE_RMS = 0.0025
NOISE_FC = 30000
MAX_REPLICAS = 5

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None


if __name__ == "__main__":
    result = evaluate_filter(
        order=ORDER,
        fc=FC,
        fb=FB,
        fs=FS,
        bits=BITS,
        vref=VREF,
        signal_amplitude=SIGNAL_AMPLITUDE,
        noise_spectrum=first_order_noise(rms=NOISE_RMS, fc=NOISE_FC),
        max_replicas=MAX_REPLICAS,
    )
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    destination = OUTPUT_DIR / "fixed_analog_filter_metrics.json"
    destination.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    copy_report_outputs([destination], REPORT_OUTPUT_DIR)
    print(f"Total SNR: {result['snr_total']:.3f} dB")
