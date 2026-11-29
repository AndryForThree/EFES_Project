#!/usr/bin/env python3
"""Design and check a causal digital Butterworth low-pass."""

import argparse
import json
import sys
import warnings

import numpy as np
from scipy import signal

from cli_common import (
    OUTPUT_WIDTH, _EqualsHelpFormatter, _print_section, _print_text,
    parse_arguments, read_missing_inputs,
)
from filter_engine import _positive
from project_io import project_directory


def design_filter(fs, f_pass, f_stop, a_pass, a_stop, max_delay):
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
    parser.add_argument("--PROJECT", dest="project", help="save digital_filter.json and digital_filter.png in outputs/PROJECT")
    parser.add_argument("--NO_SHOW", dest="no_show", action="store_true", help="save without opening graphs; requires PROJECT")
    parser.add_argument("--QUIET", dest="quiet", action="store_true", help="show results without explanations")
    return parser


def main(argv=None):
    parser = _parser()
    args = parse_arguments(parser, argv)
    print("=" * OUTPUT_WIDTH)
    print("DIGITAL FILTER DESIGN".center(OUTPUT_WIDTH))
    print("Causal Butterworth | Amplitude, delay and step response".center(OUTPUT_WIDTH))
    print("=" * OUTPUT_WIDTH)
    try:
        directory = project_directory(args.project) if args.project is not None else None
        if args.no_show and directory is None:
            raise ValueError("--NO_SHOW requires --PROJECT")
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
        if args.no_show:
            import matplotlib
            matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        figure = plot_design(data, args)
        try:
            if directory is not None:
                directory.mkdir(parents=True, exist_ok=True)
                document = {"family": "butterworth", "implementation": "causal_sos",
                            "inputs": {name: getattr(args, name) for name, _, _ in fields},
                            "metrics": metrics, "sos": data["sos"].tolist()}
                (directory / "digital_filter.json").write_text(
                    json.dumps(document, indent=2, allow_nan=False) + "\n", encoding="utf-8")
                figure.savefig(directory / "digital_filter.png", dpi=180)
                _print_text(f"Results saved: {directory / 'digital_filter.json'}")
                _print_text(f"Graphs saved: {directory / 'digital_filter.png'}")
            if not args.no_show:
                plt.show()
        finally:
            plt.close(figure)
    except (ValueError, RuntimeError, UserWarning, OSError, EOFError, OverflowError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
