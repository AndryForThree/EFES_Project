"""Cutoff and order search using the shared analog filter calculations."""

import math
import warnings

import numpy as np
from scipy import optimize

# Keep the numerical imports available to existing callers of this module.
from .filter_calculations import (
    TARGET_MARGIN_DB, _band, _design_metrics, _integer, _positive,
    aliasing_power_ratio, aliasing_snr, bandwidth_sweep, butterworth_magnitude,
    inband_noise_power, measurement_summary, passband_distortion,
    quantization_snr, total_design_error,
)


def optimize_cutoff(order, fb, fs, fc_min=None, fc_max=None,
                    max_replicas=1, *, noise_spectrum=None, signal_power=None,
                    response=None):
    """Minimize design error over the cutoff or custom response's frequency scale.

    A custom response(frequency, fc) returns the unity-DC-gain magnitude.
    """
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
                                  signal_power=signal_power, response=response)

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
    return _design_metrics(order, fc, fb, fs, max_replicas, noise_spectrum, signal_power, response)


# Computational guard only: reaching it is a failure, never a design result.
MAX_NUMERICAL_ORDER = 64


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
