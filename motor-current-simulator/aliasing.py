"""Ripple harmonics, sampling fold and useful-band classification.

The motor current ripple is modeled as a triangle wave at f_pwm. Its
harmonics sit at k*f_pwm with amplitude |sin(pi*k*D)|/k^2. Sampling at fs
folds each harmonic into 0..fs/2. A harmonic folded exactly to 0 Hz becomes
a constant offset (DC), not noise.
"""

from dataclasses import dataclass
import math

import numpy as np


@dataclass(frozen=True)
class Harmonic:
    order: int
    frequency: float
    amplitude: float
    alias: float

    @property
    def is_dc(self):
        return self.alias == 0.0

    def in_band(self, bandwidth):
        return not self.is_dc and self.alias < bandwidth


def fold(frequency, fs):
    """Fold a frequency into [0, fs/2]; exact multiples of fs return 0."""
    remainder = frequency % fs
    if remainder < 1e-9 * fs or fs - remainder < 1e-9 * fs:
        return 0.0
    return min(remainder, fs - remainder)


def harmonics(f_pwm, duty, amplitude, max_order, fs):
    """Ripple harmonics up to max_order with |sin(pi*k*D)|/k^2 envelope."""
    if not 0 < duty < 1:
        raise ValueError("duty must be between 0 and 1")
    result = []
    for order in range(1, max_order + 1):
        level = amplitude * abs(math.sin(math.pi * order * duty)) / (order * order)
        if level < 1e-6 * amplitude:
            continue
        frequency = order * f_pwm
        result.append(Harmonic(order, frequency, level, fold(frequency, fs)))
    return result


def summary(items, fs, f_pwm, bandwidth):
    """Counts and RMS levels for in-band noise and DC offset."""
    dc = [item for item in items if item.is_dc]
    in_band = [item for item in items if item.in_band(bandwidth)]
    rms = lambda group: math.sqrt(sum(item.amplitude ** 2 / 2 for item in group))
    return {
        "dc_count": len(dc),
        "band_count": len(in_band),
        "dc_rms": rms(dc),
        "band_rms": rms(in_band),
        "ratio": fs / f_pwm,
        "delta_hz": abs(fs - f_pwm),
    }


def triangle(time, f_pwm, duty, amplitude):
    """Asymmetric triangle wave with the given duty and semi-amplitude."""
    period = 1 / f_pwm
    phase = np.mod(np.asarray(time, dtype=float), period) / period
    rising = -amplitude + 2 * amplitude * phase / duty
    falling = amplitude - 2 * amplitude * (phase - duty) / (1 - duty)
    return np.where(phase < duty, rising, falling)
