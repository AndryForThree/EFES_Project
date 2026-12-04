#!/usr/bin/env python3
"""Plot fixed-analog-filter aliasing SNR versus ideal digital bandwidth."""

import argparse
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from cli_common import (
    _EqualsHelpFormatter, _print_banner, _print_section, _print_text,
    acquisition_inputs, add_common_arguments, noise_from_args,
    parse_arguments, read_missing_inputs,
)
from common.filter_calculations import TARGET_MARGIN_DB, _band, _integer, bandwidth_sweep
from common.report_output import copy_report_outputs
from project_io import load_project, project_directory


# Design parameters. A saved project supplies the physical inputs when selected.
DEFAULT_INPUTS = dict(
    order=None, fc=None, fs=None, bits=None, vref=None, signal_amplitude=None,
    noise_rms=None, noise_fc=None, noise_mask=None, max_replicas=1,
    target_margin=TARGET_MARGIN_DB, band_min=None, band_max=None, points=200,
)

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = True


def plot_sweep(data, order, fc, fs, max_replicas):
    # Import plotting only in this frontend; the shared engine needs no GUI.
    import matplotlib.pyplot as plt

    bands, snra, snrq, target = (data[key] for key in ("bandwidths", "snra", "snrq", "target"))
    fig, ax = plt.subplots(figsize=(10, 6), constrained_layout=True)
    fig.patch.set_facecolor("#f7f9fc")
    ax.set_facecolor("white")
    ax.plot(bands, snra, color="#2563eb", linewidth=2.3, label="SNRa — aliasing")
    ax.plot(bands, snrq, color="#334155", linewidth=1.8, linestyle="-", label="SNRq — quantization")
    target_margin = float(target[0] - snrq[0])
    ax.plot(bands, target, color="#d97706", linewidth=1.8, linestyle="--",
            label=f"Target — SNRq {target_margin:+g} dB")
    ax.fill_between(bands, target, snra, where=np.isfinite(snra) & (snra >= target),
                    color="#16a34a", alpha=0.10, interpolate=True)

    # Zero spectral support really means infinite aliasing SNR. Mark it above
    # finite curves instead of silently losing it or inventing a finite value.
    infinite = np.isposinf(snra)
    if np.any(infinite):
        finite_values = np.concatenate((snrq, target, snra[np.isfinite(snra)]))
        upper = float(np.max(finite_values)) + 8
        ax.scatter(bands[infinite], np.full(np.count_nonzero(infinite), upper),
                   marker="^", s=14, color="#2563eb", zorder=3)
        ax.text(0.02, 0.02, "▲ SNRa = ∞: no noise aliases into these bands in this model.",
                transform=ax.transAxes, fontsize=9, color="#2563eb")

    ax.set_xscale("log")
    ax.set_xlim(float(np.min(bands)), float(np.max(bands)))
    ax.set_xlabel("Selected ideal digital bandwidth [Hz]", labelpad=10)
    ax.set_ylabel("SNR [dB]", labelpad=10)
    ax.set_title(f"Fixed analog Butterworth: N={order}, Fc={fc:g} Hz, Fs={fs:g} Hz",
                 loc="left", fontsize=11, color="#475569", pad=14)
    fig.suptitle("Aliasing margin vs. digital bandwidth", fontsize=17, fontweight="bold", x=0.04, ha="left")
    ax.grid(True, which="major", color="#cbd5e1", alpha=0.7)
    ax.grid(True, which="minor", color="#e2e8f0", alpha=0.5)
    ax.spines[["top", "right"]].set_visible(False)
    ax.legend(loc="best", frameon=True, framealpha=0.95)
    fig.supxlabel(f"Ideal digital low-pass · Constant signal RMS reference · {max_replicas} replica pair(s)",
                  fontsize=9, color="#64748b")
    return fig


def _parser():
    parser = argparse.ArgumentParser(
        formatter_class=_EqualsHelpFormatter, allow_abbrev=False,
        description="Analyze a fixed analog filter. Use --NAME=VALUE; missing physical inputs are requested.",
        epilog="Each point assumes an ideal digital low-pass with the selected bandwidth. "
               "The analog order and cutoff stay fixed; no optimization or real signal waveform is used. "
               "The plotted margin compares integrated noise powers, not a pointwise PSD guarantee.",
    )
    parser.add_argument("--ORDER", dest="order", type=int, help="fixed analog Butterworth order")
    parser.add_argument("--FC", dest="fc", type=float, help="fixed analog cutoff in Hz")
    parser.add_argument("--BAND_MIN", dest="band_min", type=float, help="minimum digital bandwidth in Hz")
    parser.add_argument("--BAND_MAX", dest="band_max", type=float, help="maximum digital bandwidth in Hz, below FS/2")
    parser.add_argument("--POINTS", dest="points", type=int, default=200,
                        help="number of logarithmically spaced bands (default: 200)")
    parser.add_argument("--OUTPUT", dest="output", help="save to this image/PDF path instead of opening a window; "
                        "relative paths in project mode are inside the project directory")
    parser.add_argument("--NO_SHOW", dest="no_show", action="store_true",
                        help="save the project graph without opening a window (requires PROJECT or OUTPUT)")
    add_common_arguments(parser)
    parser.set_defaults(**DEFAULT_INPUTS)
    return parser


def main(argv=None):
    parser = _parser()
    arguments = list(sys.argv[1:] if argv is None else argv)
    args = parse_arguments(parser, arguments)
    _print_banner()
    try:
        directory = None
        if args.project is not None:
            directory = project_directory(args.project, OUTPUT_DIR)
            # Project snapshots are authoritative. Mixing a saved design with
            # manual physical overrides could silently analyze another circuit.
            physical_options = {"--ORDER", "--FC", "--FS", "--BITS", "--VREF", "--SIGNAL_AMPLITUDE",
                                "--NOISE_RMS", "--NOISE_FC", "--NOISE_MASK", "--MAX_REPLICAS", "--TARGET_MARGIN"}
            overrides = [argument.partition("=")[0] for argument in arguments
                         if argument.partition("=")[0] in physical_options]
            if overrides:
                raise ValueError("--PROJECT already defines physical inputs; omit " + ", ".join(overrides))
            settings = load_project(args.project, OUTPUT_DIR)
            if args.band_max is None:
                args.band_max = settings.pop("design_bandwidth")
            else:
                settings.pop("design_bandwidth")
            for name, value in settings.items():
                setattr(args, name, value)
        if args.no_show and directory is None and args.output is None:
            raise ValueError("--NO_SHOW requires --PROJECT or --OUTPUT so the graph can be saved")
        fields = [
            ("order", "Fixed analog Butterworth order", int),
            ("fc", "Fixed analog cutoff [Hz]", float),
            ("band_min", "Minimum digital bandwidth [Hz]", float),
            ("band_max", "Maximum digital bandwidth [Hz]", float),
        ] + acquisition_inputs(args)
        read_missing_inputs(args, fields)
        _integer("POINTS", args.points)
        if args.points < 2:
            raise ValueError("POINTS must be at least 2")
        _band(args.band_min, args.fs)
        _band(args.band_max, args.fs)
        if args.band_min >= args.band_max:
            raise ValueError("BAND_MIN must be smaller than BAND_MAX")
        spectrum = noise_from_args(args)

        def sweep(bands):
            return bandwidth_sweep(args.order, args.fc, bands, args.fs, args.bits,
                                   args.vref, args.signal_amplitude, spectrum, args.max_replicas,
                                   target_margin=args.target_margin)

        # The engine requires B < Fs/2: approach Nyquist from below without
        # changing its strict band validation or extrapolating the noise model.
        wide_data = None
        if args.fs / 2 > 1:
            wide_bands = np.geomspace(1, np.nextafter(args.fs / 2, 0), args.points)
            wide_data = sweep(wide_bands)
        bands = np.geomspace(args.band_min, args.band_max, args.points)
        data = sweep(bands)
        _print_section("Fixed-filter bandwidth analysis", 1)
        if not args.quiet:
            _print_text("The analog filter stays fixed. Only the ideal digital bandwidth changes.")
            _print_text(f"Solid lines: SNRa and SNRq. Dashed line: SNRq {args.target_margin:+g} dB.")
            margin = data["snra"] - data["snrq"]
            _print_text(f"Minimum sampled margin: {float(np.min(margin)):.3f} dB.")
        standard_directory = OUTPUT_DIR if directory is None else directory
        destination = standard_directory / "bandwidth_analysis.png"
        if args.output is not None:
            destination = Path(args.output)
            if directory is not None and not destination.is_absolute():
                destination = directory / destination
        if args.output is not None or args.no_show or not SHOW_FIGURES:
            import matplotlib
            matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        figures = []
        try:
            if wide_data is not None:
                wide_figure = plot_sweep(wide_data, args.order, args.fc, args.fs, args.max_replicas)
                figures.append((wide_figure, destination.with_name(
                    destination.stem + "_full_band" + destination.suffix)))
                wide_figure.axes[0].set_xlim(1, args.fs / 2)
                wide_figure.suptitle("Aliasing margin — 1 Hz to Nyquist", fontsize=17,
                                    fontweight="bold", x=0.04, ha="left")
            elif not args.quiet:
                _print_text("Full-band graph skipped: FS/2 must exceed 1 Hz.")
            figure = plot_sweep(data, args.order, args.fc, args.fs, args.max_replicas)
            figures.append((figure, destination))
            saved = []
            for figure, path in figures:
                standard_path = standard_directory / path.name
                standard_path.parent.mkdir(parents=True, exist_ok=True)
                figure.savefig(standard_path, dpi=180, facecolor=figure.get_facecolor())
                saved.append(standard_path)
                if path.resolve() != standard_path.resolve():
                    path.parent.mkdir(parents=True, exist_ok=True)
                    figure.savefig(path, dpi=180, facecolor=figure.get_facecolor())
                if args.output is not None or directory is not None:
                    _print_text(f"Graph saved: {path}")
            copy_report_outputs(saved, REPORT_OUTPUT_DIR)
            if SHOW_FIGURES and args.output is None and not args.no_show:
                plt.show()
        finally:
            for figure, _ in figures:
                plt.close(figure)
    except (ValueError, RuntimeError, OSError, EOFError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
