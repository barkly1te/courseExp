"""
Reusable data loader and metric aggregator for grouped AQM experiments.

Reads `data/<exp_name>/experiment.json` and all `<variant>/run_*/` CSV outputs,
producing:
  - Per-variant pooled short-flow DataFrames (for smooth CDF & tail analysis)
  - Per-variant run-level summary DataFrames (for mean +/- std bar charts)
  - Representative queue time-series traces (for queue delay plots)
  - Exportable CSV & Markdown summary tables
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import numpy as np
import pandas as pd


REPO_ROOT = Path(__file__).resolve().parent.parent


@dataclass
class VariantData:
    variant_id: str
    label: str
    color: str
    linestyle: str = "-"
    marker: str = "o"
    highlight: bool = False
    sweep_value: float | None = None
    meta: dict[str, Any] = field(default_factory=dict)
    summaries: pd.DataFrame = field(default_factory=pd.DataFrame)
    short_flows: pd.DataFrame = field(default_factory=pd.DataFrame)
    elephant_flows: pd.DataFrame = field(default_factory=pd.DataFrame)
    queue_trace: pd.DataFrame = field(default_factory=pd.DataFrame)


@dataclass
class ExperimentDataset:
    exp_name: str
    title: str
    description: str
    plot_kind: str
    sweep_xlabel: str
    common_args: dict[str, Any]
    data_dir: Path
    variants: list[VariantData]


def load_experiment(
    exp_name: str,
    data_root: Path | None = None,
    variant_filter: list[str] | None = None,
) -> ExperimentDataset:
    """Load an experiment group from `data/<exp_name>`."""
    base = (data_root or (REPO_ROOT / "data")) / exp_name
    manifest_path = base / "experiment.json"
    if not manifest_path.exists():
        raise FileNotFoundError(f"Experiment manifest not found: {manifest_path}")

    with manifest_path.open("r", encoding="utf-8") as f:
        manifest = json.load(f)

    allowed = set(variant_filter) if variant_filter else None
    loaded_variants: list[VariantData] = []

    for vcfg in manifest["variants"]:
        vid = vcfg["id"]
        if allowed is not None and vid not in allowed:
            continue

        vdir = base / vid
        if not vdir.exists():
            continue

        run_dirs = sorted(
            [p for p in vdir.glob("run_*") if p.is_dir() and (p / "summary.csv").exists()],
            key=lambda p: int(p.name.split("_")[1]),
        )
        if not run_dirs:
            continue

        sum_frames = []
        sf_frames = []
        ef_frames = []
        q_trace = pd.DataFrame()

        for idx, rdir in enumerate(run_dirs):
            run_id = int(rdir.name.split("_")[1])
            s_df = pd.read_csv(rdir / "summary.csv")
            s_df["run_id"] = run_id
            sum_frames.append(s_df)

            sf_path = rdir / "short_flows.csv"
            if sf_path.exists():
                sf_df = pd.read_csv(sf_path)
                sf_df["run_id"] = run_id
                sf_frames.append(sf_df)

            ef_path = rdir / "elephant_flows.csv"
            if ef_path.exists():
                ef_df = pd.read_csv(ef_path)
                ef_df["run_id"] = run_id
                ef_frames.append(ef_df)

            # Use run_1 as representative time-series trace
            if idx == 0 and (rdir / "queue_trace.csv").exists():
                q_trace = pd.read_csv(rdir / "queue_trace.csv")

        loaded_variants.append(
            VariantData(
                variant_id=vid,
                label=vcfg.get("label", vid),
                color=vcfg.get("color", "#1f77b4"),
                linestyle=vcfg.get("linestyle", "-"),
                marker=vcfg.get("marker", "o"),
                highlight=bool(vcfg.get("highlight", False)),
                sweep_value=vcfg.get("sweep_value"),
                meta=vcfg,
                summaries=pd.concat(sum_frames, ignore_index=True),
                short_flows=pd.concat(sf_frames, ignore_index=True) if sf_frames else pd.DataFrame(),
                elephant_flows=pd.concat(ef_frames, ignore_index=True) if ef_frames else pd.DataFrame(),
                queue_trace=q_trace,
            )
        )

    if not loaded_variants:
        raise RuntimeError(f"No completed run data found under {base}")

    return ExperimentDataset(
        exp_name=exp_name,
        title=manifest.get("title", exp_name),
        description=manifest.get("description", ""),
        plot_kind=manifest.get("plot_kind", "comparison"),
        sweep_xlabel=manifest.get("sweep_xlabel", "Parameter"),
        common_args=manifest.get("common_args", {}),
        data_dir=base,
        variants=loaded_variants,
    )


def build_summary_table(dataset: ExperimentDataset) -> pd.DataFrame:
    """Aggregate per-run and pooled metrics into one clean comparison table."""
    rows = []
    for v in dataset.variants:
        s = v.summaries
        sf = v.short_flows
        completed_sf = sf[sf["completed"] == 1] if not sf.empty else pd.DataFrame()
        fcts = completed_sf["fct_ms"].to_numpy(dtype=float) if not completed_sf.empty else np.array([])

        row = {
            "variant_id": v.variant_id,
            "label": v.label,
            "runs": len(s),
            "sweep_value": v.sweep_value,
            # Pooled short-flow FCT percentiles (more stable tail estimates across all runs)
            "short_flows_pooled": int(len(sf)),
            "short_completed_pct": float(100.0 * len(completed_sf) / len(sf)) if len(sf) > 0 else 0.0,
            "fct_mean_ms": float(np.mean(fcts)) if len(fcts) > 0 else 0.0,
            "fct_p50_ms": float(np.percentile(fcts, 50)) if len(fcts) > 0 else 0.0,
            "fct_p95_ms": float(np.percentile(fcts, 95)) if len(fcts) > 0 else 0.0,
            "fct_p99_ms": float(np.percentile(fcts, 99)) if len(fcts) > 0 else 0.0,
            # Run-level std for error bars
            "fct_mean_std": float(s["short_fct_mean_ms"].std(ddof=0)),
            "fct_p50_std": float(s["short_fct_p50_ms"].std(ddof=0)),
            "fct_p95_std": float(s["short_fct_p95_ms"].std(ddof=0)),
            "fct_p99_std": float(s["short_fct_p99_ms"].std(ddof=0)),
            # Drop & RTO metrics (mean across runs)
            "short_drop_pct": float(s["short_drop_rate_pct"].mean()),
            "short_drop_std": float(s["short_drop_rate_pct"].std(ddof=0)),
            "elephant_drop_pct": float(s["elephant_drop_rate_pct"].mean()),
            "elephant_drop_std": float(s["elephant_drop_rate_pct"].std(ddof=0)),
            "short_rto_per_run": float(s["short_rto_total"].mean()),
            "short_rto_std": float(s["short_rto_total"].std(ddof=0)),
            "short_flows_rto_pct": float(s["short_flows_with_rto_pct"].mean()),
            "elephant_rto_per_run": float(s["elephant_rto_total"].mean()),
            # Queue & efficiency metrics
            "queue_delay_mean_ms": float(s["queue_delay_mean_ms"].mean()),
            "queue_delay_p95_ms": float(s["queue_delay_p95_ms"].mean()),
            "queue_delay_p99_ms": float(s["queue_delay_p99_ms"].mean()),
            "link_util_pct": float(s["link_util_pct"].mean()),
            "link_util_std": float(s["link_util_pct"].std(ddof=0)),
            "elephant_total_mbps": float(s["elephant_total_mbps"].mean()),
            "jain_fairness": float(s["jain_fairness"].mean()),
            "jain_fairness_std": float(s["jain_fairness"].std(ddof=0)),
        }
        rows.append(row)

    return pd.DataFrame(rows)


def export_summary_tables(table: pd.DataFrame, out_dir: Path) -> None:
    """Save aggregated summary as both CSV and clean Markdown table."""
    out_dir.mkdir(parents=True, exist_ok=True)
    table.to_csv(out_dir / "summary_table.csv", index=False)

    md_cols = [
        ("label", "Algorithm"),
        ("runs", "Runs"),
        ("fct_mean_ms", "FCT Mean (ms)"),
        ("fct_p50_ms", "FCT P50 (ms)"),
        ("fct_p95_ms", "FCT P95 (ms)"),
        ("fct_p99_ms", "FCT P99 (ms)"),
        ("short_drop_pct", "Short Drop (%)"),
        ("elephant_drop_pct", "Eleph. Drop (%)"),
        ("short_rto_per_run", "Short RTOs/Run"),
        ("queue_delay_mean_ms", "QDelay Mean (ms)"),
        ("link_util_pct", "Link Util (%)"),
        ("jain_fairness", "Jain Fairness"),
    ]

    headers = [h for _, h in md_cols]
    lines = [
        "| " + " | ".join(headers) + " |",
        "| " + " | ".join(["---"] + ["---:"] * (len(headers) - 1)) + " |",
    ]
    for _, r in table.iterrows():
        cells = []
        for col, _ in md_cols:
            val = r[col]
            if col == "label":
                cells.append(str(val))
            elif col == "runs":
                cells.append(f"{int(val)}")
            elif col == "jain_fairness":
                cells.append(f"{val:.3f}")
            elif col in ("short_drop_pct", "elephant_drop_pct"):
                cells.append(f"{val:.2f}")
            else:
                cells.append(f"{val:.1f}")
        lines.append("| " + " | ".join(cells) + " |")

    (out_dir / "summary_table.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
