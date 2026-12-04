#!/usr/bin/env python3
"""Design and check a causal digital Butterworth low-pass."""

import argparse
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from cli_common import (
    OUTPUT_WIDTH, _EqualsHelpFormatter, _print_section, _print_text,
    parse_arguments, read_missing_inputs,
)
from common.report_output import copy_report_outputs
from digital_design import design_filter
from project_io import project_directory


# Design parameters. None keeps the original interactive prompts.
DEFAULT_INPUTS = dict(fs=None, f_pass=None, f_stop=None, a_pass=None, a_stop=None, max_delay=None)

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = True
DEFAULT_PROJECT = "digital_filter"


def plot_design(data, args):
    import matplotlib.pyplot as plt

    fig, axes = plt.subplots(3, 1, figsize=(10, 10), constrained_layout=True)
    fig.suptitle(f"Digital Butterworth — order {data['metrics']['order']}", fontweight="bold")
    magnitude = 20 * np.log10(np.maximum(np.abs(data["response"]), 1e-15))
    axes[0].semilogx(data["frequencies"], magnitude)
    axes[0].plot([data["frequencies"][0], args.f_pass], [-args.a_pass] * 2, "--", label="Passband limit")
    axes[0].plot([args.f_stop, args.fs / 2], [-args.a_stop] * 2, "--", label="Stopband limit")
    axes[0].axvspan(args.f_pass, args.f_stop, alpha=0.1, color="orange", label="Transition")
    axes[0].set(xlabel="Frequency [Hz]", ylabel="Gain [dB]", ylim=(-args.a_stop - 30, 3))
    axes[0].legend()
    axes[1].plot(data["passband"], data["delay_ms"], label="Filter group delay")
    axes[1].axhline(args.max_delay, linestyle="--", color="red", label="Delay limit")
    axes[1].set(xlabel="Passband frequency [Hz]", ylabel="Group delay [ms]")
    axes[1].legend()
    # Keep the useful transient visible even if the simulated tail is long.
    horizon = max(data["metrics"]["step_settling_2_percent_ms"] * 1.5, 1000 / args.fs)
    axes[2].plot(data["time"] * 1000, data["step"])
    axes[2].axhspan(0.98, 1.02, color="green", alpha=0.1, label="±2% settling band")
    axes[2].set(xlabel="Time [ms]", ylabel="Unit-step response", xlim=(0, horizon))
    axes[2].legend()
    for ax in axes:
        ax.grid(True, alpha=0.3)
    return fig


def _parser():
    parser = argparse.ArgumentParser(formatter_class=_EqualsHelpFormatter, allow_abbrev=False,
        description="Design a causal Butterworth digital low-pass. Use --NAME=VALUE; missing inputs are requested.")
    for option, help_text in (
        ("FS", "sampling frequency [Hz]; unchanged at the output"),
        ("F_PASS", "passband edge [Hz], not the -3 dB cutoff"),
        ("F_STOP", "stopband edge [Hz]"),
        ("A_PASS", "maximum passband attenuation [dB]"),
        ("A_STOP", "minimum stopband attenuation [dB]"),
        ("MAX_DELAY", "maximum allowed passband group delay [ms]"),
    ):
        parser.add_argument("--" + option, dest=option.lower(), type=float, help=help_text)
    parser.add_argument("--PROJECT", dest="project", help="save digital_filter.json and digital_filter.png in output/PROJECT")
    parser.add_argument("--NO_SHOW", dest="no_show", action="store_true", help="save without opening graphs; requires PROJECT")
    parser.add_argument("--QUIET", dest="quiet", action="store_true", help="show results without explanations")
    parser.set_defaults(**DEFAULT_INPUTS)
    return parser


def main(argv=None):
    parser = _parser()
    args = parse_arguments(parser, argv)
    print("=" * OUTPUT_WIDTH)
    print("DIGITAL FILTER DESIGN".center(OUTPUT_WIDTH))
    print("Causal Butterworth | Amplitude, delay and step response".center(OUTPUT_WIDTH))
    print("=" * OUTPUT_WIDTH)
    try:
        if args.no_show and args.project is None:
            raise ValueError("--NO_SHOW requires --PROJECT")
        project = DEFAULT_PROJECT if args.project is None else args.project
        directory = project_directory(project, OUTPUT_DIR)
        fields = [(action.dest, action.help, float) for action in parser._actions
                  if action.type is float]
        read_missing_inputs(args, fields)
        data = design_filter(*(getattr(args, name) for name in
                              ("fs", "f_pass", "f_stop", "a_pass", "a_stop", "max_delay")))
        metrics = data["metrics"]
        _print_section("Frequency response", 1)
        for label, value in (("Order", metrics["order"]), ("Cutoff (-3 dB) [Hz]", metrics["cutoff_hz"]),
                             ("Maximum passband loss [dB]", metrics["passband_loss_db"]),
                             ("Minimum stopband attenuation [dB]", metrics["stopband_attenuation_db"])):
            _print_text(f"{label}: {value:.6g}")
        _print_text("Amplitude targets: " + ("PASS" if metrics["amplitude_targets_met"] else "FAIL"))
        _print_section("Delay and transient response", 2)
        _print_text(f"Passband group delay [ms]: {metrics['delay_min_ms']:.6g} to {metrics['delay_max_ms']:.6g}")
        _print_text(f"Group delay variation [ms]: {metrics['delay_variation_ms']:.6g}")
        _print_text(f"Delay limit: {args.max_delay:g} ms — " + ("PASS" if metrics["delay_target_met"] else "FAIL"))
        _print_text(f"Step overshoot: {metrics['step_overshoot_percent']:.6g} %")
        _print_text(f"Step settling time (±2%): {metrics['step_settling_2_percent_ms']:.6g} ms")
        if not args.quiet:
            _print_text("Group delay is frequency dependent; settling time is a separate metric.")
            _print_text("Delay covers this digital filter only, excluding ADC, buffering, communication and actuation.")
            _print_text("Minimum order for the amplitude mask; a failed delay target is reported, not relaxed.")
        if args.no_show or not SHOW_FIGURES:
            import matplotlib
            matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        figure = plot_design(data, args)
        try:
            directory.mkdir(parents=True, exist_ok=True)
            results_path = directory / "digital_filter.json"
            figure_path = directory / "digital_filter.png"
            document = {"family": "butterworth", "implementation": "causal_sos",
                        "inputs": {name: getattr(args, name) for name, _, _ in fields},
                        "metrics": metrics, "sos": data["sos"].tolist()}
            results_path.write_text(json.dumps(document, indent=2, allow_nan=False) + "\n", encoding="utf-8")
            figure.savefig(figure_path, dpi=180)
            copy_report_outputs([results_path, figure_path], REPORT_OUTPUT_DIR)
            if args.project is not None:
                _print_text(f"Results saved: {results_path}")
                _print_text(f"Graphs saved: {figure_path}")
            if SHOW_FIGURES and not args.no_show:
                plt.show()
        finally:
            plt.close(figure)
    except (ValueError, RuntimeError, UserWarning, OSError, EOFError, OverflowError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
