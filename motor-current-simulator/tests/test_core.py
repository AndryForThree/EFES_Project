import math
import unittest

import numpy as np

from aliasing import fold, harmonics, summary, triangle


class FoldTests(unittest.TestCase):
    def test_fold_maps_into_first_nyquist_zone(self):
        self.assertEqual(fold(20000, 30000), 10000)
        self.assertEqual(fold(31000, 30000), 1000)
        self.assertEqual(fold(29000, 30000), 1000)

    def test_exact_multiple_folds_to_dc(self):
        self.assertEqual(fold(60000, 30000), 0.0)
        self.assertEqual(fold(30000, 30000), 0.0)

    def test_fold_tolerates_float_rounding(self):
        self.assertEqual(fold(3 * 20003.0, 20003.0), 0.0)


class HarmonicTests(unittest.TestCase):
    def test_symmetric_triangle_keeps_odd_harmonics_only(self):
        items = harmonics(20000, 0.5, 1.0, 6, 30000)
        self.assertEqual([item.order for item in items], [1, 3, 5])
        self.assertAlmostEqual(items[0].amplitude, 1.0)
        self.assertAlmostEqual(items[1].amplitude, 1.0 / 9)

    def test_dc_and_in_band_classification(self):
        coherent = harmonics(20000, 0.5, 1.0, 5, 30000)
        self.assertTrue(coherent[1].is_dc)
        self.assertFalse(coherent[0].in_band(10))
        drift = harmonics(20000, 0.5, 1.0, 5, 20003)
        self.assertTrue(drift[0].in_band(10))
        self.assertAlmostEqual(drift[0].alias, 3.0)

    def test_summary_counts_and_rms(self):
        items = harmonics(20000, 0.5, 1.0, 5, 20003)
        stats = summary(items, 20003, 20000, 10)
        self.assertEqual(stats["band_count"], 2)
        self.assertEqual(stats["dc_count"], 0)
        expected = math.sqrt(1.0 ** 2 / 2 + (1.0 / 9) ** 2 / 2)
        self.assertAlmostEqual(stats["band_rms"], expected)

    def test_duty_must_be_between_zero_and_one(self):
        for duty in (0, 1, -0.1, 1.2):
            with self.subTest(duty=duty), self.assertRaises(ValueError):
                harmonics(20000, duty, 1.0, 3, 30000)


class TriangleTests(unittest.TestCase):
    def test_bounds_and_zero_mean(self):
        time = np.linspace(0, 1 / 20000, 20001)
        wave = triangle(time, 20000, 0.3, 1.55)
        self.assertAlmostEqual(wave.min(), -1.55, places=3)
        self.assertAlmostEqual(wave.max(), 1.55, places=3)
        self.assertLess(abs(wave.mean()), 0.01)


if __name__ == "__main__":
    unittest.main()
