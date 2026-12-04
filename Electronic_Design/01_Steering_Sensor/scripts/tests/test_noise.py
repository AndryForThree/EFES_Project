import contextlib
import io
import math
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import numpy as np
from scipy.integrate import quad

import filter_optimizer as filters
from common.noise import first_order_noise, parse_noise_mask


class NoiseTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        patcher = patch.object(filters, "OUTPUT_DIR", Path(directory.name))
        patcher.start()
        self.addCleanup(patcher.stop)

    arguments = ["--FB=100", "--FS=10000", "--BITS=10", "--VREF=3.3", "--SIGNAL_AMPLITUDE=1"]

    def test_noise_rms_is_integrated_over_the_entire_spectrum(self):
        spectrum = first_order_noise(0.005, 30000)
        # Integrate a scaled frequency to avoid numerical problems with Hz→∞.
        variance = quad(lambda x: 2 * spectrum.psd(x * 30000) * 30000,
                        0, np.inf, epsabs=1e-14)[0]
        self.assertAlmostEqual(variance, 0.005 ** 2, places=13)
        self.assertAlmostEqual(spectrum.psd(30000) / spectrum.psd(0), 0.5)

    def test_lorentzian_aliasing_against_closed_form_first_order_integral(self):
        rms, noise_fc, fc = 0.005, 30000, 1000
        spectrum = first_order_noise(rms, noise_fc)
        signal_power = 0.5

        def primitive(f):
            return (noise_fc ** 2 * fc ** 2 / (noise_fc ** 2 - fc ** 2)
                    * (math.atan(f / fc) / fc - math.atan(f / noise_fc) / noise_fc))

        # The positive analog interval and its negative each contribute once.
        expected = (2 * rms ** 2 / (math.pi * noise_fc) / signal_power
                    * (primitive(10100) - primitive(9900)))
        actual = filters.aliasing_power_ratio(1, fc, 100, 10000,
                                             noise_spectrum=spectrum, signal_power=signal_power)
        self.assertAlmostEqual(actual / expected, 1, places=9)

    def test_flat_mask_matches_original_white_spectrum_when_normalized(self):
        signal_power, fb, fs = 0.5, 100, 10000
        asd = math.sqrt(signal_power / fb)
        spectrum = parse_noise_mask(f"0:{asd},11000:{asd},12000:0")
        for order in (1, 2, 4):
            original = filters.aliasing_power_ratio(order, 500, fb, fs)
            masked = filters.aliasing_power_ratio(order, 500, fb, fs,
                                                 noise_spectrum=spectrum, signal_power=signal_power)
            self.assertAlmostEqual(masked / original, 1, places=12)

    def test_noise_and_signal_levels_scale_the_power_ratio(self):
        def ratio(rms, signal_power):
            return filters.aliasing_power_ratio(1, 1000, 100, 10000,
                                                 noise_spectrum=first_order_noise(rms, 30000),
                                                 signal_power=signal_power)
        baseline = ratio(0.005, 0.5)
        self.assertAlmostEqual(ratio(0.010, 0.5) / baseline, 4)
        self.assertAlmostEqual(ratio(0.005, 2) / baseline, 0.25)

    def test_noise_shape_does_not_change_signal_distortion(self):
        spectra = [first_order_noise(0.005, 30000), first_order_noise(0.005, 3000)]
        values = [filters.aliasing_power_ratio(1, 1000, 100, 10000,
                                               noise_spectrum=s, signal_power=0.5) for s in spectra]
        self.assertNotEqual(*values)
        distortion = filters.passband_distortion(1, 1000, 100)
        for spectrum, aliasing in zip(spectra, values):
            total = filters.total_design_error(1000, 1, 100, 10000,
                                               noise_spectrum=spectrum, signal_power=0.5)
            self.assertAlmostEqual(total - math.sqrt(aliasing), distortion)

    def test_mask_interpolates_one_sided_asd_and_has_explicit_support(self):
        spectrum = parse_noise_mask("0:2e-5,100:2e-5,200:0")
        np.testing.assert_allclose(spectrum.psd([0, 100, 150, 200, 300]),
                                   np.array([4e-10, 4e-10, 1e-10, 0, 0]) / 2)
        self.assertTrue(spectrum.has_power(140, 150))
        self.assertFalse(spectrum.has_power(200, 300))

    def test_narrow_mask_band_is_not_missed_by_integration(self):
        spectrum = parse_noise_mask("0:0,10001:0,10001.001:1e-4,10001.002:0")
        actual = filters.aliasing_power_ratio(1, 1000, 100, 10000,
                                             noise_spectrum=spectrum, signal_power=0.5)
        expected = 2 / 0.5 * quad(
            lambda f: spectrum.psd(f) / (1 + (f / 1000) ** 2),
            10001, 10001.002, points=[10001.001], epsabs=1e-30,
        )[0]
        self.assertGreater(actual, 0)
        self.assertAlmostEqual(actual / expected, 1, places=7)

    def test_mask_without_aliasing_stops_at_first_order(self):
        spectrum = parse_noise_mask("0:1e-5,500:1e-5,1000:0")
        with self.assertWarnsRegex(RuntimeWarning, "search boundary"):
            rows = list(filters.optimize_orders(100, 10000, 74.6,
                                                 noise_spectrum=spectrum, signal_power=0.5))
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["aliasing"], 0)
        self.assertEqual(rows[0]["snra"], math.inf)

    def test_noise_cli_and_optional_mask(self):
        cases = [(["--NOISE_RMS=0.005", "--NOISE_FC=30000"], "white noise", "N=2"),
                 (["--NOISE_MASK=0:2e-5,30000:2e-5,40000:0"], "ASD mask", "N=2")]
        for options, label, last_order in cases:
            with self.subTest(options=options), patch("builtins.input", side_effect=AssertionError("unexpected prompt")):
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    self.assertEqual(filters.main(self.arguments + options), 0)
                self.assertIn(label, output.getvalue())
                self.assertIn(last_order, output.getvalue())

    def test_missing_noise_parameters_are_requested(self):
        with patch("builtins.input", side_effect=["0.005", "30000"]) as prompt:
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(filters.main(self.arguments), 0)
        self.assertEqual(prompt.call_count, 2)
        self.assertIn("--NOISE_RMS", prompt.call_args_list[0].args[0])
        self.assertIn("--NOISE_FC", prompt.call_args_list[1].args[0])

    def test_invalid_noise_inputs(self):
        for rms, fc in ((0, 30000), (-1, 30000), (0.005, 0), (math.nan, 30000), (0.005, math.inf)):
            with self.subTest(rms=rms, fc=fc), self.assertRaises(ValueError):
                first_order_noise(rms, fc)
        for specification in ("", "0:1e-5", "1:1e-5,2:0", "0:1e-5,0:0", "0:-1,2:0",
                              "0:nan,2:0", "0:1,inf:0", "0:1,2:1", "0:0,2:0", "0:1:2,3:0"):
            with self.subTest(specification=specification), self.assertRaises(ValueError):
                parse_noise_mask(specification)
        for options in (["--NOISE_RMS=0.005", "--NOISE_MASK=0:1e-5,1000:0"],
                        ["--NOISE_FC=30000", "--NOISE_MASK=0:1e-5,1000:0"]):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                filters.main(self.arguments + options)
            self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
