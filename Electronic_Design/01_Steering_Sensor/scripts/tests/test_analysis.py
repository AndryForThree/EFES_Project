import contextlib
import io
import math
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

import filter_analysis as analysis
from common import filter_engine as engine
import filter_optimizer as optimizer
from common.noise import first_order_noise, parse_noise_mask


class BandwidthAnalysisTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        patcher = patch.object(analysis, "OUTPUT_DIR", Path(directory.name))
        patcher.start()
        self.addCleanup(patcher.stop)

    @classmethod
    def setUpClass(cls):
        cls.spectrum = first_order_noise(0.005, 30000)
        cls.bands = np.array([1.0, 6.0, 10.0, 20.0, 60.0])
        cls.data = engine.bandwidth_sweep(2, 1250.815, cls.bands, 10000, 10, 3.3, 1, cls.spectrum)
        cls.arguments = [
            "--ORDER=2", "--FC=1250.815", "--BAND_MIN=1", "--BAND_MAX=60",
            "--FS=10000", "--BITS=10", "--VREF=3.3", "--SIGNAL_AMPLITUDE=1",
            "--NOISE_RMS=0.005", "--NOISE_FC=30000", "--POINTS=12",
        ]

    def test_frontends_use_the_same_engine(self):
        self.assertIs(optimizer.aliasing_power_ratio, engine.aliasing_power_ratio)
        self.assertIs(optimizer.quantization_snr, engine.quantization_snr)
        self.assertIs(analysis.bandwidth_sweep, engine.bandwidth_sweep)

    def test_sweep_matches_shared_scalar_formulas(self):
        for index, band in enumerate(self.bands):
            ratio = engine.aliasing_power_ratio(2, 1250.815, band, 10000,
                                               noise_spectrum=self.spectrum, signal_power=0.5)
            snrq = engine.quantization_snr(10, 3.3, 1, band, 10000)[1]
            self.assertAlmostEqual(self.data["snra"][index], engine.aliasing_snr(ratio))
            self.assertAlmostEqual(self.data["snrq"][index], snrq)
            self.assertAlmostEqual(self.data["target"][index], snrq + 20)

    def test_sweep_never_optimizes_the_fixed_filter(self):
        with patch.object(engine, "optimize_cutoff", side_effect=AssertionError("filter must stay fixed")):
            with patch.object(engine, "optimize_orders", side_effect=AssertionError("no order search")):
                data = engine.bandwidth_sweep(2, 1250.815, self.bands, 10000, 10, 3.3, 1, self.spectrum)
        np.testing.assert_array_equal(data["snra"], self.data["snra"])

    def test_first_order_noise_sweep_against_exact_integral(self):
        fc, noise_fc, rms = 1000, 30000, 0.005
        data = engine.bandwidth_sweep(1, fc, self.bands, 10000, 10, 3.3, 1, self.spectrum)

        def primitive(f):
            return (noise_fc ** 2 * fc ** 2 / (noise_fc ** 2 - fc ** 2)
                    * (math.atan(f / fc) / fc - math.atan(f / noise_fc) / noise_fc))

        for band, snra in zip(self.bands, data["snra"]):
            alias_power = (2 * rms ** 2 / (math.pi * noise_fc)
                           * (primitive(10000 + band) - primitive(10000 - band)))
            self.assertAlmostEqual(snra, 10 * math.log10(0.5 / alias_power), places=7)

    def test_broader_band_collects_more_aliasing_and_quantization_noise(self):
        self.assertTrue(np.all(np.diff(self.data["snra"]) < 0))
        self.assertTrue(np.all(np.diff(self.data["snrq"]) < 0))
        np.testing.assert_allclose(self.data["snrq"][:-1] - self.data["snrq"][1:],
                                   10 * np.log10(self.bands[1:] / self.bands[:-1]))

    def test_extra_replicas_lower_aliasing_snr_without_changing_quantization(self):
        more = engine.bandwidth_sweep(2, 1250.815, self.bands, 10000, 10, 3.3, 1,
                                      self.spectrum, max_replicas=3)
        self.assertTrue(np.all(more["snra"] < self.data["snra"]))
        np.testing.assert_array_equal(more["snrq"], self.data["snrq"])

    def test_narrow_band_mask_can_have_true_zero_aliasing(self):
        spectrum = parse_noise_mask("0:0,10020:0,10030:1e-5,10040:0")
        data = engine.bandwidth_sweep(2, 1250.815, [1, 10, 25, 60], 10000, 10, 3.3, 1, spectrum)
        self.assertTrue(np.all(np.isposinf(data["snra"][:2])))
        self.assertTrue(np.all(np.isfinite(data["snra"][2:])))
        fig = analysis.plot_sweep(data, 2, 1250.815, 10000, 1)
        try:
            fig.canvas.draw()
            self.assertTrue(any("∞" in label.get_text() for label in fig.axes[0].texts))
        finally:
            plt.close(fig)

    def test_graph_has_the_requested_curves_and_line_styles(self):
        fig = analysis.plot_sweep(self.data, 2, 1250.815, 10000, 1)
        try:
            lines = fig.axes[0].lines
            self.assertEqual(len(lines), 3)
            for line, name in zip(lines, ("snra", "snrq", "target")):
                np.testing.assert_array_equal(line.get_xdata(), self.bands)
                np.testing.assert_array_equal(line.get_ydata(), self.data[name])
            self.assertEqual(lines[1].get_linestyle(), "-")
            self.assertEqual(lines[2].get_linestyle(), "--")
        finally:
            plt.close(fig)

    def test_cli_saves_a_real_image_without_interactive_input(self):
        with tempfile.TemporaryDirectory() as directory:
            destination = Path(directory) / "bandwidth.png"
            with patch("builtins.input", side_effect=AssertionError("unexpected prompt")):
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(analysis.main(self.arguments + [f"--OUTPUT={destination}"]), 0)
            self.assertEqual(destination.read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
            self.assertEqual((Path(directory) / "bandwidth_full_band.png").read_bytes()[:8],
                             b"\x89PNG\r\n\x1a\n")

    def test_missing_filter_and_band_limits_are_requested(self):
        args = self.arguments[4:]
        with tempfile.TemporaryDirectory() as directory:
            with patch("builtins.input", side_effect=["2", "1250.815", "1", "60"]) as prompt:
                with contextlib.redirect_stdout(io.StringIO()):
                    analysis.main(args + [f"--OUTPUT={directory}/graph.png"])
        self.assertEqual(prompt.call_count, 4)

    def test_invalid_ranges_and_parameters(self):
        for bands in ([], [[1, 2]], [0], [-1], [math.nan], [math.inf], [5000], [6000]):
            with self.subTest(bands=bands), self.assertRaises(ValueError):
                engine.bandwidth_sweep(2, 1250.815, bands, 10000, 10, 3.3, 1, self.spectrum)
        for option in ("--ORDER=0", "--FC=0", "--BAND_MIN=60", "--BAND_MAX=5000", "--POINTS=1"):
            with self.subTest(option=option):
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    with self.assertRaises(SystemExit) as error:
                        analysis.main(self.arguments + [option])
                    self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
