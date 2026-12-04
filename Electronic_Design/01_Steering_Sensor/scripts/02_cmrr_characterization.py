"""
INA500B - CMRR based resistor sizing

First, we change the internal mismatch distribution, the external series
resistance and the external mismatch. We find the worst internal model.
Then, we use this model to find the maximum resistance for each tolerance.

This is a DC resistive model with an ideal op-amp. We assume that the
internal mismatches do not compensate each other. The results are valid
for this model, not guaranteed limits of the real INA500B.
"""

import csv
import json
import math
from pathlib import Path
import sys

import numpy as np
from scipy.optimize import brentq

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from common.report_output import copy_report_outputs
from common.ina500 import cmrr_rto, differential_gain, internal_resistors, worst_cmrr_rto


# ============================================================
# 1. DESIGN PARAMETERS
# ============================================================

RA_NOMINAL = 1.44e6              # Internal input resistance [ohm]
RB_NOMINAL = 720e3               # Internal feedback resistance [ohm]
R_INTERNAL_VARIATION = -0.15     # Common resistance variation
CMRR_INA = 75.0                  # Model assumption, output-referred [dB]
CMRR_TARGET = 74.0               # Design target, output-referred [dB]

LAMBDA_POINTS = 51               # Lambda goes from 0 to 1
RS_MIN = 100                     # Minimum series resistance [ohm]
RS_MAX = 40000                   # Maximum series resistance [ohm]
RS_POINTS = 200
DELTA_RS_MAX = 150               # Covers every target crossing in the INA500B sweep [ohm]
DELTA_RS_POINTS = 251

TOLERANCES = [1, 0.5, 0.1, 0.05]  # [%]

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = True


# ============================================================
# 2. CIRCUIT MODEL AND SWEEPS
# ============================================================


if __name__ == "__main__":
    import matplotlib.pyplot as plt

    # Create the values that we want to test.
    lambda_values = np.linspace(0, 1, LAMBDA_POINTS)
    Rs_values = np.linspace(RS_MIN, RS_MAX, RS_POINTS)
    delta_Rs_values = np.linspace(0, DELTA_RS_MAX, DELTA_RS_POINTS)

    # Both external resistances must be non-negative during the sweep.
    if RS_MIN < DELTA_RS_MAX / 2:
        raise ValueError("Increase RS_MIN or reduce DELTA_RS_MAX.")
    circuit = {
        "ra_nominal_ohm": RA_NOMINAL, "rb_nominal_ohm": RB_NOMINAL,
        "common_resistance_variation": R_INTERNAL_VARIATION, "unloaded_cmrr_rto_db": CMRR_INA,
    }
    models = [internal_resistors(value, RA_NOMINAL, RB_NOMINAL, R_INTERNAL_VARIATION, CMRR_INA)
              for value in lambda_values]
    unloaded_gain = differential_gain(models[0])
    nominal_gain = differential_gain((RA_NOMINAL, RA_NOMINAL, RB_NOMINAL, RB_NOMINAL))

    # Full sweep: for each internal model, test every value of Rs and
    # every value of the external mismatch. Save the lowest CMRR between
    # the two possible mismatch directions.
    # The three indices of the array are: lambda, Rs, external mismatch.
    cmrr_values = np.zeros((LAMBDA_POINTS, RS_POINTS, DELTA_RS_POINTS))

    for i, resistors in enumerate(models):
        # Check that lambda changes the mismatch distribution, not the CMRR.
        initial_cmrr = cmrr_rto(resistors)
        if abs(initial_cmrr - CMRR_INA) > 1e-8 or not math.isclose(differential_gain(resistors), unloaded_gain):
            raise ValueError("The unloaded gain and CMRR must stay fixed across lambda.")

        for j, Rs in enumerate(Rs_values):
            for k, delta_Rs in enumerate(delta_Rs_values):
                cmrr_values[i, j, k] = worst_cmrr_rto(resistors, Rs, delta_Rs)

    print(f"Nominal / unloaded differential gain: {nominal_gain:.6f} / {unloaded_gain:.6f} V/V")
    print(f"Unloaded CMRR (output-referred): {initial_cmrr:.6f} dB")
    print(f"Tested {cmrr_values.size:,} configurations (both mismatch signs).")

    # For each pair of external resistance and mismatch, compare all
    # internal models. Check if lambda = 1 always gives the lowest CMRR.
    lambda_one_is_worst = True

    for j in range(RS_POINTS):
        for k in range(DELTA_RS_POINTS):
            lowest_cmrr = min(cmrr_values[:, j, k])
            lambda_one_cmrr = cmrr_values[-1, j, k]

            if lambda_one_cmrr > lowest_cmrr + 1e-8:
                lambda_one_is_worst = False

    print(f"Lambda = 1 is always a worst case: {lambda_one_is_worst}")

    # Find the two samples around each target crossing, then solve within
    # that interval for the mismatch at the target.
    mismatch_limits = np.zeros((LAMBDA_POINTS, RS_POINTS))

    for i, resistors in enumerate(models):
        for j, Rs in enumerate(Rs_values):
            cmrr = cmrr_values[i, j, :]

            if cmrr[0] < CMRR_TARGET or cmrr[-1] > CMRR_TARGET:
                raise ValueError("Target not crossed. Check the sweep range.")

            # Check that CMRR decreases as we increase the mismatch.
            if np.any(np.diff(cmrr) > 1e-8):
                raise ValueError("CMRR is not decreasing along the mismatch sweep.")

            crossing = np.searchsorted(-cmrr, -CMRR_TARGET, side="right")
            crossing = min(crossing, len(delta_Rs_values) - 1)
            mismatch_limits[i, j] = brentq(
                lambda mismatch: worst_cmrr_rto(resistors, Rs, mismatch) - CMRR_TARGET,
                delta_Rs_values[crossing - 1], delta_Rs_values[crossing],
            )

    worst_boundary = mismatch_limits[-1, :] if lambda_one_is_worst else np.min(mismatch_limits, axis=0)

    # For each resistor tolerance, find where its worst-case mismatch
    # reaches the CMRR boundary. This gives the maximum allowed Rs.
    resistance_limits = []

    print("\nResistance limits per branch:")
    for tolerance in TOLERANCES:
        t = tolerance / 100
        tolerance_line = 2 * t * Rs_values
        margin = worst_boundary - tolerance_line

        if margin[0] < 0:
            print(f"+/-{tolerance:g}%: limit below the sweep range")
            continue

        if margin[-1] > 0:
            print(f"+/-{tolerance:g}%: limit above the sweep range")
            continue

        # Interpolate between the last valid and first invalid point.
        for j in range(1, RS_POINTS):
            if margin[j] <= 0:
                Rs_max = np.interp(0, [margin[j], margin[j-1]],
                                   [Rs_values[j], Rs_values[j-1]])
                mismatch_max = 2 * t * Rs_max
                resistance_limits.append((tolerance, Rs_max, mismatch_max))
                print(f"+/-{tolerance:g}%: Rs_max = {Rs_max/1000:.3f} kOhm")
                break


    # ============================================================
    # 3. DATA REPRESENTATION
    # ============================================================

    # FIGURE 1 - Worst-case identification
    # Show only the points where CMRR reaches the target. A lower surface
    # means that the circuit can accept less external mismatch.
    # meshgrid only creates the coordinates needed to draw the surface.
    L, S = np.meshgrid(lambda_values, Rs_values, indexing="ij")

    fig1 = plt.figure(figsize=(10, 7))
    ax1 = fig1.add_subplot(111, projection="3d")
    ax1.plot_surface(L, S / 1000, mismatch_limits, alpha=0.75)

    # Highlight the lambda = 1 edge found to be the worst in the sweep.
    if lambda_one_is_worst:
        ax1.plot(L[-1, :], Rs_values / 1000, worst_boundary,
                 linewidth=3, label="Worst case: lambda = 1")
        ax1.legend()
    ax1.set_xlabel("Internal mismatch distribution (lambda)", labelpad=10)
    ax1.set_ylabel("Series resistance per branch [kOhm]", labelpad=10)
    ax1.set_zlabel("Maximum external mismatch [Ohm]", labelpad=10)
    ax1.set_title(f"Worst-case identification - output-referred CMRR = {CMRR_TARGET:g} dB")
    ax1.view_init(elev=27, azim=-125)
    fig1.tight_layout()

    # FIGURE 2 - Resistor sizing
    # With lambda fixed, the boundary separates valid and invalid designs.
    # The tolerance lines show the maximum mismatch of real resistors.
    fig2, ax2 = plt.subplots(figsize=(10, 6))
    # Higher mismatch puts the CMRR below the target.
    ax2.fill_between(Rs_values / 1000, worst_boundary, DELTA_RS_MAX,
                     color="#f8d7da")
    ax2.fill_between(Rs_values / 1000, 0, worst_boundary, color="#d6ebd8")
    ax2.plot(Rs_values / 1000, worst_boundary, color="#333333", linewidth=2.5,
             label=f"CMRR = {CMRR_TARGET:g} dB")
    ax2.set_prop_cycle(color=["#174a8b", "#65388d", "#8c4b14", "#00635d"])

    for tolerance in TOLERANCES:
        t = tolerance / 100
        ax2.plot(Rs_values / 1000, 2 * t * Rs_values, "--", linewidth=1.8,
                 label=f"Toll: {tolerance:g}%")

    # Mark the intersections and write the corresponding resistance limits.
    for tolerance, Rs_max, mismatch_max in resistance_limits:
        ax2.plot(Rs_max / 1000, mismatch_max, "ko", markersize=4)
        ax2.annotate(f"{Rs_max/1000:.2f} kOhm",
                     (Rs_max / 1000, mismatch_max),
                     xytext=(4, 10), textcoords="offset points", fontsize=9)

    ax2.set_xlabel("Series resistance per branch [kOhm]")
    ax2.set_ylabel("External mismatch [Ohm]")
    ax2.set_title("INA500B resistor sizing by CMRR")
    ax2.set_xlim(RS_MIN / 1000, RS_MAX / 1000)
    ax2.set_ylim(0, DELTA_RS_MAX)
    ax2.grid(alpha=0.3)
    ax2.legend()
    fig2.tight_layout()

    # Save the two figures in vector format for the report.
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    worst_case_path = OUTPUT_DIR / "cmrr_worst_case.svg"
    sizing_path = OUTPUT_DIR / "cmrr_resistor_sizing.svg"
    limits_path = OUTPUT_DIR / "cmrr_resistance_limits.csv"
    constraint_path = OUTPUT_DIR / "cmrr_constraint.json"
    fig1.savefig(worst_case_path, bbox_inches="tight")
    fig2.savefig(sizing_path, bbox_inches="tight")
    with limits_path.open("w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file)
        writer.writerow(["tolerance_percent", "max_series_resistance_ohm", "mismatch_ohm"])
        writer.writerows(resistance_limits)
    constraint = {
        "circuit": circuit, "target_cmrr_rto_db": CMRR_TARGET,
        "lambda_points": LAMBDA_POINTS,
        "worst_lambda": 1.0 if lambda_one_is_worst else None,
        "rs_per_branch_ohm": Rs_values.tolist(),
        "max_mismatch_ohm": worst_boundary.tolist(),
    }
    constraint_path.write_text(json.dumps(constraint, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    copy_report_outputs([worst_case_path, sizing_path, limits_path, constraint_path], REPORT_OUTPUT_DIR)
    if SHOW_FIGURES:
        plt.show()
