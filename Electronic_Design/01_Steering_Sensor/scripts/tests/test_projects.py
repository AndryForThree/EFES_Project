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

import filter_analysis as analysis
from common import filter_engine as engine
import filter_optimizer as optimizer
from common.noise import first_order_noise, parse_noise_mask
import project_io


class ProjectTests(unittest.TestCase):
    design_args = [
        "--PROJECT=steering", "--QUIET", "--FB=60", "--FS=10000", "--BITS=10", "--VREF=3.3",
        "--SIGNAL_AMPLITUDE=1", "--NOISE_RMS=0.005", "--NOISE_FC=30000", "--MAX_REPLICAS=3",
    ]

    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(optimizer, "OUTPUT_DIR", Path(directory)):
                with contextlib.redirect_stdout(io.StringIO()):
                    optimizer.main(cls.design_args)
                cls.template = (Path(directory) / "steering" / "filter.json").read_text()

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        for module, attribute in ((optimizer, "OUTPUT_DIR"), (analysis, "OUTPUT_DIR"),
                                  (project_io, "OUTPUT_ROOT")):
            patcher = patch.object(module, attribute, self.root)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.directory = self.root / "steering"
        self.directory.mkdir()
        self.path = self.directory / "filter.json"
        self.path.write_text(self.template)

    def test_full_precision_filter_adc_noise_and_results_are_saved(self):
        document = json.loads(self.template)
        self.assertEqual(document["schema_version"], 1)
        self.assertEqual(document["filter"]["order"], 2)
        expected = engine.optimize_cutoff(2, 60, 10000, max_replicas=3,
                                          noise_spectrum=first_order_noise(0.005, 30000), signal_power=0.5)
        self.assertEqual(document["filter"]["cutoff_hz"], expected["fc"])
        self.assertNotEqual(expected["fc"], float(f"{expected['fc']:.5g}"))
        self.assertEqual(document["acquisition"]["adc_bits"], 10)
        self.assertEqual(document["design"]["target_margin_db"], 20)
        self.assertIn("snr_total_db", document["results"])

    def test_project_analysis_uses_saved_parameters_and_saves_graph(self):
        with patch("builtins.input", side_effect=AssertionError("unexpected prompt")):
            with patch.object(analysis, "bandwidth_sweep", wraps=engine.bandwidth_sweep) as sweep:
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(analysis.main(["--PROJECT=steering", "--BAND_MIN=1", "--POINTS=8", "--NO_SHOW"]), 0)
        args = sweep.call_args.args
        self.assertEqual(args[0], 2)
        self.assertEqual(args[1], json.loads(self.template)["filter"]["cutoff_hz"])
        self.assertEqual(args[2][-1], 60)
        self.assertEqual(args[-1], 3)  # Saved replica count must beat the CLI default.
        self.assertEqual((self.directory / "bandwidth_analysis.png").read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(self.path.read_text(), self.template)

    def test_full_band_graph_uses_saved_filter_and_nyquist_range(self):
        with patch.object(analysis, "bandwidth_sweep", wraps=engine.bandwidth_sweep) as sweep:
            with contextlib.redirect_stdout(io.StringIO()):
                analysis.main(["--PROJECT=steering", "--BAND_MIN=2", "--POINTS=8", "--NO_SHOW"])
        self.assertEqual(sweep.call_count, 2)
        wide, selected = sweep.call_args_list
        self.assertEqual(wide.args[2][0], 1)
        self.assertEqual(wide.args[2][-1], np.nextafter(5000, 0))
        self.assertEqual(wide.args[:2], selected.args[:2])
        self.assertEqual(wide.kwargs, selected.kwargs)
        image = self.directory / "bandwidth_analysis_full_band.png"
        self.assertEqual(image.read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(self.path.read_text(), self.template)

    def test_loaded_spectrum_preserves_engine_results(self):
        saved = project_io.load_project("steering")
        data = engine.bandwidth_sweep(saved["order"], saved["fc"], [1, 6, 60], saved["fs"], saved["bits"],
                                      saved["vref"], saved["signal_amplitude"],
                                      first_order_noise(saved["noise_rms"], saved["noise_fc"]), saved["max_replicas"])
        expected = json.loads(self.template)["results"]
        self.assertAlmostEqual(data["snra"][-1], expected["snr_alias_db"])
        self.assertAlmostEqual(data["snrq"][-1], expected["snr_quantization_db"])

    def test_only_missing_minimum_bandwidth_is_requested(self):
        with patch("builtins.input", side_effect=["1"]) as prompt:
            with contextlib.redirect_stdout(io.StringIO()):
                analysis.main(["--PROJECT=steering", "--POINTS=4", "--NO_SHOW"])
        self.assertEqual(prompt.call_count, 1)
        self.assertIn("--BAND_MIN", prompt.call_args.args[0])

    def test_plot_range_and_filename_remain_configurable(self):
        with patch.object(analysis, "bandwidth_sweep", wraps=engine.bandwidth_sweep) as sweep:
            with contextlib.redirect_stdout(io.StringIO()):
                analysis.main(["--PROJECT=steering", "--BAND_MIN=2", "--BAND_MAX=20", "--POINTS=4", "--OUTPUT=custom.png"])
        self.assertEqual(sweep.call_args.args[2][-1], 20)
        self.assertTrue((self.directory / "custom.png").is_file())

    def test_physical_overrides_cannot_mix_with_a_project(self):
        for option in ("--ORDER=1", "--FC=1000", "--BITS=12", "--NOISE_RMS=0.1", "--MAX_REPLICAS=1"):
            with self.subTest(option=option):
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    with self.assertRaises(SystemExit) as error:
                        analysis.main(["--PROJECT=steering", "--BAND_MIN=1", "--NO_SHOW", option])
                self.assertEqual(error.exception.code, 2)

    def test_mask_roundtrip_preserves_density_units_and_shape(self):
        args = [arg for arg in self.design_args if not arg.startswith(("--NOISE_RMS=", "--NOISE_FC="))]
        mask = "0:2e-5,30000:2e-5,40000:0"
        with contextlib.redirect_stdout(io.StringIO()):
            optimizer.main(args + ["--NOISE_MASK=" + mask])
        saved = project_io.load_project("steering")
        self.assertIsNone(saved["noise_rms"])
        self.assertIsNone(saved["noise_fc"])
        frequencies = [0, 10000, 35000, 50000]
        np.testing.assert_array_equal(parse_noise_mask(saved["noise_mask"]).psd(frequencies),
                                       parse_noise_mask(mask).psd(frequencies))

    def test_infinite_snr_has_a_standard_json_representation(self):
        args = [arg for arg in self.design_args if not arg.startswith(("--NOISE_RMS=", "--NOISE_FC="))]
        with self.assertWarnsRegex(RuntimeWarning, "search boundary"):
            with contextlib.redirect_stdout(io.StringIO()):
                optimizer.main(args + ["--NOISE_MASK=0:1e-5,500:1e-5,1000:0"])
        document = json.loads(self.path.read_text(), parse_constant=lambda value: self.fail(value))
        self.assertEqual(document["results"]["aliasing_power_v2"], 0)
        self.assertIsNone(document["results"]["snr_alias_db"])
        self.assertEqual(project_io.load_project("steering")["order"], 1)

    def test_invalid_names_missing_files_and_bad_json_are_rejected(self):
        for name in ("", "..", "../outside", "/tmp/outside", "two words", "x" * 65):
            with self.subTest(name=name), self.assertRaises(ValueError):
                project_io.project_directory(name)
        with self.assertRaisesRegex(ValueError, "run filter_optimizer"):
            project_io.load_project("missing")
        for text in ("not json", "[]", '{"schema_version": 2}', '{"schema_version": NaN}'):
            self.path.write_text(text)
            with self.subTest(text=text), self.assertRaises(ValueError):
                project_io.load_project("steering")

    def test_invalid_saved_physical_parameters_are_rejected(self):
        for section, field, value in (("filter", "order", 0), ("filter", "cutoff_hz", "1000"),
                                      ("filter", "family", "cheby1"), ("acquisition", "adc_bits", True),
                                      ("acquisition", "sampling_frequency_hz", 100),
                                      ("design", "target_margin_db", "invalid"), ("noise", "rms_v", 0)):
            with self.subTest(section=section, field=field):
                document = json.loads(self.template)
                document[section][field] = value
                self.path.write_text(json.dumps(document))
                with self.assertRaises(ValueError):
                    project_io.load_project("steering")

    def test_negative_target_controls_search_and_roundtrips_to_analysis(self):
        with contextlib.redirect_stdout(io.StringIO()):
            optimizer.main(self.design_args + ["--TARGET_MARGIN=-40"])
        document = json.loads(self.path.read_text())
        self.assertEqual(document["design"]["target_margin_db"], -40)
        self.assertEqual(document["filter"]["order"], 1)
        self.assertGreaterEqual(document["results"]["margin_db"], -40)
        self.assertLess(document["results"]["margin_db"], 20)
        with patch.object(analysis, "bandwidth_sweep", wraps=engine.bandwidth_sweep) as sweep:
            with patch.object(analysis, "plot_sweep", wraps=analysis.plot_sweep) as plot:
                with contextlib.redirect_stdout(io.StringIO()):
                    analysis.main(["--PROJECT=steering", "--BAND_MIN=1", "--POINTS=4", "--NO_SHOW"])
        self.assertEqual(sweep.call_args.kwargs["target_margin"], -40)
        data = plot.call_args.args[0]
        np.testing.assert_allclose(data["target"], data["snrq"] - 40)

    def test_nonfinite_targets_are_rejected(self):
        for target in ("nan", "inf", "-inf"):
            with self.subTest(target=target):
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    with self.assertRaises(SystemExit) as error:
                        optimizer.main(self.design_args + ["--TARGET_MARGIN=" + target])
                self.assertEqual(error.exception.code, 2)

    def test_failed_atomic_replace_preserves_previous_snapshot(self):
        with patch.object(Path, "replace", side_effect=OSError("simulated write failure")):
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as error:
                    optimizer.main(self.design_args)
        self.assertEqual(error.exception.code, 2)
        self.assertEqual(self.path.read_text(), self.template)
        self.assertEqual(list(self.directory.glob(".filter-*.tmp")), [])


if __name__ == "__main__":
    unittest.main()
