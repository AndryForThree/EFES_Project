"""Floating-point digital Butterworth design and response calculations."""

import warnings

import numpy as np
from scipy import signal

from common.filter_calculations import _positive


def design_filter(fs, f_pass, f_stop, a_pass, a_stop, max_delay):
    """Design a causal Butterworth low-pass and return its coefficients and responses."""
    for name, value in locals().copy().items():
        _positive(name.upper(), value)
    if not f_pass < f_stop < fs / 2:
        raise ValueError("Require 0 < F_PASS < F_STOP < FS/2")
    if a_stop <= a_pass:
        raise ValueError("A_STOP must exceed A_PASS")
    order, cutoff = signal.buttord(f_pass, f_stop, a_pass, a_stop, fs=fs)
    sos = signal.butter(order, cutoff, fs=fs, output="sos")
    response = getattr(signal, "freqz_sos", signal.sosfreqz)
    band = np.linspace(0, f_pass, 4097)
    _, h_pass = response(sos, worN=band, fs=fs)
    stop = np.linspace(f_stop, fs / 2, 8193)
    _, h_stop = response(sos, worN=stop, fs=fs)

    # Sum section delays; avoid an ill-conditioned high-order polynomial.
    delay = np.zeros_like(band)
    with warnings.catch_warnings():
        warnings.simplefilter("error", RuntimeWarning)
        warnings.simplefilter("error", UserWarning)
        for section in sos:
            _, section_delay = signal.group_delay((section[:3], section[3:]), w=band, fs=fs)
            delay += section_delay * 1000 / fs
    if not np.all(np.isfinite(delay)):
        raise ValueError("Cannot reliably evaluate group delay for these specifications")

    poles = signal.sos2zpk(sos)[1]
    radius = float(np.max(np.abs(poles)))
    if radius >= 1:
        raise ValueError("Designed filter is numerically unstable")
    # Use the slowest pole to choose a long observation window, not a fixed
    # duration that could hide the tail of a narrow-band filter.
    count = max(512, int(np.ceil(2 * np.log(1e-8) / np.log(radius))) + 1) if radius > 0 else 512
    if count > 2_000_000:
        raise ValueError("Step simulation needs over 2 million samples; relax the specifications")
    time = np.arange(count) / fs
    step = signal.sosfilt(sos, np.ones(count))
    outside = np.flatnonzero(np.abs(step - 1) > 0.02)
    if outside.size and outside[-1] == count - 1:
        raise ValueError("Step response did not settle within the simulation window")
    settling_ms = float(time[outside[-1] + 1] * 1000) if outside.size else 0.0
    pass_loss = float(np.max(-20 * np.log10(np.abs(h_pass))))
    stop_loss = float(-20 * np.log10(np.max(np.abs(h_stop))))
    metrics = {
        "order": int(order), "cutoff_hz": float(cutoff),
        "passband_loss_db": pass_loss, "stopband_attenuation_db": stop_loss,
        "delay_min_ms": float(np.min(delay)), "delay_max_ms": float(np.max(delay)),
        "delay_variation_ms": float(np.ptp(delay)),
        "delay_target_met": bool(np.max(delay) <= max_delay),
        "amplitude_targets_met": bool(pass_loss <= a_pass + 1e-6 and stop_loss >= a_stop - 1e-6),
        "step_overshoot_percent": float(max(0, np.max(step) - 1) * 100),
        "step_settling_2_percent_ms": settling_ms,
    }
    frequencies = np.geomspace(f_pass / 100, fs / 2, 4097)
    _, h = response(sos, worN=frequencies, fs=fs)
    return {"sos": sos, "metrics": metrics, "frequencies": frequencies, "response": h,
            "passband": band, "delay_ms": delay, "time": time, "step": step}
