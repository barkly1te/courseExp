import json
import tempfile
import unittest
from pathlib import Path

from sim.experiment_config import DEFAULT_CONFIG, load_config


class ExperimentConfigTest(unittest.TestCase):
    def setUp(self):
        self.config = json.loads(DEFAULT_CONFIG.read_text(encoding="utf-8"))

    def assert_invalid(self, message):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "experiments.json"
            path.write_text(json.dumps(self.config), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, message):
                load_config(path)

    def test_unknown_cli_argument(self):
        self.config["exp1_baseline"]["common_args"]["bandwith"] = "20Mbps"
        self.assert_invalid("unknown or runner-managed argument 'bandwith'")

    def test_runner_controls_seed(self):
        self.config["exp1_baseline"]["common_args"]["rngRun"] = 2
        self.assert_invalid("unknown or runner-managed argument 'rngRun'")

    def test_invalid_arg_type(self):
        self.config["exp1_baseline"]["common_args"]["bandwidth"] = ["20Mbps"]
        self.assert_invalid("expected a string or finite number")

    def test_duplicate_variant(self):
        variants = self.config["exp1_baseline"]["variants"]
        variants.append(variants[0])
        self.assert_invalid("invalid or duplicate variant id")

    def test_sweep_label_must_match_simulation_parameter(self):
        self.config["exp3_ablation_k"]["variants"][0]["sweep_value"] = 50
        self.assert_invalid("sweep_value differs from 'kThreshold'")
