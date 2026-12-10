#!/usr/bin/env python3
"""
Reusable CLI entry point to aggregate results and generate figures for any experiment group.

Usage examples:
  python analysis/run_plots.py --exp exp1_baseline
  python analysis/run_plots.py --exp exp2_main --plots cdf,bars,rto
  python analysis/run_plots.py --exp exp2_main --variants DropTail,PIE,SFA-PIE,FQ-PIE
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

# Allow running from repository root or analysis/ directory
SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from metrics import REPO_ROOT, build_summary_table, export_summary_tables, load_experiment
from plot_lib import (
    plot_drop_and_rto,
    plot_fct_bars,
    plot_fct_cdf,
    plot_parameter_sweep,
    plot_queue_delay,
    plot_utilization_fairness,
)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate summary tables and plots for an experiment group.")
    parser.add_argument("--exp", required=True, help="Experiment group name under data/<exp>")
    parser.add_argument(
        "--plots",
        default="all",
        help="Comma-separated plot keys: all, cdf, bars, rto, queue, util, sweep",
    )
    parser.add_argument(
        "--variants",
        default="",
        help="Optional comma-separated subset of variant IDs to include",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=None,
        help="Override output directory (default: figures/<exp>)",
    )
    parser.add_argument("--data-dir", type=Path, help="Root containing experiment data")
    args = parser.parse_args()

    vfilter = [x.strip() for x in args.variants.split(",") if x.strip()] or None
    dataset = load_experiment(args.exp, data_root=args.data_dir, variant_filter=vfilter)
    table = build_summary_table(dataset)

    out_dir = args.out_dir or (REPO_ROOT / "figures" / args.exp)
    export_summary_tables(table, out_dir)

    print(f"\n=== Summary Table: {args.exp} ({dataset.title}) ===")
    print((out_dir / "summary_table.md").read_text(encoding="utf-8"))

    requested = {p.strip().lower() for p in args.plots.split(",") if p.strip()}
    do_all = "all" in requested

    generated: list[Path] = []
    if do_all or "cdf" in requested:
        generated.extend(plot_fct_cdf(dataset, out_dir))
    if do_all or "bars" in requested:
        generated.extend(plot_fct_bars(dataset, table, out_dir))
    if do_all or "rto" in requested:
        generated.extend(plot_drop_and_rto(dataset, table, out_dir))
    if do_all or "queue" in requested:
        generated.extend(plot_queue_delay(dataset, table, out_dir))
    if do_all or "util" in requested:
        generated.extend(plot_utilization_fairness(dataset, table, out_dir))
    if (do_all and dataset.plot_kind == "sweep") or "sweep" in requested:
        generated.extend(plot_parameter_sweep(dataset, table, out_dir))

    print(f"Generated {len(generated)} figure files + summary tables in: {out_dir}")
    for p in generated:
        if p.suffix == ".png":
            print(f"  - {p}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
