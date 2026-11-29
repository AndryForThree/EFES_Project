"""Shared numerical engine for filter design and fixed-filter bandwidth analysis."""

from functools import lru_cache
import math
import warnings

import numpy as np
from scipy import integrate, optimize, signal


def _positive(name, value):
    if not math.isfinite(value) or value <= 0:
        raise ValueError(f"{name} must be finite and greater than zero")


def _integer(name, value):
    if isinstance(value, bool) or not isinstance(value, (int, np.integer)) or value < 1:
        raise ValueError(f"{name} must be a positive integer")


def _band(fb, fs):
    _positive("fb", fb)
    _positive("fs", fs)
    if fb >= fs / 2:
        raise ValueError("useful bandwidth must satisfy 0 < fb < fs/2")


@lru_cache(maxsize=32)
def _sections(order):
    # Unit rad/s cutoff; evaluating at f/Fc gives the desired response in Hz.
    # Second-order sections avoid large high-order polynomial coefficients.
    return signal.butter(order, 1.0, analog=True, output="sos")


def butterworth_magnitude(frequency, order, fc):
    _integer("order", order)
    _positive("fc", fc)
    frequency = np.asarray(frequency, dtype=float)
    if not np.all(np.isfinite(frequency)):
        raise ValueError("frequencies must be finite")
    magnitude = np.ones(frequency.size)
    for section in _sections(order):
        _, response = signal.freqs(section[:3], section[3:], worN=np.abs(frequency.ravel()) / fc)
        magnitude *= np.abs(response)
    if not np.all(np.isfinite(magnitude)):
        raise ValueError("frequency response exceeded the numerical range")
    return magnitude.reshape(frequency.shape)


def passband_distortion(order, fc, fb):
    _positive("fb", fb)
    return max(0.0, 1.0 - float(butterworth_magnitude(fb, order, fc)))


def aliasing_snr(power_ratio):
    """SNR in dB from aliased-noise power / useful-signal power."""
    if not math.isfinite(power_ratio) or power_ratio < 0:
        raise ValueError("aliasing power ratio must be finite and nonnegative")
    return -10 * math.log10(power_ratio) if power_ratio > 0 else math.inf


def aliasing_power_ratio(order, fc, fb, fs, max_replicas=1, *, integration_bandwidth=None,
                         noise_spectrum=None, signal_power=None):
    """Return aliased noise power / useful signal power.

    Without a spectrum, retain the original unit-white-spectrum ratio for
    numerical comparisons. With a spectrum, signal_power is in V².
    """
    _integer("order", order)
    _positive("fc", fc)
    _band(fb, fs)
    _integer("max_replicas", max_replicas)
    bandwidth = fb if integration_bandwidth is None else integration_bandwidth
    _positive("integration_bandwidth", bandwidth)
    if bandwidth > fs / 2:
        raise ValueError("integration_bandwidth must not exceed fs/2")
    if noise_spectrum is not None:
        if signal_power is None:
            raise ValueError("signal_power is required with noise_spectrum")
        _positive("signal_power", signal_power)

    # Symmetry combines both signs of k: Pa = 2*B * integral[-1,1]
    # sum[k=1..K] Sn(k Fs + t B)*|H(k Fs + t B)|² dt (two-sided noise PSD).
    # Divide by useful signal power. In the legacy unit-white case, S0 cancels
    # against Ps=2*Fb*S0, giving the factor B/Fb instead.
    # This is a finite-replica approximation, not an infinite-sum estimate.
    # Fixed integration precision is separate from the selected replica count.
    ratio = 0.0
    for start in range(1, max_replicas + 1, 1024):
        replicas = np.arange(start, min(start + 1024, max_replicas + 1), dtype=float)
        points = None
        if noise_spectrum is not None:
            replicas = np.array([k for k in replicas if noise_spectrum.has_power(
                k * fs - bandwidth, k * fs + bandwidth)])
            if not replicas.size:
                continue
            # Split the quadrature at mask corners, including narrow noise bands
            # that an adaptive integrator might otherwise never sample.
            points = sorted({(frequency - k * fs) / bandwidth
                             for k in replicas for frequency in noise_spectrum.frequencies
                             if k * fs - bandwidth < frequency < k * fs + bandwidth})

        def integrand(t):
            frequencies = replicas * fs + t * bandwidth
            power = butterworth_magnitude(frequencies, order, fc) ** 2
            if noise_spectrum is not None:
                power *= noise_spectrum.psd(frequencies)
            return float(np.sum(power))

        contribution, _ = integrate.quad(
            integrand, -1.0, 1.0, epsabs=0.0, epsrel=1e-8,
            points=points, limit=max(200, len(points or ()) + 50),
        )
        ratio += contribution
    normalization = bandwidth / fb if noise_spectrum is None else 2 * bandwidth / signal_power
    return ratio * normalization


def quantization_snr(bits, vref, signal_amplitude, fb, fs):
    """Ideal sine-wave quantization estimate: (Nyquist SNR, useful-band SNR)."""
    _integer("bits", bits)
    _positive("VREF", vref)
    _positive("SIGNAL_AMPLITUDE", signal_amplitude)
    if signal_amplitude > vref / 2:
        raise ValueError("SIGNAL_AMPLITUDE must not exceed VREF/2 for an unclipped sine wave")
    _band(fb, fs)
    # VREF is the ADC's full input span. Amplitude is sine peak relative to
    # its mean, in volts (not RMS or peak-to-peak). BITS is ADC resolution,
    # independent of the analog filter order.
    nyquist = 6.02 * bits + 1.76 + 20 * math.log10(2 * signal_amplitude / vref)
    band = nyquist + 10 * (math.log10(fs) - math.log10(2 * fb))
    return nyquist, band


def inband_noise_power(order, fc, fb, noise_spectrum):
    """Direct, unaliased noise variance after the analog filter in ±Fb, in V²."""
    _integer("order", order)
    _positive("fc", fc)
    _positive("fb", fb)
    if not noise_spectrum.has_power(0, fb):
        return 0.0
    points = [frequency / fb for frequency in noise_spectrum.frequencies if 0 < frequency < fb]

    def integrand(t):
        frequency = t * fb
        return float(noise_spectrum.psd(frequency) * butterworth_magnitude(frequency, order, fc) ** 2)

    integral, _ = integrate.quad(integrand, 0.0, 1.0, epsabs=0.0, epsrel=1e-8,
                                 points=points, limit=max(200, len(points) + 50))
    return 2 * fb * integral


def measurement_summary(row, fb, fs, bits, vref, signal_amplitude, noise_spectrum):
    """In-band SNRs sharing the unfiltered useful-signal power reference.

    A final ideal digital filter retains only Fb. Independent noise powers add;
    amplitude distortion stays separate, as in the optimization table.
    """
    _, snrq = quantization_snr(bits, vref, signal_amplitude, fb, fs)
    signal_power = signal_amplitude ** 2 / 2
    direct_power = inband_noise_power(row["order"], row["fc"], fb, noise_spectrum)
    alias_power = row["aliasing"] ** 2 * signal_power
    quantization_power = signal_power * 10 ** (-snrq / 10)
    total_power = direct_power + alias_power + quantization_power

    def snr(noise_power):
        return 10 * math.log10(signal_power / noise_power) if noise_power > 0 else math.inf

    return {
        "signal_power": signal_power, "direct_power": direct_power, "alias_power": alias_power,
        "quantization_power": quantization_power, "total_power": total_power,
        "snr_sensor": snr(direct_power), "snr_alias": snr(alias_power),
        "snr_quantization": snrq, "snr_total": snr(total_power),
    }


def total_design_error(fc, order, fb, fs, max_replicas=1, *, noise_spectrum=None, signal_power=None):
    # Equal-weight engineering index, not a rigorous acquired-signal error bound.
    return passband_distortion(order, fc, fb) + math.sqrt(
        aliasing_power_ratio(order, fc, fb, fs, max_replicas,
                             noise_spectrum=noise_spectrum, signal_power=signal_power)
    )


def optimize_cutoff(order, fb, fs, fc_min=None, fc_max=None,
                    max_replicas=1, *, noise_spectrum=None, signal_power=None):
    _band(fb, fs)
    fc_min = fb / 2 if fc_min is None else fc_min
    fc_max = fs if fc_max is None else fc_max
    _positive("fc_min", fc_min)
    _positive("fc_max", fc_max)
    if fc_min >= fc_max:
        raise ValueError("fc_min must be smaller than fc_max")
    lower, upper = math.log(fc_min), math.log(fc_max)

    # A coarse scan brackets the best basin; bounded minimization alone can
    # miss an interior minimum when the objective flattens near an endpoint.
    def objective(log_fc):
        return total_design_error(math.exp(log_fc), order, fb, fs,
                                  max_replicas, noise_spectrum=noise_spectrum,
                                  signal_power=signal_power)

    with warnings.catch_warnings(record=True) as numerical_warnings:
        warnings.simplefilter("always", RuntimeWarning)
        grid = np.linspace(lower, upper, 33)
        values = [objective(x) for x in grid]
        candidates = [(value, x) for value, x in zip(values, grid)]
        brackets = [(grid[0], grid[1]), (grid[-2], grid[-1])]
        for i in range(1, len(grid) - 1):
            if values[i] < values[i - 1] and values[i] <= values[i + 1]:
                brackets.append((grid[i - 1], grid[i + 1]))
        for bracket in brackets:
            result = optimize.minimize_scalar(
                objective, bounds=bracket,
                method="bounded", options={"xatol": 1e-8},
            )
            if not result.success:
                raise RuntimeError(f"cutoff optimization failed: {result.message}")
            candidates.append((result.fun, result.x))
        _, optimum = min(candidates)
    if numerical_warnings:
        warnings.warn(
            f"N={order}: numerical warnings occurred during the cutoff search; "
            f"the optimum may be unreliable. First warning: {numerical_warnings[0].message}",
            RuntimeWarning, stacklevel=2,
        )
    if min(optimum - lower, upper - optimum) <= 1e-5 * max(1, upper - lower):
        warnings.warn(f"N={order}: optimum at a search boundary; inspect the cutoff search interval",
                      RuntimeWarning, stacklevel=2)
    fc = math.exp(optimum)
    distortion = passband_distortion(order, fc, fb)
    power_ratio = aliasing_power_ratio(
        order, fc, fb, fs, max_replicas, noise_spectrum=noise_spectrum, signal_power=signal_power,
    )
    aliasing = math.sqrt(power_ratio)
    return {"order": order, "fc": fc, "distortion": distortion, "aliasing": aliasing,
            "snra": aliasing_snr(power_ratio),
            "total": distortion + aliasing,
            "zero_aliasing": noise_spectrum is not None and not noise_spectrum.aliases_into_band(fb, fs, max_replicas)}


# Computational guard only: reaching it is a failure, never a design result.
MAX_NUMERICAL_ORDER = 64
TARGET_MARGIN_DB = 20.0


def optimize_orders(fb, fs, snrq, max_replicas=1, *, noise_spectrum=None, signal_power=None,
                    target_margin=TARGET_MARGIN_DB):
    """Yield optima in [Fb/2, Fs] until the requested aliasing margin is reached."""
    if not math.isfinite(target_margin):
        raise ValueError("TARGET_MARGIN must be finite")
    if not math.isfinite(snrq):
        raise ValueError("quantization SNR must be finite")
    for order in range(1, MAX_NUMERICAL_ORDER + 1):
        with warnings.catch_warnings(record=True) as numerical_warnings:
            warnings.simplefilter("always")
            options = {} if noise_spectrum is None else {"noise_spectrum": noise_spectrum, "signal_power": signal_power}
            row = optimize_cutoff(order, fb, fs, fb / 2, fs, max_replicas, **options)
        for warning in numerical_warnings:
            warnings.warn(str(warning.message), warning.category, stacklevel=2)
        if not math.isfinite(row["snra"]) and not row.get("zero_aliasing", False):
            raise RuntimeError(f"N={order}: aliasing is outside numerical precision; "
                               f"the {target_margin:g} dB target cannot be verified")
        row["margin"] = row["snra"] - snrq
        yield row
        if row["margin"] >= target_margin:
            if numerical_warnings and not row.get("zero_aliasing", False):
                raise RuntimeError(f"the {target_margin:g} dB target cannot be confirmed because of "
                                   "numerical or search-boundary warnings; adjust "
                                   "--MAX_REPLICAS and check the bandwidth and sampling rate")
            return
    raise RuntimeError(f"{target_margin:g} dB target not reached before the numerical safety limit "
                       f"of order {MAX_NUMERICAL_ORDER}; no qualifying order found")


def bandwidth_sweep(order, fc, bandwidths, fs, bits, vref, signal_amplitude,
                    noise_spectrum, max_replicas=1, *, target_margin=TARGET_MARGIN_DB):
    """Analyze a FIXED analog filter with variable ideal digital passband.

    Every band uses the same useful signal RMS reference. No signal waveform,
    real digital filter or new cutoff optimization is introduced by this sweep.
    """
    if not math.isfinite(target_margin):
        raise ValueError("TARGET_MARGIN must be finite")
    _integer("order", order)
    _positive("fc", fc)
    _integer("max_replicas", max_replicas)
    bandwidths = np.asarray(bandwidths, dtype=float)
    if bandwidths.ndim != 1 or not bandwidths.size:
        raise ValueError("bandwidths must be a nonempty one-dimensional array")
    for bandwidth in bandwidths:
        _band(float(bandwidth), fs)
    if noise_spectrum is None:
        raise ValueError("an explicit input-noise spectrum is required")
    # Also validates ADC inputs before any numerical integration.
    quantization_snr(bits, vref, signal_amplitude, float(bandwidths[0]), fs)
    signal_power = signal_amplitude ** 2 / 2
    _positive("useful signal power", signal_power)
    snra, snrq = [], []
    for bandwidth in bandwidths:
        bandwidth = float(bandwidth)
        ratio = aliasing_power_ratio(order, fc, bandwidth, fs, max_replicas,
                                     noise_spectrum=noise_spectrum, signal_power=signal_power)
        if ratio == 0 and noise_spectrum.aliases_into_band(bandwidth, fs, max_replicas):
            raise RuntimeError("aliasing is outside numerical precision; cannot report an infinite SNR")
        snra.append(aliasing_snr(ratio))
        snrq.append(quantization_snr(bits, vref, signal_amplitude, bandwidth, fs)[1])
    snrq = np.array(snrq)
    return {"bandwidths": bandwidths.copy(), "snra": np.array(snra), "snrq": snrq,
            "target": snrq + target_margin}


