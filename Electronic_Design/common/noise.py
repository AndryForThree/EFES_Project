"""Input-noise spectra, referred to the input of the anti-aliasing filter."""

from dataclasses import dataclass
import math

import numpy as np


@dataclass(frozen=True)
class NoiseSpectrum:
    rms: float | None = None
    fc: float | None = None
    frequencies: tuple = ()
    densities: tuple = ()

    def psd(self, frequency):
        """Two-sided PSD in V²/Hz; mask input is one-sided ASD in V/sqrt(Hz)."""
        frequency = np.abs(np.asarray(frequency, dtype=float))
        if self.frequencies:
            asd = np.interp(frequency, self.frequencies, self.densities, right=0.0)
            return asd ** 2 / 2
        # Integral over ALL frequencies is rms². This Lorentzian noise shape
        # is a modeling assumption, not inferred from a signal-bandwidth spec.
        return (self.rms ** 2 / (math.pi * self.fc)) / (1 + (frequency / self.fc) ** 2)

    def has_power(self, lower, upper):
        if not self.frequencies:
            return True
        for left, right, a, b in zip(self.frequencies, self.frequencies[1:],
                                      self.densities, self.densities[1:]):
            if max(lower, left) < min(upper, right) and (a > 0 or b > 0):
                return True
        return False

    def aliases_into_band(self, bandwidth, fs, replicas):
        return any(self.has_power(k * fs - bandwidth, k * fs + bandwidth)
                   for k in range(1, replicas + 1))


def first_order_noise(rms, fc):
    for name, value in (("NOISE_RMS", rms), ("NOISE_FC", fc)):
        if not math.isfinite(value) or value <= 0:
            raise ValueError(f"{name} must be finite and greater than zero")
    return NoiseSpectrum(rms=rms, fc=fc)


def parse_noise_mask(specification):
    # Interpolate ASD linearly in frequency. Requiring an explicit zero final
    # point makes the assumed finite support visible rather than inventing a tail.
    try:
        points = [tuple(float(value) for value in point.split(":"))
                  for point in specification.split(",")]
        if any(len(point) != 2 for point in points):
            raise ValueError
        frequencies, densities = zip(*points)
    except (ValueError, TypeError):
        raise ValueError("NOISE_MASK must use Hz:V/sqrt(Hz) pairs, e.g. 0:1e-5,30000:1e-5,40000:0") from None
    if len(points) < 2 or not all(math.isfinite(value) for point in points for value in point):
        raise ValueError("NOISE_MASK needs at least two finite frequency:density pairs")
    if frequencies[0] != 0 or any(b <= a for a, b in zip(frequencies, frequencies[1:])):
        raise ValueError("NOISE_MASK frequencies must start at 0 and strictly increase")
    if any(value < 0 for value in densities) or not any(value > 0 for value in densities):
        raise ValueError("NOISE_MASK densities must be nonnegative with at least one positive value")
    if densities[-1] != 0:
        raise ValueError("NOISE_MASK must end with an explicit zero density; noise is zero beyond that frequency")
    return NoiseSpectrum(frequencies=frequencies, densities=densities)
