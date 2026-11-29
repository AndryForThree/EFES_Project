import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import matplotlib
matplotlib.use("Agg")
import numpy as np

import digital_filter as digital
import project_io


class DigitalFilterTests(unittest.TestCase):
    def test_first_order_delay_matches_analytic_result(self):
        data = digital.design_filter(1000, 10, 100, 3.01029995664, 10, 100)
        self.assertEqual(data["metrics"]["order"], 1)
        cutoff = data["metrics"]["cutoff_hz"]
        expected_ms = 1000 / (2 * 1000 * np.tan(np.pi * cutoff / 1000))
        self.assertAlmostEqual(data["delay_ms"][0], expected_ms, places=8)
        self.assertLess(data["metrics"]["step_overshoot_percent"], 1e-8)

    def test_narrow_band_design_and_delay_failure(self):
        data = digital.design_filter(10000, 6, 30, 0.1, 40, 50)
        metrics = data["metrics"]
        self.assertTrue(metrics["amplitude_targets_met"])
        self.assertFalse(metrics["delay_target_met"])
        self.assertEqual(metrics["order"], 5)
        self.assertGreater(metrics["delay_max_ms"], 50)
        settled = data["time"] >= metrics["step_settling_2_percent_ms"] / 1000
        self.assertTrue(np.all(np.abs(data["step"][settled] - 1) <= 0.02))
        relaxed = digital.design_filter(10000, 6, 30, 0.1, 40, 100)
        self.assertTrue(relaxed["metrics"]["delay_target_met"])
        np.testing.assert_array_equal(data["sos"], relaxed["sos"])

    def test_invalid_inputs(self):
        inputs = [10000, 6, 30, 0.1, 40, 50]
        for index, value in ((0, float("nan")), (1, 0), (2, 5000), (2, 5),
                             (3, 40), (4, -1), (5, float("inf"))):
            args = inputs.copy()
            args[index] = value
            with self.subTest(index=index, value=value), self.assertRaises(ValueError):
                digital.design_filter(*args)

    def test_cli_prompts_and_saves_coefficients_and_graph(self):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(project_io, "OUTPUT_ROOT", Path(directory)):
                with patch("builtins.input", side_effect=["10000", "6", "30", "0.1", "40", "50"]) as prompt:
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        self.assertEqual(digital.main(["--PROJECT=test", "--NO_SHOW"]), 0)
                self.assertEqual(prompt.call_count, 6)
            saved = Path(directory) / "test"
            document = json.loads((saved / "digital_filter.json").read_text())
            self.assertEqual(document["inputs"]["fs"], 10000)
            self.assertFalse(document["metrics"]["delay_target_met"])
            self.assertEqual(np.shape(document["sos"]), (3, 6))
            self.assertEqual((saved / "digital_filter.png").read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
            self.assertIn("FAIL", output.getvalue())


if __name__ == "__main__":
    unittest.main()
