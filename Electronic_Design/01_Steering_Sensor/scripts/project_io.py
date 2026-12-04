"""Project snapshots shared by the design and analysis frontends."""

import json
import math
from pathlib import Path
import re
import tempfile

from common.filter_calculations import _integer, _positive, quantization_snr, sine_signal_power
from common.noise import first_order_noise, parse_noise_mask


# Independent of the shell's working directory: both scripts find the same files.
OUTPUT_ROOT = Path(__file__).resolve().parents[1] / "output"


def project_directory(name, output_dir=None):
    if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", name):
        raise ValueError("PROJECT must be 1-64 letters/digits, '-' or '_', starting with a letter/digit")
    directory = (OUTPUT_ROOT if output_dir is None else Path(output_dir)) / name
    if directory.is_symlink():
        raise ValueError("PROJECT directory must not be a symbolic link")
    return directory


def save_project(args, selected, summary, spectrum, output_dir=None):
    """Store the selected design at full precision, never terminal-rounded values."""
    directory = project_directory(args.project, output_dir)
    if spectrum.frequencies:
        noise = {"type": "asd_mask", "frequencies_hz": list(spectrum.frequencies),
                 "asd_v_per_sqrt_hz": list(spectrum.densities),
                 "interpolation": "linear", "outside_support": "zero"}
    else:
        noise = {"type": "first_order_white", "rms_v": spectrum.rms, "cutoff_hz": spectrum.fc}
    metrics = {
        "distortion_max_percent": 100 * selected["distortion"],
        "aliasing_rms_percent": 100 * selected["aliasing"],
        "snr_alias_db": selected["snra"], "snr_quantization_db": summary["snr_quantization"],
        "snr_sensor_db": summary["snr_sensor"], "snr_total_db": summary["snr_total"],
        "margin_db": selected["margin"], "design_index_percent": 100 * selected["total"],
    }
    # Strict JSON has no Infinity. Null SNR is paired with explicit zero powers,
    # so a mask producing no aliasing can still be represented without ambiguity.
    metrics = {key: value if math.isfinite(value) else None for key, value in metrics.items()}
    metrics["aliasing_power_v2"] = summary["alias_power"]
    metrics["direct_noise_power_v2"] = summary["direct_power"]
    metrics["total_noise_power_v2"] = summary["total_power"]
    document = {
        "schema_version": 1, "project": args.project,
        "filter": {"family": "butterworth", "order": selected["order"],
                   "cutoff_hz": selected["fc"], "dc_gain": 1.0},
        "acquisition": {"sampling_frequency_hz": args.fs, "adc_bits": args.bits,
                        "vref_v": args.vref, "signal_peak_v": args.signal_amplitude},
        "design": {"bandwidth_hz": args.fb, "target_margin_db": args.target_margin,
                   "max_replicas": args.max_replicas, "cutoff_search_hz": [args.fb / 2, args.fs]},
        "noise": noise, "results": metrics,
        "assumptions": {"digital_filter": "ideal_lowpass", "sampling": "ideal",
                        "signal_reference": "unfiltered_useful_signal", "signal_power_v2": sine_signal_power(args.signal_amplitude),
                        "noise_sources": "uncorrelated", "replica_count": "positive_negative_pairs"},
    }
    contents = json.dumps(document, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    directory.mkdir(parents=True, exist_ok=True)
    destination = directory / "filter.json"
    temporary = None
    try:
        # A failed write must not leave a partial snapshot replacing a valid one.
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=directory,
                                         prefix=".filter-", suffix=".tmp", delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(contents)
        temporary.replace(destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    return destination


def _number(section, key):
    value = section[key]
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"Project field {key!r} must be a finite number")
    return value


def _reject_constant(value):
    raise ValueError(f"Invalid JSON constant {value!r}; use standard JSON values")


def load_project(name, output_dir=None):
    """Read and validate a saved design; return the CLI parameters for analysis."""
    path = project_directory(name, output_dir) / "filter.json"
    if not path.is_file():
        raise ValueError(f"Project {name!r} has no filter.json; run filter_optimizer.py --PROJECT={name} first")
    with path.open(encoding="utf-8") as stream:
        document = json.load(stream, parse_constant=_reject_constant)
    if not isinstance(document, dict) or type(document.get("schema_version")) is not int or document["schema_version"] != 1:
        raise ValueError("Unsupported project JSON schema; expected schema_version 1")
    if document.get("project") != name:
        raise ValueError("Project name inside filter.json does not match its directory")
    try:
        analog, acquisition, design, noise = (document[key] for key in ("filter", "acquisition", "design", "noise"))
        if analog["family"] != "butterworth" or _number(analog, "dc_gain") != 1:
            raise ValueError("Project filter must be Butterworth with unity DC gain")
        settings = {
            "order": _number(analog, "order"), "fc": _number(analog, "cutoff_hz"),
            "fs": _number(acquisition, "sampling_frequency_hz"), "bits": _number(acquisition, "adc_bits"),
            "vref": _number(acquisition, "vref_v"), "signal_amplitude": _number(acquisition, "signal_peak_v"),
            "max_replicas": _number(design, "max_replicas"),
            "design_bandwidth": _number(design, "bandwidth_hz"),
            "target_margin": _number(design, "target_margin_db"),
            "noise_mask": None, "noise_rms": None, "noise_fc": None,
        }
        _integer("saved filter order", settings["order"])
        _integer("saved replica count", settings["max_replicas"])
        _positive("saved cutoff", settings["fc"])
        quantization_snr(settings["bits"], settings["vref"], settings["signal_amplitude"],
                         settings["design_bandwidth"], settings["fs"])
        if noise["type"] == "first_order_white":
            settings["noise_rms"] = _number(noise, "rms_v")
            settings["noise_fc"] = _number(noise, "cutoff_hz")
            first_order_noise(settings["noise_rms"], settings["noise_fc"])
        elif noise["type"] == "asd_mask":
            frequencies, densities = noise["frequencies_hz"], noise["asd_v_per_sqrt_hz"]
            if (not isinstance(frequencies, list) or not isinstance(densities, list)
                    or len(frequencies) != len(densities)
                    or noise["interpolation"] != "linear" or noise["outside_support"] != "zero"):
                raise ValueError("Invalid project ASD mask or unsupported interpolation")
            settings["noise_mask"] = ",".join(f"{frequency}:{density}" for frequency, density in zip(frequencies, densities))
            parse_noise_mask(settings["noise_mask"])
        else:
            raise ValueError("Unsupported project noise model")
    except (KeyError, TypeError) as exc:
        raise ValueError(f"Missing or malformed project data in filter.json: {exc}") from None
    return settings
