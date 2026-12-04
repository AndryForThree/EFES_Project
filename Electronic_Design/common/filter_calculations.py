"""Numerical calculations for analog low-pass filters and ADC noise."""

from functools import lru_cache
import math

import numpy as np
from scipy import integrate, signal


TARGET_MARGIN_DB = 20.0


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
    """Return the unity-DC-gain Butterworth magnitude at frequencies in Hz."""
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


def second_order_magnitude(frequency, f0, q):
    """Return the unity-DC-gain magnitude at frequencies in Hz."""
    _positive("f0", f0)
    _positive("Q", q)
    frequency = np.asarray(frequency, dtype=float)
    if not np.all(np.isfinite(frequency)):
        raise ValueError("frequencies must be finite")
    ratio = frequency / f0
    return 1 / np.hypot(1 - ratio ** 2, ratio / q)


def second_order_cutoff(f0, q):
    """Return the -3 dB frequency in Hz for a natural frequency f0."""
    _positive("f0", f0)
    _positive("Q", q)
    b = 1 / q ** 2 - 2
    return f0 * math.sqrt(2 / (b + math.hypot(b, 2)))


def _magnitude(frequency, order, fc, response):
    if response is None:
        return butterworth_magnitude(frequency, order, fc)
    return response(frequency, fc)


def passband_distortion(order, fc, fb, *, response=None):
    """Return the maximum fractional amplitude loss in the useful band."""
    _positive("fb", fb)
    return max(0.0, 1.0 - float(_magnitude(fb, order, fc, response)))


def aliasing_snr(power_ratio):
    """SNR in dB from aliased-noise power / useful-signal power."""
    if not math.isfinite(power_ratio) or power_ratio < 0:
        raise ValueError("aliasing power ratio must be finite and nonnegative")
    return -10 * math.log10(power_ratio) if power_ratio > 0 else math.inf


def aliasing_power_ratio(order, fc, fb, fs, max_replicas=1, *, integration_bandwidth=None,
                         noise_spectrum=None, signal_power=None, response=None):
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
            power = _magnitude(frequencies, order, fc, response) ** 2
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


def inband_noise_power(order, fc, fb, noise_spectrum, *, response=None):
    """Direct, unaliased noise variance after the analog filter in ±Fb, in V²."""
    _integer("order", order)
    _positive("fc", fc)
    _positive("fb", fb)
    if not noise_spectrum.has_power(0, fb):
        return 0.0
    points = [frequency / fb for frequency in noise_spectrum.frequencies if 0 < frequency < fb]

    def integrand(t):
        frequency = t * fb
        return float(noise_spectrum.psd(frequency) * _magnitude(frequency, order, fc, response) ** 2)

    integral, _ = integrate.quad(integrand, 0.0, 1.0, epsabs=0.0, epsrel=1e-8,
                                 points=points, limit=max(200, len(points) + 50))
    return 2 * fb * integral


def sine_signal_power(signal_amplitude):
    """Return the mean square in V² of a sine wave given its peak voltage."""
    return signal_amplitude ** 2 / 2


def _noise_metrics(order, fc, fb, signal_power, aliasing, snrq, noise_spectrum, response):
    """In-band SNRs sharing the unfiltered useful-signal power reference.

    A final ideal digital filter retains only Fb. Independent noise powers add;
    amplitude distortion stays separate, as in the optimization table.
    """
    direct_power = inband_noise_power(order, fc, fb, noise_spectrum, response=response)
    alias_power = aliasing ** 2 * signal_power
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


def measurement_summary(row, fb, fs, bits, vref, signal_amplitude, noise_spectrum, *, response=None):
    """Calculate in-band noise and SNR for a previously evaluated design row."""
    _, snrq = quantization_snr(bits, vref, signal_amplitude, fb, fs)
    return _noise_metrics(row["order"], row["fc"], fb, sine_signal_power(signal_amplitude),
                          row["aliasing"], snrq, noise_spectrum, response)


def _design_errors(order, fc, fb, fs, max_replicas, noise_spectrum, signal_power, response):
    distortion = passband_distortion(order, fc, fb, response=response)
    power_ratio = aliasing_power_ratio(
        order, fc, fb, fs, max_replicas, noise_spectrum=noise_spectrum,
        signal_power=signal_power, response=response,
    )
    aliasing = math.sqrt(power_ratio)
    # Equal-weight engineering index, not a rigorous acquired-signal error bound.
    return distortion, power_ratio, aliasing, distortion + aliasing


def _design_metrics(order, fc, fb, fs, max_replicas, noise_spectrum, signal_power, response):
    distortion, power_ratio, aliasing, total = _design_errors(
        order, fc, fb, fs, max_replicas, noise_spectrum, signal_power, response,
    )
    return {"order": order, "fc": fc, "distortion": distortion, "aliasing": aliasing,
            "snra": aliasing_snr(power_ratio), "total": total,
            "zero_aliasing": noise_spectrum is not None and not noise_spectrum.aliases_into_band(fb, fs, max_replicas)}


def total_design_error(fc, order, fb, fs, max_replicas=1, *, noise_spectrum=None,
                       signal_power=None, response=None):
    """Return the sum of fractional distortion and relative RMS aliasing."""
    _, _, _, total = _design_errors(order, fc, fb, fs, max_replicas, noise_spectrum,
                                   signal_power, response)
    return total


def evaluate_filter(order, fc, fb, fs, bits, vref, signal_amplitude, noise_spectrum,
                    max_replicas=1, *, response=None):
    """Evaluate one fixed analog filter with ideal digital band limiting to Fb.

    Fc is the Butterworth cutoff by default. A custom response(frequency, fc)
    uses Fc as its frequency scale and returns the unity-DC-gain magnitude.
    Fc, Fb (useful bandwidth), and Fs (sampling rate) are in Hz.
    Vref is the ADC's full input span, and bits
    is its resolution. Signal amplitude is the sine peak voltage at the
    analog filter input. Build noise_spectrum with first_order_noise or
    parse_noise_mask from common.noise. The max_replicas value counts alias pairs.

    The result includes fractional distortion, relative RMS aliasing and their
    sum (total), signal and noise powers in V², and SNRs and aliasing margin in
    dB. All SNRs use the unfiltered signal power as their reference. Distortion
    is reported separately from the total SNR.
    """
    if noise_spectrum is None:
        raise ValueError("an explicit input-noise spectrum is required")
    nyquist, snrq = quantization_snr(bits, vref, signal_amplitude, fb, fs)
    signal_power = sine_signal_power(signal_amplitude)
    metrics = _design_metrics(order, fc, fb, fs, max_replicas, noise_spectrum, signal_power, response)
    snra = metrics.pop("snra")
    if not math.isfinite(snra) and not metrics["zero_aliasing"]:
        raise RuntimeError("aliasing is outside numerical precision; cannot report an infinite SNR")
    metrics.update(_noise_metrics(order, fc, fb, signal_power, metrics["aliasing"], snrq,
                                  noise_spectrum, response))
    metrics["snr_quantization_nyquist"] = nyquist
    metrics["margin"] = snra - snrq
    return metrics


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
    signal_power = sine_signal_power(signal_amplitude)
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


