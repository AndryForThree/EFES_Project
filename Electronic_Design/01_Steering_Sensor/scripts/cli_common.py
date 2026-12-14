"""Shared terminal layout and input handling for the two CLI frontends."""

import argparse
import sys
import textwrap

from common.filter_calculations import TARGET_MARGIN_DB
from common.noise import first_order_noise, parse_noise_mask


OUTPUT_WIDTH = 80


def _format_number(value, width, precision=5, notation="g"):
    # Field widths are maximums too: never let a value move the next column.
    for style in dict.fromkeys((notation, "g", "e")):
        for digits in range(precision, 0 if style == "g" else -1, -1):
            text = format(value, f".{digits}{style}")
            if len(text) <= width:
                return text.rjust(width)
    return "#" * width


def _print_table_header(labels, units):
    widths = tuple(max(2, len(label), len(unit)) for label, unit in zip(labels, units))
    header = "  ".join(f"{label:>{width}}" for label, width in zip(labels, widths))
    padding = " " * max(0, (OUTPUT_WIDTH - len(header)) // 2)
    print(padding + header)
    print(padding + "  ".join(f"{unit:>{width}}" for unit, width in zip(units, widths)))
    print(padding + "-" * len(header))
    return widths


def _print_table_row(values, widths, db_columns=()):
    table_width = sum(widths) + 2 * (len(widths) - 1)
    padding = " " * max(0, (OUTPUT_WIDTH - table_width) // 2)
    print(padding + "  ".join(_format_number(value, width, 3, "f") if index in db_columns
                    else _format_number(value, width)
                    for index, (value, width) in enumerate(zip(values, widths))))


def _print_banner():
    print("=" * OUTPUT_WIDTH)
    print("ANALOG FILTER OPTIMIZER".center(OUTPUT_WIDTH))
    print("Butterworth anti-aliasing | Noise and SNR analysis".center(OUTPUT_WIDTH))
    print("=" * OUTPUT_WIDTH)


def _print_text(text=""):
    if not text:
        print()
        return
    print(textwrap.fill(text.strip(), width=OUTPUT_WIDTH,
                        initial_indent="  ", subsequent_indent="  ",
                        break_on_hyphens=False))


def _print_section(title, number):
    print()
    print("-" * OUTPUT_WIDTH)
    print(f"  {number:02d} / {title}")
    print("-" * OUTPUT_WIDTH)


class _EqualsHelpFormatter(argparse.HelpFormatter):
    def __init__(self, prog):
        super().__init__(prog, width=OUTPUT_WIDTH)

    def _format_action_invocation(self, action):
        text = super()._format_action_invocation(action)
        if action.option_strings and action.nargs != 0:
            return text.replace(" ", "=", 1)
        return text

    def _format_actions_usage(self, actions, groups):
        text = super()._format_actions_usage(actions, groups)
        for action in actions:
            if action.option_strings and action.nargs != 0:
                option = action.option_strings[0]
                value = self._format_args(action, self._get_default_metavar_for_optional(action))
                text = text.replace(f"{option} {value}", f"{option}={value}")
        return text


def add_common_arguments(parser):
    parser.add_argument("--FS", dest="fs", type=float, help="sampling rate in Hz")
    parser.add_argument("--BITS", dest="bits", type=int, help="ADC bits")
    parser.add_argument("--VREF", dest="vref", type=float, help="ADC reference / full input span in volts (input range 0..VREF)")
    parser.add_argument("--SIGNAL_AMPLITUDE", dest="signal_amplitude", type=float,
                        help="useful sine-wave peak amplitude relative to its mean in volts (not RMS or peak-to-peak)")
    noise_options = parser.add_mutually_exclusive_group()
    noise_options.add_argument("--NOISE_RMS", dest="noise_rms", type=float,
                               help="total noise RMS in volts, integrated over all frequencies before the analog filter")
    noise_options.add_argument("--NOISE_MASK", dest="noise_mask",
                               help="one-sided ASD in V/sqrt(Hz): Hz:ASD pairs separated by commas; "
                               "linear interpolation, start at 0 Hz, end at zero ASD; zero beyond last point")
    parser.add_argument("--NOISE_FC", dest="noise_fc", type=float,
                        help="assumed first-order noise -3 dB cutoff in Hz (not a hard band limit); "
                        "does not change useful-signal distortion")
    parser.add_argument("--MAX_REPLICAS", dest="max_replicas", type=int, default=1,
                        help="number of included replica pairs k=±1,...,±N (default: 1)")
    parser.add_argument("--TARGET_MARGIN", dest="target_margin", type=float, default=TARGET_MARGIN_DB,
                        help="required SNRa - SNRq in dB; negative values allowed (default: 20)")
    parser.add_argument("--QUIET", dest="quiet", action="store_true",
                        help="hide explanatory terminal text")
    parser.add_argument("--PROJECT", dest="project",
                        help="project name; files live in output/PROJECT for this activity")


def parse_arguments(parser, argv=None):
    arguments = list(sys.argv[1:] if argv is None else argv)
    for argument in arguments:
        if argument not in ("-h", "--help", "--QUIET", "--SHOW", "--NO_SHOW") and (not argument.startswith("--") or "=" not in argument):
            parser.error(f"use --NAME=VALUE with uppercase parameter names: {argument!r}")
    args = parser.parse_args(arguments)
    if getattr(args, "noise_mask", None) is not None and getattr(args, "noise_fc", None) is not None:
        parser.error("--NOISE_MASK cannot be combined with --NOISE_FC")
    return args


def acquisition_inputs(args):
    fields = [
        ("fs", "Sampling frequency [Hz]", float),
        ("bits", "ADC resolution [bits]", int),
        ("vref", "ADC reference / full input span [V]", float),
        ("signal_amplitude", "Sine-wave peak amplitude relative to mean [V]", float),
    ]
    if args.noise_mask is None:
        fields.extend([
            ("noise_rms", "Total input noise RMS over all frequencies [V]", float),
            ("noise_fc", "Assumed first-order noise cutoff [Hz]", float),
        ])
    return fields


def read_missing_inputs(args, fields):
    for name, label, conversion in fields:
        if getattr(args, name) is not None:
            continue
        option = "--" + name.upper()
        try:
            entered = input(f"  {option} ({label}) = ").strip()
        except EOFError:
            raise ValueError(f"{option} is required: pass it on the command line "
                             "or enter it at startup") from None
        if not entered:
            raise ValueError(f"{option} is required; an empty value is not allowed")
        try:
            setattr(args, name, conversion(entered))
        except ValueError:
            raise ValueError(f"{option}: invalid numeric value {entered!r}") from None


def noise_from_args(args):
    return (parse_noise_mask(args.noise_mask) if args.noise_mask is not None
            else first_order_noise(args.noise_rms, args.noise_fc))

