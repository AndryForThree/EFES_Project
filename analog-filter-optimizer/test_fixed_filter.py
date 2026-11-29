import contextlib
import ctypes
import io
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import matplotlib
matplotlib.use("Agg")
import numpy as np
from scipy import signal

import fixed_filter
from fixed_point import design_fixed, simulate
import project_io


class Config(ctypes.Structure):
    _fields_ = [("b_q30", ctypes.c_int32), ("input_min", ctypes.c_int32),
                ("input_max", ctypes.c_int32), ("fractional_bits", ctypes.c_uint8)]


class State(ctypes.Structure):
    _fields_ = [("config", Config), ("previous_input", ctypes.c_int32),
                ("output_fixed", ctypes.c_int32)]


class SosCoefficients(ctypes.Structure):
    _fields_ = [(name, ctypes.c_int32) for name in ("b0", "b1", "b2", "a1", "a2")]


class SosConfig(ctypes.Structure):
    _fields_ = [("sections", ctypes.POINTER(SosCoefficients)),
                ("input_min", ctypes.c_int32), ("input_max", ctypes.c_int32),
                ("section_count", ctypes.c_uint8), ("fractional_bits", ctypes.c_uint8)]


class SosSectionState(ctypes.Structure):
    _fields_ = [(name, ctypes.c_int32) for name in ("x1", "x2", "y1", "y2")]


class SosState(ctypes.Structure):
    _fields_ = [("config", SosConfig), ("state", SosSectionState * 16), ("saturated", ctypes.c_bool)]


class FixedFilterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.directory = Path(cls.temporary.name)
        cls.source = Path(fixed_filter.__file__).parent / "embedded"
        subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
                        str(cls.source / "lpf1.c"), str(cls.source / "lpf_sos.c"),
                        "-o", str(cls.directory / "filter.so")], check=True)
        cls.library = ctypes.CDLL(str(cls.directory / "filter.so"))
        cls.library.lpf1_init.argtypes = [ctypes.POINTER(State), ctypes.POINTER(Config), ctypes.c_int32]
        cls.library.lpf1_init.restype = ctypes.c_bool
        cls.library.lpf1_update.argtypes = [ctypes.POINTER(State), ctypes.c_int32]
        cls.library.lpf1_update.restype = ctypes.c_int32
        cls.library.lpf1_reset.argtypes = [ctypes.POINTER(State), ctypes.c_int32]
        cls.library.lpf_sos_init.argtypes = [ctypes.POINTER(SosState), ctypes.POINTER(SosConfig), ctypes.c_int32]
        cls.library.lpf_sos_init.restype = ctypes.c_bool
        cls.library.lpf_sos_update.argtypes = [ctypes.POINTER(SosState), ctypes.c_int32]
        cls.library.lpf_sos_update.restype = ctypes.c_int32
        cls.library.lpf_sos_reset.argtypes = [ctypes.POINTER(SosState), ctypes.c_int32]

    def test_cutoff_and_bounds(self):
        data = design_fixed(10000, 6, 0, 1023)
        metrics = data["metrics"]
        self.assertEqual(data["config"]["fractional_bits"], 21)
        self.assertLess(abs(metrics["effective_cutoff_hz"] - 6), 1e-6)
        self.assertLess(metrics["output_error_bound_input_units"], 0.501)
        self.assertLessEqual(metrics["sampled_max_output_error_input_units"],
                             metrics["output_error_bound_input_units"])
        _, h = signal.freqz(data["quantized_b"], data["quantized_a"],
                            worN=[metrics["effective_cutoff_hz"]], fs=10000)
        self.assertAlmostEqual(abs(h[0]), 1 / np.sqrt(2), places=10)

    def test_c_matches_python_for_unsigned_signed_and_full_32bit_inputs(self):
        for fs, fc, lo, hi in ((10000, 6, 0, 1023), (10000, 6, -512, 511),
                               (400, 100, -(1 << 31), (1 << 31) - 1),
                               (10000, 6, -(1 << 31), (1 << 31) - 1)):
            with self.subTest(lo=lo, hi=hi, fc=fc):
                config = design_fixed(fs, fc, lo, hi)["config"]
                c_config = Config(**config)
                state = State()
                self.assertTrue(self.library.lpf1_init(ctypes.byref(state), ctypes.byref(c_config), lo))
                rng = np.random.default_rng(2)
                samples = np.concatenate((np.tile([lo, hi], 100),
                                          rng.integers(lo, hi + 1, size=1000, dtype=np.int64),
                                          np.full(1000, hi, dtype=np.int64)))
                expected_state, expected = simulate(config, samples, lo)
                actual, internal = [], []
                for sample in samples:
                    actual.append(self.library.lpf1_update(ctypes.byref(state), int(sample)))
                    internal.append(state.output_fixed / (1 << config["fractional_bits"]))
                np.testing.assert_array_equal(actual, expected)
                np.testing.assert_array_equal(internal, expected_state)
                self.assertTrue(np.all((lo <= np.array(actual)) & (np.array(actual) <= hi)))
                self.library.lpf1_reset(ctypes.byref(state), hi)
                self.assertEqual(self.library.lpf1_update(ctypes.byref(state), hi), hi)

    def test_initialization_clamping_and_invalid_config(self):
        state = State()
        config = Config(**design_fixed(10000, 6, 0, 1023)["config"])
        self.assertTrue(self.library.lpf1_init(ctypes.byref(state), ctypes.byref(config), 5000))
        self.assertEqual(self.library.lpf1_update(ctypes.byref(state), 5000), 1023)
        self.library.lpf1_reset(ctypes.byref(state), -500)
        self.assertEqual(self.library.lpf1_update(ctypes.byref(state), -500), 0)
        for attribute, value in (("b_q30", 0), ("b_q30", (1 << 29) + 1),
                                 ("fractional_bits", 31), ("input_max", -1)):
            invalid = Config(**{**{name: getattr(config, name) for name, _ in Config._fields_}, attribute: value})
            self.assertFalse(self.library.lpf1_init(ctypes.byref(state), ctypes.byref(invalid), 0))

    def test_invalid_designs(self):
        for inputs in ((10000, 0, 0, 1023), (10000, 3000, 0, 1023),
                       (10000, 6, 5, 5), (10000, 6, 0, 1 << 31),
                       (float("inf"), 6, 0, 1023), (10000, 1e-10, 0, 1023)):
            with self.subTest(inputs=inputs), self.assertRaises(ValueError):
                design_fixed(*inputs)

    def test_configurable_order_and_quantized_frequency_response(self):
        for order in (2, 3, 4, 5, 8):
            with self.subTest(order=order):
                data = design_fixed(10000, 6, 0, 1023, order)
                self.assertEqual(len(data["config"]["sections"]), (order + 1) // 2)
                self.assertLess(abs(data["metrics"]["cutoff_error_percent"]), 0.02)
                _, ideal = signal.sosfreqz(data["sos"], worN=[0, 1, 6, 10, 100], fs=10000)
                _, expected = signal.sosfreqz(signal.butter(order, 6, fs=10000, output="sos"),
                                             worN=[0, 1, 6, 10, 100], fs=10000)
                np.testing.assert_allclose(ideal, expected, rtol=1e-8, atol=1e-10)
                self.assertLessEqual(data["metrics"]["sampled_max_output_error_input_units"],
                                     data["metrics"]["output_error_bound_input_units"])
                self.assertTrue(all(bound < (1 << 31) for bound in data["metrics"]["state_bounds_fixed_units"]))
        for order in (0, -1, 33, True, 2.5):
            with self.subTest(order=order), self.assertRaises(ValueError):
                design_fixed(10000, 6, 0, 1023, order)
        with self.assertRaisesRegex(ValueError, "headroom"):
            design_fixed(10000, 6, -(1 << 31), (1 << 31) - 1, 3)

    def test_sos_c_is_bit_exact_and_preserves_overshoot(self):
        for order, lo, hi in ((2, 0, 1023), (3, -512, 511), (4, 0, 1023), (5, 0, 1023)):
            with self.subTest(order=order):
                data = design_fixed(10000, 6, lo, hi, order)
                config = data["config"]
                coefficients = (SosCoefficients * len(config["sections"]))( 
                    *(SosCoefficients(*row) for row in config["sections"]))
                c_config = SosConfig(coefficients, lo, hi, len(coefficients), config["fractional_bits"])
                state = SosState()
                self.assertTrue(self.library.lpf_sos_init(ctypes.byref(state), ctypes.byref(c_config), lo))
                rng = np.random.default_rng(3)
                samples = np.concatenate((np.full(6000, hi), np.full(6000, lo),
                                          rng.integers(lo, hi + 1, 1000)))
                expected_state, expected = simulate(config, samples, lo)
                actual, internal = [], []
                for sample in samples:
                    actual.append(self.library.lpf_sos_update(ctypes.byref(state), int(sample)))
                    internal.append(state.state[len(coefficients) - 1].y1 / (1 << config["fractional_bits"]))
                np.testing.assert_array_equal(actual, expected)
                np.testing.assert_array_equal(internal, expected_state)
                self.assertFalse(state.saturated)
                self.assertGreater(max(actual), hi)  # Do not clip real filter overshoot to the ADC range.
                self.library.lpf_sos_reset(ctypes.byref(state), hi)
                self.assertEqual(self.library.lpf_sos_update(ctypes.byref(state), hi), hi)

    def test_sos_export_compiles_with_undefined_behavior_checks(self):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(project_io, "OUTPUT_ROOT", Path(directory)):
                with contextlib.redirect_stdout(io.StringIO()):
                    fixed_filter.main(["--PROJECT=sos", "--ORDER=3", "--FS=10000", "--FC=6",
                                       "--INPUT_MIN=0", "--INPUT_MAX=1023", "--NO_SHOW"])
            destination = Path(directory) / "sos"
            document = json.loads((destination / "digital_filter_fixed.json").read_text())
            self.assertEqual(document["order"], 3)
            runner = destination / "check.c"
            runner.write_text('''#include "digital_filter.h"
#include <assert.h>
#include <limits.h>
int main(void) {
    digital_filter_t f;
    assert(digital_filter_init(&f, 0));
    for (int i=0; i<50000; ++i)
        (void)digital_filter_update(&f, i % 20000 < 10000 ? INT32_MIN : INT32_MAX);
    assert(!f.saturated);
    digital_filter_reset(&f, 1023);
    assert(digital_filter_update(&f, 1023) == 1023);
    return 0;
}
''')
            executable = destination / "check"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                            str(runner), str(destination / "lpf_sos.c"), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

    def test_cli_exports_compilable_c_without_changing_analog_project(self):
        with tempfile.TemporaryDirectory() as directory:
            destination = Path(directory) / "test"
            destination.mkdir()
            (destination / "filter.json").write_text("existing analog snapshot")
            with patch.object(project_io, "OUTPUT_ROOT", Path(directory)):
                with patch("builtins.input", side_effect=["10000", "6", "0", "1023", "test"]) as prompt:
                    with contextlib.redirect_stdout(io.StringIO()):
                        self.assertEqual(fixed_filter.main(["--NO_SHOW"]), 0)
                self.assertEqual(prompt.call_count, 5)
            document = json.loads((destination / "digital_filter_fixed.json").read_text())
            self.assertEqual(document["config"]["input_max"], 1023)
            self.assertEqual((destination / "filter.json").read_text(), "existing analog snapshot")
            self.assertEqual((destination / "digital_filter_fixed.png").read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
            # Exercise the exported configuration and full-range transitions
            # with undefined-behavior checks enabled on the actual C runtime.
            runner = destination / "check.c"
            runner.write_text('''#include "digital_filter.h"
#include <assert.h>
#include <limits.h>
int main(void) {
    digital_filter_t f;
    assert(digital_filter_init(&f, 0));
    for (int i=0; i<10000; ++i) {
        int32_t y = digital_filter_update(&f, i % 2 ? INT32_MIN : INT32_MAX);
        assert(y >= 0 && y <= 1023);
    }
    const lpf1_config_t full = { 536870912, INT32_MIN, INT32_MAX, 0 };
    assert(lpf1_init(&f, &full, INT32_MIN));
    for (int i=0; i<10000; ++i)
        (void)lpf1_update(&f, i % 2 ? INT32_MIN : INT32_MAX);
    return 0;
}
''')
            executable = destination / "check"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                            str(runner), str(destination / "lpf1.c"), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    unittest.main()
