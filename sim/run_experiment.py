#!/usr/bin/env python3
"""
Grouped NS-3 experiment runner.

Usage examples:
  python sim/run_experiment.py --exp exp1_baseline --runs 1 --jobs 4
  python sim/run_experiment.py --exp exp1_baseline --runs 3 --jobs 6
  python sim/run_experiment.py --exp exp1_baseline --only PIE,FQ-PIE --runs 1
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import shutil
import subprocess
import sys
import time
from pathlib import Path


if __package__:
    from . import experiment_config
    from .sync_ns3_mod import sync_ns3_mod
else:
    import experiment_config
    from sync_ns3_mod import sync_ns3_mod


def sync_and_build(ns3_dir: Path) -> Path:
    """Copy benchmark script into ns-3/scratch and compile once."""
    sync_ns3_mod(ns3_dir)
    scratch_dst = ns3_dir / "scratch" / "dumbbell-aqm-bench.cc"
    shutil.copy2(experiment_config.BENCH_SRC, scratch_dst)
    print(f"[build] Synced {experiment_config.BENCH_SRC.name} -> {scratch_dst}")

    cmd = [str(ns3_dir / "ns3"), "build", "scratch/dumbbell-aqm-bench.cc"]
    proc = subprocess.run(cmd, cwd=ns3_dir, capture_output=True, text=True)
    if proc.returncode != 0:
        print(proc.stdout)
        print(proc.stderr, file=sys.stderr)
        raise RuntimeError("NS-3 build failed!")

    # Locate built binary for fast direct parallel invocation (avoids repeated cmake checks)
    candidates = sorted((ns3_dir / "build" / "scratch").glob("ns3.*-dumbbell-aqm-bench*"))
    if not candidates:
        raise FileNotFoundError(f"Could not locate compiled binary under {ns3_dir / 'build' / 'scratch'}")
    binary = candidates[0]
    print(f"[build] Ready: {binary}")
    return binary


def format_cli_args(args_dict: experiment_config.CliArgs) -> list[str]:
    cli = []
    for k, v in args_dict.items():
        cli.append(f"--{k}={v}")
    return cli


def run_single_task(
    binary: Path,
    variant_id: str,
    run_idx: int,
    cli_args: experiment_config.CliArgs,
    out_dir: Path,
    skip_existing: bool,
) -> tuple[str, int, bool, float, str]:
    summary_file = out_dir / "summary.csv"
    if skip_existing and summary_file.exists():
        return (variant_id, run_idx, True, 0.0, "skipped (already exists)")

    out_dir.mkdir(parents=True, exist_ok=True)
    full_args = dict(cli_args)
    full_args["rngRun"] = run_idx
    full_args["outDir"] = str(out_dir)

    cmd = [str(binary)] + format_cli_args(full_args)
    t0 = time.perf_counter()
    proc = subprocess.run(cmd, capture_output=True, text=True)
    dt = time.perf_counter() - t0
    if proc.returncode != 0:
        msg = (proc.stdout + "\n" + proc.stderr).strip()
        return (variant_id, run_idx, False, dt, msg)
    return (variant_id, run_idx, True, dt, proc.stdout.strip())


def main() -> int:
    parser = argparse.ArgumentParser(description="Run a grouped NS-3 experiment.")
    parser.add_argument("--exp", required=True, help="Experiment group name in sim/experiments.json")
    parser.add_argument("--runs", type=int, default=3, help="Number of random seeds (1..runs)")
    parser.add_argument("--jobs", type=int, default=4, help="Parallel worker processes")
    parser.add_argument("--only", default="", help="Comma-separated subset of variant IDs to run")
    parser.add_argument("--skip-existing", action="store_true", help="Skip runs with existing summary.csv")
    parser.add_argument("--no-build", action="store_true", help="Skip syncing & building benchmark binary")
    parser.add_argument("--ns3-dir", type=Path, default=experiment_config.DEFAULT_NS3_DIR, help="Path to NS-3 root directory")
    parser.add_argument("--config", type=Path, default=experiment_config.DEFAULT_CONFIG, help="Path to experiments.json")
    parser.add_argument("--data-dir", type=Path, default=experiment_config.REPO_ROOT / "data", help="Root for raw results")
    args = parser.parse_args()
    if args.runs < 1 or args.jobs < 1:
        parser.error("--runs and --jobs must be positive")

    try:
        all_exps = experiment_config.load_config(args.config)
    except (OSError, ValueError) as error:
        parser.error(str(error))

    if args.exp not in all_exps:
        print(f"Error: experiment '{args.exp}' not found. Available: {', '.join(all_exps.keys())}", file=sys.stderr)
        return 1

    exp_cfg = all_exps[args.exp]
    only_set = {x.strip() for x in args.only.split(",") if x.strip()}
    variants = [v for v in exp_cfg["variants"] if not only_set or v["id"] in only_set]
    if not variants:
        print("Error: --only filter matched no variants.", file=sys.stderr)
        return 1

    supported = experiment_config.supported_queues()
    pending = [
        v["id"] for v in variants if experiment_config.merged_args(exp_cfg, v).get("queueDisc", "PIE") not in supported
    ]
    if pending:
        parser.error(f"QueueDisc implementation pending for: {', '.join(pending)}")

    if args.no_build:
        candidates = sorted((args.ns3_dir / "build" / "scratch").glob("ns3.*-dumbbell-aqm-bench*"))
        if not candidates:
            print("Error: binary not found; remove --no-build.", file=sys.stderr)
            return 1
        binary = candidates[0]
    else:
        binary = sync_and_build(args.ns3_dir)

    exp_data_dir = args.data_dir.resolve() / args.exp
    exp_data_dir.mkdir(parents=True, exist_ok=True)

    # Save experiment metadata manifest for reusable plotting scripts
    manifest = dict(exp_cfg)
    manifest["exp_name"] = args.exp
    manifest["runs"] = args.runs
    manifest["generated_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
    with (exp_data_dir / "experiment.json").open("w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)

    tasks = []
    for v in variants:
        variant_args = experiment_config.merged_args(exp_cfg, v)
        for r in range(1, args.runs + 1):
            run_dir = exp_data_dir / v["id"] / f"run_{r}"
            tasks.append((v["id"], r, variant_args, run_dir))

    print(f"[run] Experiment='{args.exp}' | variants={len(variants)} | runs={args.runs} | total_tasks={len(tasks)} | jobs={args.jobs}")
    t_start = time.perf_counter()
    failures = 0

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futs = [
            pool.submit(run_single_task, binary, vid, r, margs, rdir, args.skip_existing)
            for (vid, r, margs, rdir) in tasks
        ]
        for fut in concurrent.futures.as_completed(futs):
            vid, r, ok, dt, msg = fut.result()
            if ok:
                print(f"  [OK  {dt:5.1f}s] {msg}")
            else:
                failures += 1
                print(f"  [FAIL {dt:5.1f}s] {vid} run={r}:\n{msg}", file=sys.stderr)

    total_dt = time.perf_counter() - t_start
    print(f"[done] Finished {len(tasks) - failures}/{len(tasks)} runs in {total_dt:.1f}s -> {exp_data_dir}")
    return 0 if failures == 0 else 2


if __name__ == "__main__":
    raise SystemExit(main())
