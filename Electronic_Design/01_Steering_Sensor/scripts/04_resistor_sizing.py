"""Combine the exported INA500B CMRR and RC-loading limits."""

import csv
import json
import math
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from common.report_output import copy_report_outputs


# ============================================================
# 1. DESIGN PARAMETERS
# ============================================================

TOLERANCES = [1, 0.5, 0.1, 0.05]  # [%]

OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = True


# ============================================================
# 2. COMBINE THE EXPORTED BOUNDARIES
# ============================================================

def first_limit(resistances, margin):
    """Interpolate the first crossing from a valid to an invalid resistance."""
    if margin[0] < 0:
        raise ValueError("Tolerance fails at the start of the sweep. Reduce the minimum Rs.")
    for i in range(1, len(resistances)):
        if margin[i] <= 0:
            return float(np.interp(0, margin[i-1:i+1][::-1], resistances[i-1:i+1][::-1]))
    return None


if __name__ == "__main__":
    import matplotlib.pyplot as plt

    cmrr = json.loads((OUTPUT_DIR / "cmrr_constraint.json").read_text(encoding="utf-8"))
    gain = json.loads((OUTPUT_DIR / "gain_constraint.json").read_text(encoding="utf-8"))
    if cmrr["circuit"] != gain["circuit"] or cmrr["lambda_points"] != gain["lambda_points"]:
        raise ValueError("CMRR and gain exports use different circuit parameters or lambda grids.")
    if gain["minimum_relative_gain"] is None:
        raise ValueError("The gain sweep did not find an SNR threshold. Update and rerun it first.")

    cmrr_rs = np.array(cmrr["rs_per_branch_ohm"])
    cmrr_mismatch = np.array(cmrr["max_mismatch_ohm"])
    gain_mismatch = np.array(gain["mismatch_ohm"])
    gain_opposite = np.array(gain["max_mean_rs_ohm"])
    if gain_mismatch[0] != 0 or gain_mismatch[-1] < max(cmrr_mismatch):
        raise ValueError("The gain mismatch sweep must cover zero and the CMRR boundary.")

    # At opposite tolerance corners the mean of the two resistors is Rs.
    # At the (+,+) corner both resistors increase by delta_Rs/2, so the
    # matched-resistor gain limit applies to Rs + delta_Rs/2.
    gain_both_high = gain_opposite[0] - gain_mismatch / 2
    gain_rs = np.minimum(gain_opposite, gain_both_high)
    if np.any(np.diff(gain_rs) >= 0):
        raise ValueError("The exported gain limit must decrease as mismatch increases.")

    results = []
    for tolerance_percent in TOLERANCES:
        tolerance = tolerance_percent / 100
        if not 0 < tolerance < 1:
            raise ValueError("Each resistor tolerance must be between 0 and 100 percent.")
        cmrr_limit = first_limit(cmrr_rs, cmrr_mismatch - 2 * tolerance * cmrr_rs)
        tolerance_rs = gain_mismatch / (2 * tolerance)
        gain_limit = first_limit(tolerance_rs, gain_rs - tolerance_rs)
        if gain_limit is None:
            raise ValueError("Increase the gain mismatch sweep to cover the tolerance crossing.")
        if gain_limit < cmrr_rs[0] or (cmrr_limit is None and gain_limit > cmrr_rs[-1]):
            raise ValueError("Increase the CMRR Rs sweep to cover the combined limit.")

        rs_limit = gain_limit if cmrr_limit is None else min(cmrr_limit, gain_limit)
        gain_corner = ("both high" if np.interp(2 * tolerance * rs_limit, gain_mismatch, gain_both_high)
                       <= np.interp(2 * tolerance * rs_limit, gain_mismatch, gain_opposite)
                       else "opposite")
        if cmrr_limit is not None and math.isclose(cmrr_limit, gain_limit, abs_tol=1e-6):
            limiting = f"CMRR and gain ({gain_corner})"
        elif cmrr_limit is None or gain_limit < cmrr_limit:
            limiting = f"Relative gain ({gain_corner})"
        else:
            limiting = "CMRR"
        results.append((tolerance_percent, rs_limit, 2 * tolerance * rs_limit,
                        limiting, cmrr_limit, gain_limit))

    print(f"{'Tolerance':>10}  {'Max Rs [kOhm]':>14}  Limiting constraint")
    for tolerance, rs_limit, _, limiting, _, _ in results:
        print(f"{tolerance:>9g}%  {rs_limit / 1000:>14.3f}  {limiting}")


    # ============================================================
    # 3. PLOT AND EXPORT THE SIZING RESULTS
    # ============================================================

    # Include the sample points of both boundaries before taking the lower
    # mismatch limit. The gain curve is stored as Rs versus mismatch.
    valid_end = min(cmrr_rs[-1], gain_rs[0])
    rs_points = np.unique(np.concatenate((cmrr_rs, gain_rs, [valid_end])))
    rs_points = rs_points[(rs_points >= cmrr_rs[0]) & (rs_points <= valid_end)]
    allowed_cmrr = np.interp(rs_points, cmrr_rs, cmrr_mismatch)
    allowed_gain = np.interp(rs_points, gain_rs[::-1], gain_mismatch[::-1])
    allowed_mismatch = np.minimum(allowed_cmrr, allowed_gain)

    figure, ax = plt.subplots(figsize=(9, 5.5), layout="constrained")
    # Leave the area above the CMRR limit blank. Within the CMRR region,
    # the gain boundary separates the usable area from excessive attenuation.
    cmrr_region = ax.fill_between(cmrr_rs / 1000, 0, cmrr_mismatch, color="#e8edf2",
                                  label="CMRR passes, gain fails")
    cmrr_clip = cmrr_region.get_paths()[0]
    ax.fill_between(rs_points / 1000, 0, allowed_mismatch, color="#abd6bc",
                    label="Both limits met at all tolerance corners")
    ax.plot(cmrr_rs / 1000, cmrr_mismatch, color="#175a81", linewidth=2,
            label=f"CMRR ≥ {cmrr['target_cmrr_rto_db']:g} dB below blue line")
    gain_line, = ax.plot(gain_rs / 1000, gain_mismatch, color="#8f382e", linewidth=2,
                         label="Gain passes left of red line")
    gain_line.set_clip_path(cmrr_clip, ax.transData)

    colors = ["#4c5158", "#72518a", "#00665c", "#835511"]
    for i, (tolerance, rs_limit, mismatch, _, _, _) in enumerate(results):
        color = colors[i % len(colors)]
        tolerance_line, = ax.plot(cmrr_rs / 1000, 2 * tolerance / 100 * cmrr_rs, "--",
                                  color=color, label=f"±{tolerance:g}%")
        tolerance_line.set_clip_path(cmrr_clip, ax.transData)
        ax.plot(rs_limit / 1000, mismatch, "o", color=color, markersize=5)

    ax.set(xlabel="Nominal series resistance per branch [kΩ]",
           ylabel=r"Worst-case mismatch $2tR_s$ [Ω]",
           title="INA500B series resistor sizing",
           xlim=(cmrr_rs[0] / 1000, cmrr_rs[-1] / 1000),
           ylim=(0, 1.15 * max(cmrr_mismatch)))
    ax.grid(alpha=0.25)
    ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.15), ncol=3, frameon=False)

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    figure_path = OUTPUT_DIR / "resistor_sizing.svg"
    limits_path = OUTPUT_DIR / "resistor_sizing_limits.csv"
    figure.savefig(figure_path)
    with limits_path.open("w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file)
        writer.writerow(["tolerance_percent", "max_nominal_rs_ohm", "max_mismatch_ohm",
                         "limiting_constraint", "cmrr_limit_ohm", "gain_limit_ohm"])
        writer.writerows(results)
    copy_report_outputs([figure_path, limits_path], REPORT_OUTPUT_DIR)
    if SHOW_FIGURES:
        plt.show()
