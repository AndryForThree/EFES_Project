import unittest

from aliasing import harmonics
import plots as plots_module
from plots import dc_figure, folded_figure, spectrum_figure, time_figure


class PlotTests(unittest.TestCase):
    def setUp(self):
        self.items = harmonics(20000, 0.5, 1.55, 12, 30000)

    def test_spectrum_and_folded_have_traces(self):
        self.assertGreater(len(spectrum_figure(self.items, 10).data), 0)
        self.assertGreater(len(folded_figure(self.items, 30000, 10).data), 0)

    def test_time_figure_has_wave_and_samples(self):
        self.assertEqual(len(time_figure(20000, 0.5, 1.55, 30000).data), 2)

    def test_dc_figure_requires_a_dc_harmonic(self):
        self.assertIsNotNone(dc_figure(self.items, 30000))
        self.assertIsNone(dc_figure(harmonics(20000, 0.5, 1.55, 12, 20003), 20003))


if __name__ == "__main__":
    unittest.main()


class FullSpectrumTests(unittest.TestCase):
    def test_replicas_and_harmonics_are_drawn(self):
        items = harmonics(20000, 0.5, 1.55, 12, 30000)
        figure = plots_module.full_spectrum_figure(items, 30000, 10)
        self.assertGreaterEqual(len(figure.data), 3)
        self.assertTrue(figure.layout.xaxis.range[1] >= 60000)

    def test_span_tracks_sampling_frequency(self):
        items = harmonics(20000, 0.5, 1.55, 12, 30000)
        narrow = plots_module.full_spectrum_figure(items, 20000, 10)
        wide = plots_module.full_spectrum_figure(items, 40000, 10)
        self.assertLess(narrow.layout.xaxis.range[1], wide.layout.xaxis.range[1])
