import contextlib
import io
import math
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from scipy.integrate import quad

import filter_optimizer as filters
from common.filter_calculations import evaluate_filter
from common.noise import first_order_noise, parse_noise_mask


class MeasurementSummaryTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        patcher = patch.object(filters, "OUTPUT_DIR", Path(directory.name))
        patcher.start()
        self.addCleanup(patcher.stop)

    @classmethod
    def setUpClass(cls):
        cls.spectrum = first_order_noise(0.005, 30000)
        cls.rows = [filters.optimize_cutoff(order, 100, 10000,
                                            noise_spectrum=cls.spectrum, signal_power=0.5)
                    for order in (1, 2)]

    def summary(self, row):
        return filters.measurement_summary(row, 100, 10000, 10, 3.3, 1, self.spectrum)

    def test_direct_white_noise_integral_against_closed_form(self):
        asd, fc, fb = 2e-5, 400, 100
        spectrum = parse_noise_mask(f"0:{asd},200:{asd},300:0")
        expected = asd ** 2 * fc * math.atan(fb / fc)
        actual = filters.inband_noise_power(1, fc, fb, spectrum)
        self.assertAlmostEqual(actual / expected, 1, places=12)

    def test_direct_sensor_noise_against_independent_integral(self):
        fc, fb, rms, noise_fc = 1000, 100, 0.005, 30000
        expected = quad(lambda f: 2 * rms ** 2 / (math.pi * noise_fc)
                        / ((1 + (f / noise_fc) ** 2) * (1 + (f / fc) ** 2)),
                        0, fb, epsabs=1e-16)[0]
        actual = filters.inband_noise_power(1, fc, fb, self.spectrum)
        self.assertAlmostEqual(actual / expected, 1, places=12)

    def test_noise_rms_adds_in_quadrature(self):
        summary = self.summary(self.rows[1])
        powers = [summary[name] for name in ("direct_power", "alias_power", "quantization_power")]
        self.assertAlmostEqual(summary["total_power"] / sum(powers), 1, places=12)
        self.assertGreater(summary["total_power"], max(powers))
        self.assertLess(summary["total_power"], sum(math.sqrt(p) for p in powers) ** 2)
        self.assertAlmostEqual(summary["snr_total"], 68.510, places=3)

    def test_all_snrs_share_the_useful_signal_reference(self):
        row = self.rows[1]
        summary = self.summary(row)
        self.assertEqual(summary["signal_power"], 0.5)
        for name, power in (("snr_sensor", "direct_power"), ("snr_alias", "alias_power"),
                            ("snr_quantization", "quantization_power"), ("snr_total", "total_power")):
            self.assertAlmostEqual(summary[name], 10 * math.log10(0.5 / summary[power]))
        self.assertAlmostEqual(summary["snr_alias"], row["snra"])
        _, snrq = filters.quantization_snr(10, 3.3, 1, 100, 10000)
        self.assertAlmostEqual(summary["snr_quantization"], snrq)

    def test_quantization_power_does_not_depend_on_signal_amplitude(self):
        row = self.rows[1]
        full = self.summary(row)
        half = filters.measurement_summary(row, 100, 10000, 10, 3.3, 0.5, self.spectrum)
        self.assertAlmostEqual(full["quantization_power"] / half["quantization_power"], 1, places=12)
        _, snrq = filters.quantization_snr(10, 3.3, 1, 100, 10000)
        self.assertAlmostEqual(full["quantization_power"] / (0.5 * 10 ** (-snrq / 10)), 1, places=12)

    def test_total_snr_combines_linear_noise_powers(self):
        summary = self.summary(self.rows[1])
        components = [summary[name] for name in ("snr_sensor", "snr_alias", "snr_quantization")]
        expected = -10 * math.log10(sum(10 ** (-value / 10) for value in components))
        self.assertAlmostEqual(summary["snr_total"], expected)
        self.assertLess(summary["snr_total"], min(components))

    def test_fixed_filter_accepts_new_signal_and_noise_levels(self):
        baseline = evaluate_filter(2, 1316.9, 60, 10000, 10, 3.3, 0.7,
                                   first_order_noise(0.0025, 30000), max_replicas=5)
        higher_gain = evaluate_filter(2, 1316.9, 60, 10000, 10, 3.3, 1.4,
                                      first_order_noise(0.005, 30000), max_replicas=5)
        self.assertAlmostEqual(baseline["snr_total"], 71.252, places=3)
        self.assertEqual(higher_gain["distortion"], baseline["distortion"])
        for key in ("signal_power", "direct_power", "alias_power"):
            self.assertAlmostEqual(higher_gain[key] / baseline[key], 4)
        self.assertAlmostEqual(higher_gain["quantization_power"] / baseline["quantization_power"], 1)
        self.assertGreater(higher_gain["snr_total"], baseline["snr_total"])

    def test_no_direct_or_aliased_noise_leaves_only_quantization(self):
        spectrum = parse_noise_mask("0:0,50000:0,51000:1e-5,52000:0")
        row = {"order": 1, "fc": 1000, "aliasing": 0,
               "distortion": filters.passband_distortion(1, 1000, 100)}
        summary = filters.measurement_summary(row, 100, 10000, 10, 3.3, 1, spectrum)
        self.assertEqual(summary["direct_power"], 0)
        self.assertEqual(summary["alias_power"], 0)
        self.assertEqual(summary["total_power"], summary["quantization_power"])
        self.assertEqual(summary["snr_sensor"], math.inf)
        self.assertEqual(summary["snr_alias"], math.inf)
        _, snrq = filters.quantization_snr(10, 3.3, 1, 100, 10000)
        self.assertAlmostEqual(summary["snr_total"], snrq)

    def test_cli_has_second_compact_table(self):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(filters.main([
                "--FB=100", "--FS=10000", "--BITS=10", "--VREF=3.3", "--SIGNAL_AMPLITUDE=1",
                "--NOISE_RMS=0.005", "--NOISE_FC=30000",
            ]), 0)
        text = output.getvalue()
        self.assertIn("Final SNR", text)
        self.assertIn("SNRn", text)
        self.assertIn("SNRtot", text)
        self.assertNotIn("Pali_max", text)
        self.assertNotIn("Padd_out", text)
        self.assertNotIn("Vadd_in", text)
        self.assertIn("68.510", text)


if __name__ == "__main__":
    unittest.main()
