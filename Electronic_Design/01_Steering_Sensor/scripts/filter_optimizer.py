#!/usr/bin/env python3
"""CLI frontend for analog Butterworth anti-aliasing filter optimization."""

import argparse
from pathlib import Path
import sys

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
    max_replicas=1, target_margin=TARGET_MARGIN_DB,
)

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
DEFAULT_PROJECT = "analog_filter"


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
                "20*log10(2*SIGNAL_AMPLITUDE/VREF), plus the useful-band correction."),
    )
    parser.add_argument("--FB", dest="fb", type=float, help="useful bandwidth in Hz")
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
        copy_report_outputs([destination], REPORT_OUTPUT_DIR)
        if named_project and not args.quiet:
            _print_text()
            _print_text(f"Project saved: {destination}")
    except (ValueError, RuntimeError, OSError, EOFError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
