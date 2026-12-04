"""First-order Butterworth design and the matching integer recurrence."""

import math

import numpy as np
from scipy import signal

from common.filter_calculations import _positive


def _group_delay_ms(sos, band, fs):
    delay = sum(signal.group_delay((s[:3], s[3:]), w=band, fs=fs)[1] for s in sos)
    return delay * 1000 / fs


def frequency_and_delay_response(sos, frequencies, delay_frequencies, fs):
    """Return the complex response and group delay in ms on the requested Hz grids."""
    response = getattr(signal, "freqz_sos", signal.sosfreqz)
    _, frequency_response = response(sos, worN=frequencies, fs=fs)
    return frequency_response, _group_delay_ms(sos, delay_frequencies, fs)


def rounded_divide(value, scale):
    return ((value + scale // 2) // scale if value >= 0
            else -((-value + scale // 2) // scale))


def simulate(config, samples, initial):
    """Bit-exact model of embedded/lpf1.c, including input/output rounding."""
    if "sections" in config:
        return simulate_sos(config, samples, initial)
    lo, hi = config["input_min"], config["input_max"]
    scale = 1 << config["fractional_bits"]
    previous = min(hi, max(lo, int(initial)))
    state = previous * scale
    internal, output = [], []
    for sample in samples:
        sample = min(hi, max(lo, int(sample)))
        error = (sample + previous) * scale - 2 * state
        state += rounded_divide(error * config["b_q30"], 1 << 30)
        previous = sample
        internal.append(state / scale)
        output.append(rounded_divide(state, scale))
    return np.array(internal), np.array(output, dtype=np.int64)


def design_fixed(fs, fc, input_min, input_max, order=1):
    _positive("FS", fs)
    _positive("FC", fc)
    # This structure guarantees bounded states for arbitrary input sequences
    # using nonnegative weights. It covers narrow-band sensor filtering.
    if fc > fs / 4:
        raise ValueError("This integer implementation requires FC <= FS/4")
    for name, value in (("INPUT_MIN", input_min), ("INPUT_MAX", input_max)):
        if isinstance(value, bool) or not isinstance(value, int) or not -(1 << 31) <= value < (1 << 31):
            raise ValueError(f"{name} must be a signed 32-bit integer")
    if input_min >= input_max:
        raise ValueError("INPUT_MIN must be smaller than INPUT_MAX")
    if isinstance(order, bool) or not isinstance(order, int) or not 1 <= order <= 32:
        raise ValueError("ORDER must be an integer from 1 to 32")
    if order != 1:
        return design_sos(fs, fc, input_min, input_max, order)
    b, a = signal.butter(1, fc, fs=fs)
    coefficient = int(math.floor(float(b[0]) * (1 << 30) + 0.5))
    if not 1 <= coefficient <= (1 << 29):
        raise ValueError("Coefficient cannot be represented reliably at 32 bits; increase FC/FS")
    fraction = next(bits for bits in range(30, -1, -1)
                    if -(1 << 31) <= input_min * (1 << bits)
                    and input_max * (1 << bits) <= (1 << 31) - 1)
    config = {"b_q30": coefficient, "input_min": input_min,
              "input_max": input_max, "fractional_bits": fraction}
    quantized_b = coefficient / (1 << 30)
    quantized_a = 1 - 2 * quantized_b
    effective_fc = math.atan(quantized_b / (1 - quantized_b)) * fs / math.pi
    span = input_max - input_min
    # Contraction by a>=0 bounds accumulated state-rounding error, including
    # fixed points/limit cycles. Coefficient-error bound uses |x+xprev-2y|<=2*span.
    state_bound = 0.5 / ((1 << fraction) * (2 * quantized_b))
    coefficient_bound = span * abs(quantized_b - float(b[0])) / quantized_b
    error_bound = state_bound + coefficient_bound + (0.5 if fraction else 0)
    scaled_span = span * (1 << fraction)
    product_bound = 2 * scaled_span * coefficient
    if product_bound + (1 << 29) > (1 << 63) - 1:
        raise ValueError("Intermediate arithmetic would exceed int64_t")

    # Compare the actual rounded arithmetic against the original floating-point
    # design on bounded steps, reversals, alternating extremes and random codes.
    count = min(100000, max(512, int(math.ceil(16 / (2 * quantized_b)))))
    rng = np.random.default_rng(0)
    samples = np.concatenate((np.full(count, input_max, dtype=np.int64),
                              np.full(count, input_min, dtype=np.int64),
                              np.tile([input_max, input_min], 256),
                              rng.integers(input_min, input_max + 1, size=2048, dtype=np.int64)))
    state, output = simulate(config, samples, input_min)
    zi = signal.lfilter_zi(b, a) * input_min
    reference = signal.lfilter(b, a, samples.astype(float), zi=zi)[0]
    measured_error = float(np.max(np.abs(output - reference)))
    metrics = {
        "effective_cutoff_hz": effective_fc,
        "cutoff_error_percent": 100 * (effective_fc / fc - 1),
        "pole": quantized_a,
        "group_delay_dc_ms": 1000 * (1 - quantized_b) / (2 * quantized_b * fs),
        "internal_rounding_error_bound_input_units": state_bound,
        "coefficient_error_bound_input_units": coefficient_bound,
        "output_error_bound_input_units": error_bound,
        "sampled_max_output_error_input_units": measured_error,
        "intermediate_product_bound": product_bound,
        "overflow_safe_for_configured_range": True,
        "stable_quantized_linear_filter": abs(quantized_a) < 1,
        "validation_sample_count": len(samples),
    }
    return {"order": 1, "config": config, "metrics": metrics, "b": b, "a": a,
            "sos": signal.tf2sos(b, a),
            "quantized_sos": signal.tf2sos([quantized_b, quantized_b], [1, -quantized_a]),
            "quantized_b": np.array([quantized_b, quantized_b]),
            "quantized_a": np.array([1, -quantized_a]),
            "step_reference": reference[:count], "step_integer": output[:count],
            "step_internal": state[:count], "step_time": np.arange(count) / fs}


def simulate_sos(config, samples, initial):
    lo, hi = config["input_min"], config["input_max"]
    scale = 1 << config["fractional_bits"]
    initial = min(hi, max(lo, int(initial))) * scale
    states = [[initial] * 4 for _ in config["sections"]]
    internal, output = [], []
    for sample in samples:
        x = min(hi, max(lo, int(sample))) * scale
        for coefficients, state in zip(config["sections"], states):
            b0, b1, b2, a1, a2 = coefficients
            x1, x2, y1, y2 = state
            acc = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
            if abs(acc) + (1 << 29) >= 1 << 63:
                raise ValueError("Integer accumulator overflow in validation")
            y = rounded_divide(acc, 1 << 30)
            if not -(1 << 31) <= y < (1 << 31):
                raise ValueError("Integer state saturation in validation")
            state[:] = [x, x1, y, y1]
            x = y
        internal.append(x / scale)
        output.append(rounded_divide(x, scale))
    return np.array(internal), np.array(output, dtype=np.int64)


def _section_bounds(section):
    # Factoring the stable denominator into two first-order systems gives
    # ||1/A||_1 <= product(1/(1-|pole|)); this includes the infinite tail.
    radii = np.abs(np.roots(section[3:])) + 1e-12
    if np.any(radii >= 1):
        raise ValueError("Quantized poles are unstable or too close to unity")
    inverse = float(1 / np.prod(1 - radii))
    return float(np.sum(np.abs(section[:3]))) * inverse, inverse


def design_sos(fs, fc, input_min, input_max, order):
    q = 1 << 30
    original = signal.butter(order, fc, fs=fs, output="sos")
    sections, normalized = [], []
    for section in original:
        first = section[5] == 0
        denominator = float(np.sum(section[3:]))
        numerator = np.array([1, 1, 0] if first else [1, 2, 1], dtype=float)
        numerator *= denominator / np.sum(numerator)
        normalized.append(np.concatenate((numerator, section[3:])))
        a2 = int(round(float(section[5]) * q))
        # Preserve unity DC gain and exact zeros at Nyquist using integer
        # numerator sums; do not independently round five unrelated values.
        divisor = 2 if first else 4
        total = divisor * int(round((q + float(section[4]) * q + a2) / divisor))
        a1 = total - q - a2
        coefficients = [total // divisor, total // divisor if first else total // 2,
                        0 if first else total // 4, a1, a2]
        if (total <= 0 or q - a1 + a2 <= 0 or q - a2 <= 0 or
                any(not -(1 << 31) <= c < (1 << 31) for c in coefficients)):
            raise ValueError("ORDER/FC/FS cannot be represented as stable 32-bit sections")
        if sum(abs(c) for c in coefficients) * (1 << 31) + (1 << 29) >= 1 << 63:
            raise ValueError("SOS accumulator would exceed int64_t")
        sections.append(coefficients)
    sos = np.array(normalized)
    quantized = np.array([[b0 / q, b1 / q, b2 / q, 1, a1 / q, a2 / q]
                          for b0, b1, b2, a1, a2 in sections])
    bounds = [_section_bounds(section) for section in quantized]
    magnitude = max(abs(input_min), abs(input_max))
    fraction, state_bounds = None, None
    for candidate in range(30, -1, -1):
        bound = magnitude * (1 << candidate)
        trial = []
        for gain, inverse in bounds:
            bound = gain * bound + 0.5 * inverse
            trial.append(bound)
        if max([magnitude * (1 << candidate)] + trial) * (1 + 1e-10) < (1 << 31) - 1:
            fraction, state_bounds = candidate, trial
            break
    if fraction is None:
        raise ValueError("Insufficient 32-bit headroom for this range/order; reduce the input range or order")
    config = {"sections": sections, "input_min": input_min, "input_max": input_max,
              "fractional_bits": fraction}
    error, reference_bound = 0.0, float(magnitude)
    coefficient_error = 0.0
    for ideal, actual, (gain, inverse) in zip(sos, quantized, bounds):
        ideal_gain, _ = _section_bounds(ideal)
        delta = inverse * (np.sum(np.abs(actual[:3] - ideal[:3])) +
                           np.sum(np.abs(actual[4:] - ideal[4:])) * ideal_gain)
        coefficient_error = gain * coefficient_error + delta * reference_bound
        error = gain * error + delta * reference_bound + 0.5 * inverse / (1 << fraction)
        reference_bound *= ideal_gain
    radius = float(np.max(np.abs(signal.sos2zpk(quantized)[1])))
    count = min(100000, max(512, int(math.ceil(16 / (1 - radius)))))
    rng = np.random.default_rng(0)
    samples = np.concatenate((np.full(count, input_max, dtype=np.int64),
                              np.full(count, input_min, dtype=np.int64),
                              np.tile([input_max, input_min], 256),
                              rng.integers(input_min, input_max + 1, size=2048, dtype=np.int64)))
    state, output = simulate_sos(config, samples, input_min)
    reference = signal.sosfilt(sos, samples.astype(float), zi=signal.sosfilt_zi(sos) * input_min)[0]
    response = getattr(signal, "freqz_sos", signal.sosfreqz)
    from scipy.optimize import brentq
    effective_fc = brentq(lambda f: abs(response(quantized, worN=[f], fs=fs)[1][0]) - 1 / math.sqrt(2),
                          0, fs / 2, xtol=1e-10)
    band = np.linspace(0, fc, 4097)
    delay = _group_delay_ms(quantized, band, fs)
    metrics = {
        "effective_cutoff_hz": effective_fc, "cutoff_error_percent": 100 * (effective_fc / fc - 1),
        "group_delay_dc_ms": float(delay[0]), "group_delay_max_ms": float(np.max(delay)),
        "output_error_bound_input_units": float(error + (0.5 if fraction else 0)),
        "coefficient_error_bound_input_units": float(coefficient_error),
        "sampled_max_output_error_input_units": float(np.max(np.abs(output - reference))),
        "state_bounds_fixed_units": state_bounds,
        "overflow_safe_for_configured_range": True, "stable_quantized_linear_filter": True,
        "maximum_pole_radius": radius, "validation_sample_count": len(samples),
    }
    return {"order": order, "config": config, "metrics": metrics, "sos": sos,
            "quantized_sos": quantized, "step_reference": reference[:count],
            "step_integer": output[:count], "step_internal": state[:count],
            "step_time": np.arange(count) / fs}
