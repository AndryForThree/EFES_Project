#!/usr/bin/env python3
"""CLI frontend for analog Butterworth anti-aliasing filter optimization."""

import argparse
import os
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

# Re-export numerical functions for existing callers of this original script.
from common.filter_calculations import (
    TARGET_MARGIN_DB, _band, _integer, _positive,
    aliasing_power_ratio, butterworth_magnitude, inband_noise_power,
    measurement_summary, passband_distortion, quantization_snr, sine_signal_power, total_design_error,
)
from common.filter_engine import MAX_NUMERICAL_ORDER, optimize_cutoff, optimize_orders
from common.report_output import copy_report_outputs
from cli_common import (
    acquisition_inputs, add_common_arguments, noise_from_args, parse_arguments, read_missing_inputs,
    OUTPUT_WIDTH, _EqualsHelpFormatter, _format_number, _print_banner,
    _print_section, _print_table_header, _print_table_row, _print_text,
)
from project_io import project_directory, save_project


# Design parameters. None keeps the original interactive prompts.
DEFAULT_INPUTS = dict(
    fb=None, fs=None, bits=None, vref=None, signal_amplitude=None,
    noise_rms=None, noise_fc=None, noise_mask=None,
    max_replicas=1, target_margin=TARGET_MARGIN_DB, show=False,
)

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
DEFAULT_PROJECT = "analog_filter"
GENERATE_FIGURES = True


def _noise_grid(spectrum, f_min, f_max):
    # A piecewise-linear ASD mask is exact at its corners, so sample every
    # segment densely; a smooth model uses a logarithmic grid
    if spectrum.frequencies:
        points = []
        frequencies = list(spectrum.frequencies)
        for left, right in zip(frequencies, frequencies[1:]):
            points.extend(np.linspace(left, right, 80))
        points.append(f_max)
        return np.unique(np.clip(np.asarray(points), f_min, f_max))
    return np.logspace(np.log10(f_min), np.log10(f_max), 3000)


def _has_display():
    return bool(os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))


def plot_design(args, selected, summary, spectrum):
    """Plot the noise model, the selected filter and the noise contributions."""
    import matplotlib.pyplot as plt
    from matplotlib.gridspec import GridSpec

    order = selected["order"]
    fc = selected["fc"]
    fs = args.fs
    fb = args.fb

    f_min = max(fb / 10, 1e-3)
    # Show the useful band, the mask support and the first alias lines;
    # extending to every replica would compress the plot for large counts
    mask_top = max(spectrum.frequencies) if spectrum.frequencies else 0.0
    f_max = max(1.5 * mask_top, 2 * fs)
    frequencies = _noise_grid(spectrum, f_min, f_max)
    asd = np.sqrt(2 * np.asarray(spectrum.psd(frequencies)))
    response = butterworth_magnitude(frequencies, order, fc)
    filtered_asd = asd * response
    peak = max(float(np.max(asd)) if asd.size else 0.0,
               float(np.max(filtered_asd)) if filtered_asd.size else 0.0, 1e-12)

    figure = plt.figure(figsize=(13, 8.5), constrained_layout=True)
    figure.patch.set_facecolor("#f7f9fc")
    layout = GridSpec(2, 2, figure=figure, height_ratios=(1.15, 1))
    spectrum_axes = figure.add_subplot(layout[0, :])
    gain_axes = figure.add_subplot(layout[1, 0])
    noise_axes = figure.add_subplot(layout[1, 1])
    for axes in (spectrum_axes, gain_axes, noise_axes):
        axes.set_facecolor("white")
        axes.grid(True, which="major", color="#cbd5e1", alpha=0.7)
        axes.spines[["top", "right"]].set_visible(False)

    _shade_bands(spectrum_axes, args)

    spectrum_axes.plot(frequencies, asd, color="#0f172a", linewidth=2.2,
                       label="input noise ASD")
    spectrum_axes.plot(frequencies, filtered_asd, color="#2563eb", linewidth=1.5,
                       linestyle="--", label="after analog filter")
    spectrum_axes.set_xscale("log")
    spectrum_axes.set_xlim(f_min, f_max)
    spectrum_axes.set_ylim(0, peak * 1.25)
    spectrum_axes.set_xlabel("Frequency [Hz]", labelpad=10)
    spectrum_axes.set_ylabel("ASD [V/√Hz]", labelpad=10)
    spectrum_axes.set_title(
        f"Noise model and alias windows — N={order}, Fc={fc:g} Hz, Fs={fs:g} Hz",
        loc="left", fontsize=11, color="#475569", pad=14)
    spectrum_axes.legend(loc="upper right", frameon=True, framealpha=0.95, fontsize=9)
    spectrum_axes.annotate(f"alias window\n±{fb:g} Hz at k·Fs",
                           xy=(fs, peak * 0.35), xytext=(fs * 0.45, peak * 0.7),
                           fontsize=9, color="#b91c1c",
                           arrowprops={"arrowstyle": "->", "color": "#b91c1c"})

    gain_db = 20 * np.log10(np.maximum(response, 1e-12))
    gain_axes.plot(frequencies, gain_db, color="#7c3aed", linewidth=2)
    gain_axes.set_xscale("log")
    gain_axes.set_xlim(f_min, f_max)
    gain_axes.set_ylim(-120, 5)
    gain_axes.set_xlabel("Frequency [Hz]", labelpad=10)
    gain_axes.set_ylabel("Analog gain [dB]", labelpad=10)
    gain_axes.set_title("Butterworth response and alias frequencies", loc="left",
                        fontsize=11, color="#475569", pad=10)
    attenuation = []
    for replica in range(1, args.max_replicas + 1):
        frequency = replica * fs
        if frequency > f_max:
            break
        gain_axes.axvline(frequency, color="#dc2626", linestyle=":", linewidth=1)
        level = float(20 * np.log10(max(butterworth_magnitude([frequency], order, fc)[0], 1e-12)))
        attenuation.append(f"k={replica}: {level:.0f} dB")
    if attenuation:
        gain_axes.text(0.03, 0.06, "Attenuation at k·Fs — " + ", ".join(attenuation),
                       transform=gain_axes.transAxes, fontsize=9, color="#475569")

    contributions = (
        ("in-band", summary["direct_power"], "#2563eb"),
        ("aliased", summary["alias_power"], "#dc2626"),
        ("quantization", summary["quantization_power"], "#d97706"),
        ("total", summary["total_power"], "#334155"),
    )
    rms_mv = [1000 * np.sqrt(max(power, 0)) for _, power, _ in contributions]
    noise_axes.bar([name for name, _, _ in contributions], rms_mv,
                   color=[colour for _, _, colour in contributions])
    for index, value in enumerate(rms_mv):
        noise_axes.text(index, value, f"{value:.3g} mV", ha="center", va="bottom", fontsize=9)
    noise_axes.set_ylim(0, max(rms_mv) * 1.2 if max(rms_mv) > 0 else 1)
    noise_axes.set_ylabel("Noise RMS [mV]", labelpad=10)
    noise_axes.set_title("Noise contributions in the useful band", loc="left",
                         fontsize=11, color="#475569", pad=10)
    noise_axes.text(0.03, 0.92,
                    f"SNR sensor {_db_text(summary['snr_sensor'])} · "
                    f"alias {_db_text(summary['snr_alias'])} · "
                    f"quantization {_db_text(summary['snr_quantization'])} · "
                    f"total {_db_text(summary['snr_total'])}",
                    transform=noise_axes.transAxes, fontsize=8.5, color="#475569", va="top")

    figure.suptitle("Analog anti-aliasing filter design", fontsize=17, fontweight="bold",
                    x=0.01, ha="left")
    figure.supxlabel(
        f"Useful band {fb:g} Hz · Signal amplitude {args.signal_amplitude:g} V · "
        f"{args.bits}-bit ADC, VREF {args.vref:g} V · {args.max_replicas} replica pair(s) · "
        f"target margin {args.target_margin:+g} dB",
        fontsize=9, color="#64748b")
    return figure


def _db_text(value):
    return "∞ dB" if not np.isfinite(value) else f"{value:.1f} dB"


def _shade_bands(axes, args):
    axes.axvspan(max(args.fb / 10, 1e-3), args.fb, color="#16a34a", alpha=0.12,
                 label="useful band")
    labelled = False
    for replica in range(1, args.max_replicas + 1):
        low = replica * args.fs - args.fb
        high = replica * args.fs + args.fb
        axes.axvspan(low, high, color="#dc2626", alpha=0.25,
                     label=None if labelled else "alias windows")
        labelled = True
        axes.axvline(replica * args.fs, color="#dc2626", linestyle=":", linewidth=1)


def _parser():
    parser = argparse.ArgumentParser(
        formatter_class=_EqualsHelpFormatter,
        allow_abbrev=False,
        description=("Compare analog Butterworth anti-aliasing filters (unity DC gain). "
                     "Use --NAME=VALUE. Missing inputs are requested at startup. "
                     "Cutoff search limits are fixed at FB/2 and FS. "
                     "Report aliasing in FB relative to useful-band power. "
                     "Orders increase from 1 until the useful-band margin reaches TARGET_MARGIN (default: 20 dB)."),
        epilog=("Useful signal is assumed confined to FB. Noise and signal levels must "
                "be referred to the same point before the analog filter. "
                "Choose NOISE_RMS with NOISE_FC, or NOISE_MASK. The first-order noise "
                "roll-off is an assumption, not a consequence of sensor signal bandwidth. "
                "Ideal uniform sampling; phase ignored. "
                "No coherent PWM noise, jitter, ADC nonlinearities or acquisition errors. "
                "Higher orders do not model cascaded unbuffered passive RC stages. "
                "SNRq assumes a sine-wave signal, white uncorrelated quantization noise "
                "and ideal digital band limiting: 6.02*BITS + 1.76 + "
                "20*log10(2*SIGNAL_AMPLITUDE/VREF), plus the useful-band correction. "
                "A design graph (filter.png) is saved next to filter.json; --SHOW opens it."),
    )
    parser.add_argument("--FB", dest="fb", type=float, help="useful bandwidth in Hz")
    parser.add_argument("--SHOW", dest="show", action="store_true",
                        help="open the graph window in addition to saving it")
    add_common_arguments(parser)
    parser.set_defaults(**DEFAULT_INPUTS)
    return parser


def main(argv=None):
    parser = _parser()
    args = parse_arguments(parser, argv)
    _print_banner()
    try:
        if args.project is not None:
            project_directory(args.project, OUTPUT_DIR)
        inputs = [("fb", "Useful bandwidth [Hz]", float)] + acquisition_inputs(args)
        read_missing_inputs(args, inputs)
        _band(args.fb, args.fs)
        _integer("max_replicas", args.max_replicas)
        nyquist, band = quantization_snr(args.bits, args.vref, args.signal_amplitude, args.fb, args.fs)
        spectrum = noise_from_args(args)
        signal_power = sine_signal_power(args.signal_amplitude)
        _positive("useful signal power", signal_power)
        fc_min = args.fb / 2
        fc_max = args.fs

        if not args.quiet:
            _print_section("Assumptions and formulas", 1)
            _print_text("Signal: confined to FB. Butterworth filters: unity DC gain; phase ignored.")
            if args.noise_mask is None:
                _print_text("Noise model: white noise with an assumed first-order roll-off.")
                _print_text("             Noise RMS is normalized over all frequencies before filtering.")
            else:
                _print_text("Noise model: one-sided ASD mask, linear interpolation; zero beyond last point.")
            _print_text("Sampling: ideal. Final digital filter: ideal low-pass retaining FB.")
            _print_text("Independent noise powers add; amplitude distortion is evaluated separately.")
            _print_text("All SNRs use useful-signal power Ps = SIGNAL_AMPLITUDE²/2 before filtering.")
            _print_text()
            _print_text("SNRq_Nyquist = 6.02*BITS + 1.76 + 20*log10(2*SIGNAL_AMPLITUDE/VREF)")
            _print_text("SNRq_Band = SNRq_Nyquist + 10*log10(FS/(2*FB))")
            _print_text("SNRtot = -10*log10(10^(-SNRn/10) + 10^(-SNRa/10) + 10^(-SNRq/10))")
            _print_text(f"Ideal quantization SNR: Nyquist band {nyquist:.3f} dB; useful band {band:.3f} dB")

        _print_section("Filter search", 1 if args.quiet else 2)
        if not args.quiet:
            _print_text(f"Cutoff search: [{fc_min:g}, {fc_max:g}] Hz (fixed at FB/2 and FS)")
            _print_text(f"Replica pairs included: {args.max_replicas} (k=±1,...,±{args.max_replicas}); finite-replica approximation.")
            _print_text("For each order: minimize E_total = Dist_max + Alias (engineering index).")
            _print_text(f"Start at N=1; stop when Margin = SNRa - SNRq >= {args.target_margin:g} dB.")
            _print_text("Dist_max: maximum amplitude attenuation. Alias: relative RMS aliasing.")
            _print_text()
        labels = ("N", "Fc_opt", "Dist_max", "Alias", "SNRa", "SNRq", "Margin", "E_total")
        units = ("", "Hz", "%", "%", "dB", "dB", "dB", "%")
        widths = _print_table_header(labels, units)
        results = []
        for row in optimize_orders(args.fb, args.fs, band,
                                   args.max_replicas, noise_spectrum=spectrum, signal_power=signal_power,
                                   target_margin=args.target_margin):
            results.append(row)
            values = (row['order'], row['fc'], 100 * row['distortion'],
                      100 * row['aliasing'], row['snra'], band,
                      row['margin'], 100 * row['total'])
            _print_table_row(values, widths, db_columns=(4, 5, 6))
        if not args.quiet:
            _print_text()
            _print_text(f"First order meeting the {args.target_margin:g} dB target: N={row['order']}, margin={row['margin']:.3f} dB.")
            _print_text("Higher orders increase circuit complexity; the index is not a circuit cost.")

        _print_section("Final SNR", 2 if args.quiet else 3)
        if not args.quiet:
            _print_text("All contributions below refer to FB after ideal digital band limiting.")
            _print_text("SNRn: direct sensor/input noise. SNRa: aliased noise. SNRq: quantization.")
            _print_text("SNRtot: combined noise; the lowest component SNR limits the result.")
            _print_text()
        widths = _print_table_header(
            ("N", "SNRn", "SNRa", "SNRq", "SNRtot"),
            ("", "dB", "dB", "dB", "dB"),
        )
        for result in results:
            summary = measurement_summary(result, args.fb, args.fs, args.bits, args.vref,
                                            args.signal_amplitude, spectrum)
            values = (result["order"], summary["snr_sensor"], summary["snr_alias"],
                      summary["snr_quantization"], summary["snr_total"])
            _print_table_row(values, widths, db_columns=(1, 2, 3, 4))
        named_project = args.project is not None
        if not named_project:
            args.project = DEFAULT_PROJECT
        destination = save_project(args, results[-1], summary, spectrum, OUTPUT_DIR)
        saved = [destination]
        figure_path = None
        if GENERATE_FIGURES:
            # Non-interactive backends cannot open a window; saving still works
            if args.show and not _has_display():
                import matplotlib
                matplotlib.use("Agg")
            import matplotlib.pyplot as plt
            figure = plot_design(args, results[-1], summary, spectrum)
            try:
                figure_path = destination.with_name("filter.png")
                figure.savefig(figure_path, dpi=180, facecolor=figure.get_facecolor())
                saved.append(figure_path)
                if args.show and _has_display():
                    plt.show()
            finally:
                plt.close(figure)
        copy_report_outputs(saved, REPORT_OUTPUT_DIR)
        if named_project and not args.quiet:
            _print_text()
            _print_text(f"Project saved: {destination}")
            if figure_path is not None:
                _print_text(f"Graph saved: {figure_path}")
    except (ValueError, RuntimeError, OSError, EOFError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
