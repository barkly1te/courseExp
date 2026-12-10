"""Verify run coverage and print baseline findings from raw CSVs."""

from __future__ import annotations

import argparse
import csv
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "sim"), str(ROOT / "analysis")]

from experiment_config import DEFAULT_CONFIG, Experiment, load_config, merged_args
from metrics import build_summary_table, load_experiment

RUN_FILES = ("summary.csv", "short_flows.csv", "elephant_flows.csv", "queue_trace.csv")
FORMAL_MIN_SEEDS = 5


def check_runs(base: Path, experiment: Experiment, formal: bool) -> None:
    manifest = json.loads((base / "experiment.json").read_text(encoding="utf-8"))
    runs = manifest["runs"]
    minimum = FORMAL_MIN_SEEDS if formal else 1
    if type(runs) is not int or runs < minimum:
        raise ValueError(f"{base.name}: expected at least {minimum} seeds, found {runs}")

    actual = {variant["id"]: variant for variant in manifest["variants"]}
    expected = {variant["id"]: variant for variant in experiment["variants"]}
    if actual.keys() != expected.keys():
        raise ValueError(f"{base.name}: manifest variant IDs differ from config")
    for vid, variant in expected.items():
        args = merged_args(experiment, variant)
        if merged_args(manifest, actual[vid]) != args:
            raise ValueError(f"{base.name}/{vid}: manifest arguments differ from config")
        variant_dir = base / vid
        run_dirs = {variant_dir / f"run_{seed}" for seed in range(1, runs + 1)}
        extra = sorted(set(variant_dir.glob("run_*")) - run_dirs)
        if extra:
            raise ValueError(f"{extra[0]}: unexpected run directory")
        for seed in range(1, runs + 1):
            run_dir = variant_dir / f"run_{seed}"
            for filename in RUN_FILES:
                path = run_dir / filename
                if not path.is_file() or not path.stat().st_size:
                    raise ValueError(f"{path}: missing or empty")
            with (run_dir / "summary.csv").open(newline="", encoding="utf-8") as handle:
                rows = list(csv.DictReader(handle))
            if (len(rows) != 1 or rows[0].get("rng_run") != str(seed)
                    or rows[0].get("queue_disc") != args.get("queueDisc", "PIE")):
                raise ValueError(f"{run_dir}: summary must identify the configured queue and seed")
    print(f"{base.name}: {len(expected)} variants × {runs} seeds; all four CSVs present per run")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=ROOT / "data")
    parser.add_argument("--config", type=Path, default=DEFAULT_CONFIG)
    parser.add_argument("--exp", default="exp1_baseline")
    parser.add_argument("--formal", action="store_true", help="Require five or more seeds per variant")
    args = parser.parse_args()
    try:
        check_runs(args.data_dir / args.exp, load_config(args.config)[args.exp], args.formal)
        dataset = load_experiment(args.exp, data_root=args.data_dir)
        table = build_summary_table(dataset).set_index("variant_id")
    except (OSError, ValueError, KeyError, RuntimeError) as error:
        raise SystemExit(str(error)) from error

    columns = ["fct_p99_ms", "short_rto_per_run", "queue_delay_mean_ms", "link_util_pct"]
    print(table[columns].round(2).to_string())
    if args.exp == "exp1_baseline":
        fq = ["FQ-PIE", "FQ-CoDel"]
        result = {
            "DropTail mean queue delay > PIE": table.loc["DropTail", "queue_delay_mean_ms"]
            > table.loc["PIE", "queue_delay_mean_ms"],
            "PIE P99 FCT > both FQ baselines": table.loc["PIE", "fct_p99_ms"]
            > table.loc[fq, "fct_p99_ms"].max(),
            "PIE short RTOs/run > both FQ baselines": table.loc["PIE", "short_rto_per_run"]
            > table.loc[fq, "short_rto_per_run"].max(),
        }
        for claim, observed in result.items():
            print(f"{'observed' if observed else 'not observed'}: {claim}")


if __name__ == "__main__":
    main()
