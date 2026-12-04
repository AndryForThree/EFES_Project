"""Optimize the normalized response of a passive second-order RC filter."""

import csv
from functools import partial
import math
from pathlib import Path
import sys
import warnings

import matplotlib.pyplot as plt
import numpy as np
from scipy.optimize import brentq

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from common.filter_calculations import (
    aliasing_power_ratio, aliasing_snr, evaluate_filter, measurement_summary,
    quantization_snr, second_order_cutoff, second_order_magnitude, sine_signal_power,
)
from common.filter_engine import optimize_cutoff
from common.noise import first_order_noise
from common.report_output import copy_report_outputs


# Acquisition and reference design
FB = 60
FS = 10000
BITS = 10
VREF = 3.3
SIGNAL_AMPLITUDE = 0.7
NOISE_RMS = 0.0025
NOISE_FC = 30000
MAX_REPLICAS = 5
TARGET_MARGIN = 20
REFERENCE_FC = 1316.8853614196007
REFERENCE_Q = 1 / math.sqrt(2)

# Search settings. Q = 0.5 is the theoretical passive limit.
Q_MIN = 0.1
Q_MAX = 0.5
Q_POINTS = 101
MAX_SNR_LOSS = 0.1
F0_MIN = FB / 2
F0_MAX = FS

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output" / "passive_filter_optimization"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = False


def optimize_for_q(q, spectrum, quantization_snr_db):
    response = partial(second_order_magnitude, q=q)
    options = dict(noise_spectrum=spectrum, signal_power=sine_signal_power(SIGNAL_AMPLITUDE),
                   response=response)

    def margin(f0):
        ratio = aliasing_power_ratio(2, f0, FB, FS, MAX_REPLICAS, **options)
        return aliasing_snr(ratio) - quantization_snr_db

    # At passive Q, aliasing increases with f0. The margin sets an upper bound.
    lower_margin = margin(F0_MIN)
    if lower_margin < TARGET_MARGIN:
        return {"q": q, "status": "infeasible", "aliasing_margin_db": lower_margin}

    upper = F0_MAX
    if margin(upper) < TARGET_MARGIN:
        upper = brentq(lambda f0: margin(f0) - TARGET_MARGIN, F0_MIN, upper)

    if upper == F0_MIN:
        result = evaluate_filter(2, upper, FB, FS, BITS, VREF, SIGNAL_AMPLITUDE,
                                 spectrum, MAX_REPLICAS, response=response)
    else:
        with warnings.catch_warnings():
            if upper < F0_MAX:
                # The constrained optimum can legitimately be at the margin bound.
                warnings.filterwarnings("ignore", "N=2: optimum at a search boundary", RuntimeWarning)
            result = optimize_cutoff(2, FB, FS, F0_MIN, upper, MAX_REPLICAS, **options)
        result.update(measurement_summary(result, FB, FS, BITS, VREF, SIGNAL_AMPLITUDE,
                                          spectrum, response=response))
        result["margin"] = result["snra"] - quantization_snr_db

    f0 = result["fc"]
    return {
        "q": q, "status": "theoretical limit" if q == 0.5 else "feasible",
        "f0_hz": f0, "f_3db_hz": second_order_cutoff(f0, q),
        "snr_sensor_db": result["snr_sensor"], "snr_alias_db": result["snr_alias"],
        "snr_quantization_db": result["snr_quantization"], "snr_total_db": result["snr_total"],
        "aliasing_margin_db": result["margin"],
    }


def save_plots(rows, reference_snr, acceptable):
    quality_factors = [row["q"] for row in rows]
    saved = []

    def plot_series(axis, field, label):
        axis.plot(quality_factors, [row.get(field, math.nan) for row in rows],
                  marker=".", markersize=3, label=label)

    def mark_acceptable(axis):
        if acceptable is not None:
            axis.axvline(acceptable["q"], color="tab:green", linestyle="-.",
                         label=f"Minimum acceptable Q ({acceptable['q']:g})")

    def save(figure, axis, name, ylabel):
        if 0.5 in quality_factors:
            axis.axvline(0.5, color="0.5", linestyle=":", label="Theoretical limit (Q = 0.5)")
        axis.set(xlabel="Quality factor Q", ylabel=ylabel)
        axis.grid(alpha=0.25)
        axis.legend()
        figure.tight_layout()
        path = OUTPUT_DIR / name
        figure.savefig(path)
        saved.append(path)
        if not SHOW_FIGURES:
            plt.close(figure)

    figure, axis = plt.subplots(figsize=(8, 4))
    plot_series(axis, "snr_total_db", "Optimized total SNR")
    axis.axhline(reference_snr, color="0.25", linestyle="--", label="Butterworth reference")
    axis.axhline(reference_snr - MAX_SNR_LOSS, color="tab:red", linestyle="--",
                 label="Minimum acceptable SNR")
    mark_acceptable(axis)
    save(figure, axis, "optimized_snr.svg", "Total SNR (dB)")

    figure, axis = plt.subplots(figsize=(8, 4))
    plot_series(axis, "snr_loss_db", "SNR loss relative to Butterworth")
    axis.axhline(MAX_SNR_LOSS, color="tab:red", linestyle="--", label="Maximum allowed loss")
    mark_acceptable(axis)
    save(figure, axis, "snr_loss.svg", "SNR loss (dB)")

    figure, axis = plt.subplots(figsize=(8, 4))
    plot_series(axis, "f0_hz", "Optimal natural frequency f₀")
    plot_series(axis, "f_3db_hz", "Effective −3 dB cutoff")
    axis.axhline(REFERENCE_FC, color="0.25", linestyle="--", label="Butterworth cutoff")
    save(figure, axis, "optimized_frequencies.svg", "Frequency (Hz)")
    return saved


def main():
    if not 0 < Q_MIN <= Q_MAX <= 0.5 or (Q_POINTS < 2 and Q_MIN != Q_MAX):
        raise ValueError("Use 0 < Q_MIN <= Q_MAX <= 0.5 and at least two points for a range")
    if Q_POINTS < 1:
        raise ValueError("Q_POINTS must be positive")
    if not math.isfinite(TARGET_MARGIN) or not math.isfinite(MAX_SNR_LOSS) or MAX_SNR_LOSS < 0:
        raise ValueError("Use a finite TARGET_MARGIN and a finite nonnegative MAX_SNR_LOSS")
    if not 0 < F0_MIN < F0_MAX < math.inf:
        raise ValueError("Use finite search bounds with 0 < F0_MIN < F0_MAX")

    spectrum = first_order_noise(NOISE_RMS, NOISE_FC)
    _, snrq = quantization_snr(BITS, VREF, SIGNAL_AMPLITUDE, FB, FS)
    reference = evaluate_filter(
        2, REFERENCE_FC, FB, FS, BITS, VREF, SIGNAL_AMPLITUDE, spectrum, MAX_REPLICAS,
        response=partial(second_order_magnitude, q=REFERENCE_Q),
    )
    reference_snr = reference["snr_total"]
    print(f"Reference Butterworth SNR: {reference_snr:.6f} dB")
    print(f"Required aliasing margin: {TARGET_MARGIN:g} dB above quantization SNR")

    rows = []
    for q in np.linspace(Q_MIN, Q_MAX, Q_POINTS if Q_MIN < Q_MAX else 1):
        row = optimize_for_q(q, spectrum, snrq)
        if row["status"] == "infeasible":
            print(f"Q = {q:g}: infeasible (maximum aliasing margin {row['aliasing_margin_db']:.3f} dB)")
        else:
            row["snr_loss_db"] = reference_snr - row["snr_total_db"]
        rows.append(row)

    passive = [row for row in rows if row["status"] == "feasible"]
    best = min(passive, key=lambda row: row["snr_loss_db"], default=None)
    limit = next((row for row in rows if row["status"] == "theoretical limit"), None)
    acceptable = next((row for row in passive if row["snr_loss_db"] <= MAX_SNR_LOSS), None)

    if best is not None:
        print(f"Best passive SNR in the sweep: {best['snr_total_db']:.6f} dB at Q = {best['q']:g}")
        print(f"Minimum passive SNR loss in the sweep: {best['snr_loss_db']:.6f} dB")
    if limit is not None:
        print(f"Theoretical Q = 0.5: {limit['snr_total_db']:.6f} dB SNR, "
              f"{limit['snr_loss_db']:.6f} dB loss")
    if acceptable is None:
        print(f"No realizable Q in the sweep meets the {MAX_SNR_LOSS:g} dB SNR-loss target.")
    else:
        print(f"Minimum acceptable Q in the sweep: {acceptable['q']:g}")
        print(f"At that Q: f0 = {acceptable['f0_hz']:.3f} Hz, "
              f"-3 dB cutoff = {acceptable['f_3db_hz']:.3f} Hz")

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    csv_path = OUTPUT_DIR / "passive_filter_sweep.csv"
    fields = ("q", "f0_hz", "f_3db_hz", "snr_sensor_db", "snr_alias_db",
              "snr_quantization_db", "snr_total_db", "snr_loss_db", "aliasing_margin_db", "status")
    with csv_path.open("w", newline="", encoding="utf-8") as file:
        writer = csv.DictWriter(file, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    saved = save_plots(rows, reference_snr, acceptable)
    copy_report_outputs([csv_path, *saved], REPORT_OUTPUT_DIR)
    print(f"Saved CSV and SVG plots in {OUTPUT_DIR}")
    if SHOW_FIGURES:
        plt.show()


if __name__ == "__main__":
    main()
