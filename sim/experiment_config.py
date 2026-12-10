"""Validate the shared experiment matrix before launching simulations."""

from __future__ import annotations

import json
import math
import re
from pathlib import Path
from typing import TypedDict


REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG = REPO_ROOT / "sim" / "experiments.json"
BENCH_SRC = REPO_ROOT / "sim" / "dumbbell-aqm-bench.cc"
DEFAULT_NS3_DIR = Path.home() / "ns-3.49"

CliValue = str | int | float
CliArgs = dict[str, CliValue]


class VariantOptions(TypedDict, total=False):
    args: CliArgs
    sweep_value: int | float


class Variant(VariantOptions):
    id: str


class ExperimentOptions(TypedDict, total=False):
    common_args: CliArgs


class Experiment(ExperimentOptions):
    variants: list[Variant]


def merged_args(experiment: Experiment, variant: Variant) -> CliArgs:
    return experiment.get("common_args", {}) | variant.get("args", {})


def supported_queues() -> set[str]:
    """Read queue names from the benchmark's queue selection branches."""
    return set(re.findall(r'\bif\s*\(queueDisc\s*==\s*"([^"]+)"\)', BENCH_SRC.read_text()))


def validate_args(args: object, where: str, options: set[str]) -> None:
    if not isinstance(args, dict):
        raise ValueError(f"{where}: expected an object")
    for key, value in args.items():
        if key not in options:
            raise ValueError(f"{where}: unknown or runner-managed argument {key!r}")
        if type(value) not in (str, int, float) or (isinstance(value, float) and not math.isfinite(value)):
            raise ValueError(f"{where}.{key}: expected a string or finite number")


def load_config(path: Path = DEFAULT_CONFIG) -> dict[str, Experiment]:
    options = set(re.findall(r'\bcmd\.AddValue\(\s*"([^"]+)"', BENCH_SRC.read_text()))
    options -= {"outDir", "rngRun"}
    queues = supported_queues() | {"SFA-PIE"}  # Planned in the matrix before implementation.
    config = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(config, dict) or not config:
        raise ValueError("Expected a nonempty experiment object")

    for name, experiment in config.items():
        if not re.fullmatch(r"[\w-]+", name) or not isinstance(experiment, dict):
            raise ValueError(f"Invalid experiment: {name!r}")
        validate_args(experiment.get("common_args", {}), f"{name}.common_args", options)
        variants = experiment.get("variants")
        if not isinstance(variants, list) or not variants:
            raise ValueError(f"{name}: expected a nonempty variants list")

        ids = set()
        for variant in variants:
            vid = variant.get("id") if isinstance(variant, dict) else None
            if not isinstance(vid, str) or not re.fullmatch(r"[\w-]+", vid) or vid in ids:
                raise ValueError(f"{name}: invalid or duplicate variant id {vid!r}")
            ids.add(vid)
            where = f"{name}/{vid}"
            validate_args(variant.get("args", {}), f"{where}.args", options)
            args = merged_args(experiment, variant)
            if args.get("queueDisc", "PIE") not in queues:
                raise ValueError(f"{where}: unknown queueDisc {args['queueDisc']!r}")
            if experiment.get("plot_kind") == "sweep":
                value = variant.get("sweep_value")
                if type(value) not in (int, float) or not math.isfinite(value):
                    raise ValueError(f"{where}: expected a numeric sweep_value")
                parameter = experiment.get("sweep_parameter")
                if parameter is not None and (not isinstance(parameter, str) or args.get(parameter) != value):
                    raise ValueError(f"{where}: sweep_value differs from {parameter!r}")
    return config


if __name__ == "__main__":
    try:
        config = load_config()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    supported = supported_queues()
    for name, experiment in config.items():
        pending = [
            variant["id"] for variant in experiment["variants"]
            if merged_args(experiment, variant).get("queueDisc", "PIE") not in supported
        ]
        print(f"{name}: {len(experiment['variants']) - len(pending)}/{len(experiment['variants'])} with implemented queues"
              + (f"; pending: {', '.join(pending)}" if pending else ""))
