"""DC resistor model for the INA500 with an ideal op-amp."""

import math


def internal_resistors(mismatch_fraction, ra_nominal, rb_nominal, variation, cmrr_rto_db):
    """Distribute the resistor mismatch while keeping the unloaded CMRR fixed."""
    ratio = ra_nominal / rb_nominal
    rb = rb_nominal * (1 + variation)
    common_mode_gain = 10 ** (-cmrr_rto_db / 20)
    # With xp = ratio + delta and xm = ratio - delta, solve
    # 2*delta / ((ratio - delta)*(1 + ratio + delta)) = common_mode_gain.
    linear = 2 + common_mode_gain
    delta = (2 * common_mode_gain * ratio * (1 + ratio)
             / (linear + math.sqrt(linear**2 + 4 * common_mode_gain**2 * ratio * (1 + ratio))))

    # At lambda = 0 only RA differs. At lambda = 1 the two RA legs are equal.
    rb_plus = rb * (1 - mismatch_fraction * delta / ratio)
    rb_minus = rb * (1 + mismatch_fraction * delta / ratio)
    ra_plus = rb_plus * (ratio + delta)
    ra_minus = rb_minus * (ratio - delta)
    return ra_plus, ra_minus, rb_plus, rb_minus


def resistor_ratios(resistors, rs_plus, rs_minus):
    """Return the two input-to-feedback resistance ratios with the filter loaded."""
    ra_plus, ra_minus, rb_plus, rb_minus = resistors
    return (ra_plus + rs_plus) / rb_plus, (ra_minus + rs_minus) / rb_minus


def differential_gain(resistors, rs_plus=0, rs_minus=0):
    """Return the absolute differential gain in V/V."""
    xp, xm = resistor_ratios(resistors, rs_plus, rs_minus)
    return (xp + xm + 2) / (2 * xm * (1 + xp))


def cmrr_rto(resistors, rs_plus=0, rs_minus=0):
    """Return TI's output-referred CMRR in dB, from 1 / abs(A_CM)."""
    xp, xm = resistor_ratios(resistors, rs_plus, rs_minus)
    common_mode_gain = abs(xp - xm) / (xm * (1 + xp))
    return -20 * math.log10(common_mode_gain) if common_mode_gain else math.inf


def worst_cmrr_rto(resistors, rs, mismatch):
    """Return the lower output-referred CMRR of the two mismatch directions."""
    high, low = rs + mismatch / 2, rs - mismatch / 2
    # Signed common-mode gain is monotonic in each branch, in opposite
    # directions, so an opposite corner also gives the worst CMRR for tolerances.
    return min(cmrr_rto(resistors, high, low), cmrr_rto(resistors, low, high))
