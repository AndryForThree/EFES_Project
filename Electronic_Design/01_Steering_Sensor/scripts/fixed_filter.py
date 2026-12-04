#!/usr/bin/env python3
"""Generate a portable integer Butterworth filter and its checked parameters."""

import argparse
import json
from pathlib import Path
import shutil
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from cli_common import (OUTPUT_WIDTH, _EqualsHelpFormatter, _print_section,
                        _print_text, parse_arguments, read_missing_inputs)
from common.report_output import copy_report_outputs
from fixed_point import design_fixed, frequency_and_delay_response
from project_io import project_directory


# Design parameters. None keeps the original interactive prompts.
DEFAULT_INPUTS = dict(fs=None, fc=None, input_min=None, input_max=None, order=1, project=None)

# Output settings
OUTPUT_DIR = Path(__file__).resolve().parents[1] / "output"
REPORT_OUTPUT_DIR = None
SHOW_FIGURES = True


def plot_comparison(data, fs, fc):
    import matplotlib.pyplot as plt

    fig, axes = plt.subplots(3, 1, figsize=(10, 10), constrained_layout=True)
    fig.suptitle(f"Butterworth order {data['order']} — float vs. integer coefficients", fontweight="bold")
    frequency = np.geomspace(fc / 100, fs / 2, 4097)
    band = np.linspace(0, fc, 1025)
    for sos, label, style in ((data["sos"], "Original", "-"),
                              (data["quantized_sos"], "Quantized", "--")):
        h, delay = frequency_and_delay_response(sos, frequency, band, fs)
        axes[0].semilogx(frequency, 20 * np.log10(np.maximum(np.abs(h), 1e-15)), style, label=label)
        axes[1].plot(band, delay, style, label=label)
    axes[0].axvline(fc, color="gray", linestyle=":")
    axes[0].set(xlabel="Frequency [Hz]", ylabel="Gain [dB]", ylim=(-80, 3))
    axes[1].set(xlabel="Frequency [Hz]", ylabel="Group delay [ms]")
    axes[2].plot(data["step_time"] * 1000, data["step_reference"], label="Float reference")
    axes[2].plot(data["step_time"] * 1000, data["step_integer"], "--", label="Integer arithmetic")
    axes[2].set(xlabel="Time [ms]", ylabel="Full-range step [input units]",
                xlim=(0, min(data["step_time"][-1] * 1000, 1000 / fc)))
    for ax in axes:
        ax.grid(True, alpha=0.3)
        ax.legend()
    return fig


def _parser():
    parser = argparse.ArgumentParser(formatter_class=_EqualsHelpFormatter, allow_abbrev=False,
        description="Export a Butterworth using 32-bit integer state and 64-bit products. "
                    "Use --NAME=VALUE; missing inputs are requested. No floating point on the MCU.")
    for option, conversion, help_text in (
        ("FS", float, "update frequency per channel [Hz]"),
        ("FC", float, "-3 dB cutoff [Hz], at most FS/4"),
        ("INPUT_MIN", int, "minimum input value [integer input units]"),
        ("INPUT_MAX", int, "maximum input value [integer input units]"),
        ("PROJECT", str, "project name; export into output/PROJECT"),
    ):
        parser.add_argument("--" + option, dest=option.lower(), type=conversion, help=help_text)
    parser.add_argument("--ORDER", dest="order", type=int, default=1,
                        help="Butterworth order, 1 to 32 (default: 1)")
    parser.add_argument("--NO_SHOW", dest="no_show", action="store_true", help="save graphs without opening a window")
    parser.set_defaults(**DEFAULT_INPUTS)
    return parser


def main(argv=None):
    parser = _parser()
    args = parse_arguments(parser, argv)
    print("=" * OUTPUT_WIDTH)
    print("INTEGER DIGITAL FILTER EXPORT".center(OUTPUT_WIDTH))
    print("Butterworth | Portable C | Automatic scaling".center(OUTPUT_WIDTH))
    print("=" * OUTPUT_WIDTH)
    try:
        fields = [(action.dest, action.help, action.type) for action in parser._actions
                  if action.type is not None]
        read_missing_inputs(args, fields)
        directory = project_directory(args.project, OUTPUT_DIR)
        data = design_fixed(args.fs, args.fc, args.input_min, args.input_max, args.order)
        metrics, config = data["metrics"], data["config"]
        _print_section("Integer implementation", 1)
        _print_text(f"Order: {args.order}; sections: {len(data['quantized_sos'])}")
        _print_text(f"State: int32_t with {config['fractional_bits']} fractional bits. Coefficient: Q30.")
        _print_text("Intermediates: int64_t. Output: rounded integer in input units.")
        _print_text("Initialization uses the supplied first value. Out-of-range inputs are clamped.")
        _print_text("Overflow check: PASS for all sequences within the configured range.")
        _print_section("Quantization check", 2)
        _print_text(f"Effective cutoff: {metrics['effective_cutoff_hz']:.9g} Hz; error {metrics['cutoff_error_percent']:+.6g} %")
        _print_text(f"Group delay at DC: {metrics['group_delay_dc_ms']:.6g} ms")
        if "group_delay_max_ms" in metrics:
            _print_text(f"Maximum group delay up to FC: {metrics['group_delay_max_ms']:.6g} ms")
        _print_text(f"Output error bound vs. float: {metrics['output_error_bound_input_units']:.6g} input units")
        _print_text(f"Maximum output error on test sequences: {metrics['sampled_max_output_error_input_units']:.6g} input units")
        _print_text("The bound includes coefficient, state and output rounding; simulations are additional checks.")
        if metrics["output_error_bound_input_units"] > 1:
            _print_text("Precision notice: the conservative error bound exceeds one input unit.")
        if args.no_show or not SHOW_FIGURES:
            import matplotlib
            matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        figure = plot_comparison(data, args.fs, args.fc)
        try:
            directory.mkdir(parents=True, exist_ok=True)
            source = Path(__file__).resolve().parent / "embedded"
            if args.order == 1:
                for name in ("lpf1.c", "lpf1.h"):
                    shutil.copyfile(source / name, directory / name)
                header = (
                    "#ifndef LPF1_CONFIG_H\n#define LPF1_CONFIG_H\n\n#include \"lpf1.h\"\n\n"
                    f"/* First-order Butterworth: Fc={args.fc:.17g} Hz, Fs={args.fs:.17g} Hz.\n"
                    " * Pass the initial sample to lpf1_init; check its bool return.\n"
                    " * Then call lpf1_update once per sample, preserving this instance. */\n"
                    "static const lpf1_config_t LPF1_CONFIG = {\n"
                    f"    .b_q30 = {config['b_q30']},\n"
                    f"    .input_min = {config['input_min']},\n"
                    f"    .input_max = {config['input_max']},\n"
                    f"    .fractional_bits = {config['fractional_bits']}\n"
                    "};\n\n#endif\n")
                (directory / "lpf1_config.h").write_text(header, encoding="utf-8")
                exported = ("lpf1.c", "lpf1.h", "lpf1_config.h")
            else:
                for name in ("lpf_sos.c", "lpf_sos.h"):
                    shutil.copyfile(source / name, directory / name)
                rows = ",\n".join("    {" + ", ".join(str(c) for c in row) + "}"
                                    for row in config["sections"])
                header = (
                    '#ifndef LPF_SOS_CONFIG_H\n#define LPF_SOS_CONFIG_H\n\n#include "lpf_sos.h"\n\n'
                    f"/* Butterworth order {args.order}, Fc={args.fc:.17g} Hz, Fs={args.fs:.17g} Hz.\n"
                    " * Initialize with lpf_sos_init; check its bool return.\n"
                    " * Call lpf_sos_update once per sample; use separate state per channel. */\n"
                    f"static const lpf_sos_coeff_t LPF_SOS_COEFFICIENTS[] = {{\n{rows}\n}};\n\n"
                    "static const lpf_sos_config_t LPF_SOS_CONFIG = {\n"
                    "    .sections = LPF_SOS_COEFFICIENTS,\n"
                    f"    .input_min = {args.input_min}, .input_max = {args.input_max},\n"
                    f"    .section_count = {len(config['sections'])},\n"
                    f"    .fractional_bits = {config['fractional_bits']}\n}};\n\n#endif\n")
                (directory / "lpf_sos_config.h").write_text(header, encoding="utf-8")
                exported = ("lpf_sos.c", "lpf_sos.h", "lpf_sos_config.h")
            prefix = "lpf1" if args.order == 1 else "lpf_sos"
            constant = "LPF1_CONFIG" if args.order == 1 else "LPF_SOS_CONFIG"
            # This facade keeps the application API unchanged when regenerated
            # for another order; only the underlying exported source differs.
            facade = (
                '#ifndef DIGITAL_FILTER_H\n#define DIGITAL_FILTER_H\n\n'
                f'#include "{prefix}_config.h"\n\n'
                f'typedef {prefix}_t digital_filter_t;\n\n'
                '/* Call init with the first sample and check its return value.\n'
                ' * Then update once per sample at the configured FS. */\n'
                'static inline bool digital_filter_init(digital_filter_t *filter, int32_t initial)\n'
                f'{{ return {prefix}_init(filter, &{constant}, initial); }}\n\n'
                'static inline void digital_filter_reset(digital_filter_t *filter, int32_t initial)\n'
                f'{{ {prefix}_reset(filter, initial); }}\n\n'
                'static inline int32_t digital_filter_update(digital_filter_t *filter, int32_t input)\n'
                f'{{ return {prefix}_update(filter, input); }}\n\n#endif\n')
            (directory / "digital_filter.h").write_text(facade, encoding="utf-8")
            document = {"schema_version": 1, "family": "butterworth", "order": args.order,
                        "inputs": {name: getattr(args, name) for name, _, _ in fields},
                        "config": config, "metrics": metrics}
            (directory / "digital_filter_fixed.json").write_text(
                json.dumps(document, indent=2, allow_nan=False) + "\n", encoding="utf-8")
            figure.savefig(directory / "digital_filter_fixed.png", dpi=180)
            exported += ("digital_filter.h", "digital_filter_fixed.json", "digital_filter_fixed.png")
            copy_report_outputs([directory / name for name in exported], REPORT_OUTPUT_DIR)
            _print_section("Generated files", 3)
            _print_text(str(directory))
            _print_text(", ".join(exported))
            if SHOW_FIGURES and not args.no_show:
                plt.show()
        finally:
            plt.close(figure)
    except (ValueError, RuntimeError, OSError, EOFError, OverflowError) as exc:
        parser.error(str(exc))
    return 0


if __name__ == "__main__":
    sys.exit(main())
