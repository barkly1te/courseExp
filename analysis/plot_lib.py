"""
Reusable publication-style plotting library for AQM experiments.

All functions consume an `ExperimentDataset` + aggregated `summary_table`
and export both high-DPI PNG and vector PDF files into `out_dir`.
"""

from __future__ import annotations

import os
from pathlib import Path

# Avoid read-only ~/.config/matplotlib cache warnings in sandboxed environments
os.environ.setdefault("MPLCONFIGDIR", "/tmp/mplconfig")

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd

from metrics import ExperimentDataset


def apply_paper_style() -> None:
    """Configure crisp academic paper styling (English labels)."""
    plt.rcParams.update(
        {
            "font.family": "DejaVu Sans",
            "font.size": 10.5,
            "axes.titlesize": 12,
            "axes.titleweight": "bold",
            "axes.labelsize": 11,
            "xtick.labelsize": 9.5,
            "ytick.labelsize": 9.5,
            "legend.fontsize": 9.5,
            "figure.titlesize": 13,
            "axes.grid": True,
            "grid.alpha": 0.3,
            "grid.linestyle": "--",
            "axes.spines.top": False,
            "axes.spines.right": False,
            "savefig.bbox": "tight",
            "savefig.dpi": 300,
        }
    )


def _save_fig(fig: plt.Figure, out_dir: Path, stem: str) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    png_path = out_dir / f"{stem}.png"
    pdf_path = out_dir / f"{stem}.pdf"
    fig.savefig(png_path, dpi=300)
    fig.savefig(pdf_path)
    plt.close(fig)
    return [png_path, pdf_path]


# ---------------------------------------------------------------------------
# Figure 1: Short-Flow FCT CDF (Full + Tail Zoom)
# ---------------------------------------------------------------------------

def plot_fct_cdf(dataset: ExperimentDataset, out_dir: Path) -> list[Path]:
    apply_paper_style()
    fig, (ax_full, ax_tail) = plt.subplots(1, 2, figsize=(11.5, 4.4))

    max_p99 = 0.0
    for v in dataset.variants:
        sf = v.short_flows
        completed = sf[sf["completed"] == 1]["fct_ms"].to_numpy(dtype=float)
        if len(completed) == 0:
            continue
        x = np.sort(completed)
        y = np.arange(1, len(x) + 1) / len(x)
        max_p99 = max(max_p99, float(np.percentile(x, 99.5)))

        lw = 2.6 if v.highlight else 1.8
        zorder = 5 if v.highlight else 3
        ax_full.plot(x, y, label=v.label, color=v.color, linestyle=v.linestyle, linewidth=lw, zorder=zorder)
        ax_tail.plot(x, y, label=v.label, color=v.color, linestyle=v.linestyle, linewidth=lw, zorder=zorder)

    # Full CDF (log x-axis makes both 100ms median and 1000ms+ RTO tail readable)
    ax_full.set_xscale("log")
    ax_full.set_xlabel("Short-Flow Completion Time (ms, log scale)")
    ax_full.set_ylabel("CDF")
    ax_full.set_title("(a) Overall Short-Flow FCT Distribution")
    ax_full.set_ylim(0.0, 1.02)
    ax_full.axhline(0.95, color="#555555", linestyle=":", linewidth=0.9, alpha=0.7)
    ax_full.axhline(0.99, color="#555555", linestyle=":", linewidth=0.9, alpha=0.7)
    ax_full.legend(loc="lower right", frameon=True, framealpha=0.9)

    # Tail Zoom (CDF 0.85 -> 1.00)
    ax_tail.set_xscale("log")
    ax_tail.set_xlabel("Short-Flow Completion Time (ms, log scale)")
    ax_tail.set_ylabel("CDF (Tail: 85th–100th Percentile)")
    ax_tail.set_title("(b) Tail Latency Zoom (P85–P99+)")
    ax_tail.set_ylim(0.85, 1.002)
    ax_tail.axhline(0.95, color="#555555", linestyle=":", linewidth=0.9, alpha=0.7)
    ax_tail.axhline(0.99, color="#555555", linestyle=":", linewidth=0.9, alpha=0.7)
    ax_tail.legend(loc="lower right", frameon=True, framealpha=0.9)

    fig.suptitle(f"Web Short-Flow FCT CDF — {dataset.title}", y=1.02)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig1_fct_cdf")


# ---------------------------------------------------------------------------
# Figure 2: Short-Flow FCT Percentile Bars (Mean / P50 / P95 / P99)
# ---------------------------------------------------------------------------

def plot_fct_bars(dataset: ExperimentDataset, table: pd.DataFrame, out_dir: Path) -> list[Path]:
    apply_paper_style()
    fig, ax = plt.subplots(figsize=(10.5, 4.6))

    metrics = [
        ("fct_mean_ms", "fct_mean_std", "Mean"),
        ("fct_p50_ms", "fct_p50_std", "P50 (Median)"),
        ("fct_p95_ms", "fct_p95_std", "P95"),
        ("fct_p99_ms", "fct_p99_std", "P99"),
    ]
    n_groups = len(metrics)
    n_vars = len(dataset.variants)
    x = np.arange(n_groups)
    width = min(0.8 / max(n_vars, 1), 0.16)

    for i, v in enumerate(dataset.variants):
        row = table[table["variant_id"] == v.variant_id].iloc[0]
        vals = [row[m[0]] for m in metrics]
        errs = [row[m[1]] if row["runs"] > 1 else 0.0 for m in metrics]
        offset = (i - (n_vars - 1) / 2.0) * width

        bars = ax.bar(
            x + offset,
            vals,
            width=width * 0.92,
            label=v.label,
            color=v.color,
            edgecolor="black" if v.highlight else "none",
            linewidth=1.2 if v.highlight else 0.0,
            yerr=errs if any(e > 0 for e in errs) else None,
            capsize=2.5,
            error_kw={"elinewidth": 0.9, "alpha": 0.7},
            zorder=3,
        )
        for bar, val, err in zip(bars, vals, errs):
            top_y = val + (err if err > 0 else 0.0)
            ax.text(
                bar.get_x() + bar.get_width() / 2.0,
                top_y + table["fct_p99_ms"].max() * 0.015,
                f"{val:.0f}",
                ha="center",
                va="bottom",
                fontsize=7.2,
                rotation=90 if n_vars >= 6 else 0,
            )

    ax.set_xticks(x)
    ax.set_xticklabels([m[2] for m in metrics])
    ax.set_ylabel("Flow Completion Time (ms)")
    ax.set_title(f"Web Short-Flow FCT Summary — {dataset.title}")
    max_y = (table["fct_p99_ms"] + table["fct_p99_std"]).max()
    ax.set_ylim(0, max_y * 1.28)
    ax.legend(ncol=min(n_vars, 4), loc="upper left", frameon=True, framealpha=0.92)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig2_fct_percentiles")


# ---------------------------------------------------------------------------
# Figure 3: Causal Mechanism — Short vs. Elephant Drop Rate & Short-Flow RTOs
# ---------------------------------------------------------------------------

def plot_drop_and_rto(dataset: ExperimentDataset, table: pd.DataFrame, out_dir: Path) -> list[Path]:
    apply_paper_style()
    fig, (ax_drop, ax_rto) = plt.subplots(1, 2, figsize=(11.8, 4.5))

    labels = [v.label for v in dataset.variants]
    colors = [v.color for v in dataset.variants]
    x = np.arange(len(labels))
    w = 0.36

    short_drops = [table[table["variant_id"] == v.variant_id].iloc[0]["short_drop_pct"] for v in dataset.variants]
    ele_drops = [table[table["variant_id"] == v.variant_id].iloc[0]["elephant_drop_pct"] for v in dataset.variants]

    b1 = ax_drop.bar(x - w / 2, short_drops, width=w, label="Short Flows (Web)", color="#d62728", alpha=0.9, zorder=3)
    b2 = ax_drop.bar(x + w / 2, ele_drops, width=w, label="Elephant Flows (Bulk)", color="#1f77b4", alpha=0.85, zorder=3)
    for bar, val in zip(b1, short_drops):
        ax_drop.text(bar.get_x() + bar.get_width() / 2, val + 0.08, f"{val:.2f}%", ha="center", va="bottom", fontsize=7.5)
    for bar, val in zip(b2, ele_drops):
        ax_drop.text(bar.get_x() + bar.get_width() / 2, val + 0.08, f"{val:.2f}%", ha="center", va="bottom", fontsize=7.5)

    ax_drop.set_xticks(x)
    ax_drop.set_xticklabels(labels, rotation=20, ha="right")
    ax_drop.set_ylabel("Bottleneck Packet Drop Rate (%)")
    ax_drop.set_title("(a) Packet Drop Rate: Short vs. Elephant Flows")
    ax_drop.set_ylim(0, max(max(short_drops + ele_drops, default=1.0) * 1.25, 0.5))
    ax_drop.legend(loc="upper right", frameon=True)

    # Panel (b): Short-flow RTOs per run & affected flow ratio
    rto_vals = [table[table["variant_id"] == v.variant_id].iloc[0]["short_rto_per_run"] for v in dataset.variants]
    rto_pcts = [table[table["variant_id"] == v.variant_id].iloc[0]["short_flows_rto_pct"] for v in dataset.variants]

    bars_rto = ax_rto.bar(
        x,
        rto_vals,
        width=0.55,
        color=colors,
        edgecolor=["black" if v.highlight else "none" for v in dataset.variants],
        linewidth=1.2,
        zorder=3,
    )
    ymax_rto = max(max(rto_vals, default=1.0) * 1.25, 2.0)
    for bar, val, pct in zip(bars_rto, rto_vals, rto_pcts):
        ax_rto.text(
            bar.get_x() + bar.get_width() / 2,
            val + ymax_rto * 0.02,
            f"{val:.1f}\n({pct:.1f}%)",
            ha="center",
            va="bottom",
            fontsize=8.0,
        )

    ax_rto.set_xticks(x)
    ax_rto.set_xticklabels(labels, rotation=20, ha="right")
    ax_rto.set_ylabel("Short-Flow RTO Count per Run")
    ax_rto.set_title("(b) Short-Flow TCP RTOs (Count & % Flows Affected)")
    ax_rto.set_ylim(0, ymax_rto)

    fig.suptitle(f"Drop & RTO Root-Cause Breakdown — {dataset.title}", y=1.02)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig3_drop_and_rto")


# ---------------------------------------------------------------------------
# Figure 4: Bottleneck Queue Delay (Sojourn Time) Time Series
# ---------------------------------------------------------------------------

def plot_queue_delay(dataset: ExperimentDataset, table: pd.DataFrame, out_dir: Path) -> list[Path]:
    apply_paper_style()
    fig, (ax_ts, ax_bar) = plt.subplots(1, 2, figsize=(11.8, 4.4), gridspec_kw={"width_ratios": [1.65, 1.0]})

    for v in dataset.variants:
        qt = v.queue_trace
        if qt.empty:
            continue
        # Rolling median/mean smoothing over 5 samples (~100ms) keeps plots legible
        smooth = qt["sojourn_ms"].rolling(window=5, min_periods=1, center=True).mean()
        lw = 2.2 if v.highlight else 1.4
        alpha = 0.95 if v.highlight else 0.8
        ax_ts.plot(
            qt["time_s"],
            smooth,
            label=v.label,
            color=v.color,
            linestyle=v.linestyle,
            linewidth=lw,
            alpha=alpha,
        )

    pie_target_str = str(dataset.common_args.get("pieTargetDelay", "15ms"))
    target_ms = float(pie_target_str.replace("ms", "")) if "ms" in pie_target_str else 15.0
    ax_ts.axhline(target_ms, color="black", linestyle="--", linewidth=1.0, alpha=0.65, label=f"PIE Target ({target_ms:.0f} ms)")
    ax_ts.set_xlabel("Simulation Time (s)")
    ax_ts.set_ylabel("Bottleneck Queueing Delay (ms)")
    ax_ts.set_title("(a) Instantaneous Queueing Delay Over Time")
    ax_ts.legend(loc="upper right", ncol=2, fontsize=8.5, frameon=True, framealpha=0.9)

    # Panel (b): Mean & P95 Queue Delay summary bars
    labels = [v.label for v in dataset.variants]
    x = np.arange(len(labels))
    w = 0.36
    q_mean = [table[table["variant_id"] == v.variant_id].iloc[0]["queue_delay_mean_ms"] for v in dataset.variants]
    q_p95 = [table[table["variant_id"] == v.variant_id].iloc[0]["queue_delay_p95_ms"] for v in dataset.variants]

    ax_bar.bar(x - w / 2, q_mean, width=w, label="Mean Delay", color="#4e79a7", zorder=3)
    ax_bar.bar(x + w / 2, q_p95, width=w, label="P95 Delay", color="#f28e2b", zorder=3)
    ax_bar.axhline(target_ms, color="black", linestyle="--", linewidth=1.0, alpha=0.65)
    ax_bar.set_xticks(x)
    ax_bar.set_xticklabels(labels, rotation=22, ha="right")
    ax_bar.set_ylabel("Queueing Delay (ms)")
    ax_bar.set_title("(b) Steady-State Queueing Delay")
    ax_bar.legend(loc="upper right", frameon=True)

    fig.suptitle(f"Bottleneck Queue Stability — {dataset.title}", y=1.02)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig4_queue_delay")


# ---------------------------------------------------------------------------
# Figure 5: Efficiency & Fairness (Link Utilization + Jain's Fairness Index)
# ---------------------------------------------------------------------------

def plot_utilization_fairness(dataset: ExperimentDataset, table: pd.DataFrame, out_dir: Path) -> list[Path]:
    apply_paper_style()
    fig, (ax_u, ax_f) = plt.subplots(1, 2, figsize=(11.2, 4.2))

    labels = [v.label for v in dataset.variants]
    colors = [v.color for v in dataset.variants]
    x = np.arange(len(labels))

    utils = [table[table["variant_id"] == v.variant_id].iloc[0]["link_util_pct"] for v in dataset.variants]
    u_errs = [table[table["variant_id"] == v.variant_id].iloc[0]["link_util_std"] for v in dataset.variants]
    jains = [table[table["variant_id"] == v.variant_id].iloc[0]["jain_fairness"] for v in dataset.variants]
    j_errs = [table[table["variant_id"] == v.variant_id].iloc[0]["jain_fairness_std"] for v in dataset.variants]

    b1 = ax_u.bar(
        x,
        utils,
        width=0.55,
        color=colors,
        edgecolor=["black" if v.highlight else "none" for v in dataset.variants],
        linewidth=1.2,
        yerr=u_errs if any(e > 0 for e in u_errs) else None,
        capsize=3,
        zorder=3,
    )
    ax_u.axhline(95.0, color="#555555", linestyle="--", linewidth=1.0, label="95% Target")
    for bar, val, err in zip(b1, utils, u_errs):
        top_y = val + (err if err > 0 else 0.0)
        ax_u.text(bar.get_x() + bar.get_width() / 2, top_y + 1.2, f"{val:.1f}%", ha="center", va="bottom", fontsize=8.5)
    ax_u.set_xticks(x)
    ax_u.set_xticklabels(labels, rotation=20, ha="right")
    ax_u.set_ylabel("Bottleneck Link Utilization (%)")
    ax_u.set_ylim(0, 112)
    ax_u.set_title("(a) Bottleneck Link Utilization")
    ax_u.legend(loc="lower right", frameon=True)

    b2 = ax_f.bar(
        x,
        jains,
        width=0.55,
        color=colors,
        edgecolor=["black" if v.highlight else "none" for v in dataset.variants],
        linewidth=1.2,
        yerr=j_errs if any(e > 0 for e in j_errs) else None,
        capsize=3,
        zorder=3,
    )
    for bar, val, err in zip(b2, jains, j_errs):
        top_y = val + (err if err > 0 else 0.0)
        ax_f.text(bar.get_x() + bar.get_width() / 2, top_y + 0.018, f"{val:.3f}", ha="center", va="bottom", fontsize=8.5)
    ax_f.set_xticks(x)
    ax_f.set_xticklabels(labels, rotation=20, ha="right")
    ax_f.set_ylabel("Jain's Fairness Index (Elephant Flows)")
    ax_f.set_ylim(0, 1.16)
    ax_f.set_title("(b) Elephant-Flow Throughput Fairness")

    fig.suptitle(f"Throughput & Fairness Trade-off — {dataset.title}", y=1.02)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig5_utilization_fairness")


# ---------------------------------------------------------------------------
# Figure S: Generic Parameter Sweep Plot (for Ablations like K Sensitivity)
# ---------------------------------------------------------------------------

def plot_parameter_sweep(dataset: ExperimentDataset, table: pd.DataFrame, out_dir: Path) -> list[Path]:
    apply_paper_style()
    sweep_df = table.dropna(subset=["sweep_value"]).sort_values("sweep_value")
    if sweep_df.empty:
        return []

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.5, 4.4))
    xs = sweep_df["sweep_value"].to_numpy(dtype=float)

    ax1.plot(xs, sweep_df["fct_mean_ms"], marker="o", linewidth=2.0, label="Mean FCT", color="#4e79a7")
    ax1.plot(xs, sweep_df["fct_p95_ms"], marker="s", linewidth=2.0, label="P95 FCT", color="#f28e2b")
    ax1.plot(xs, sweep_df["fct_p99_ms"], marker="^", linewidth=2.4, label="P99 FCT", color="#d62728")
    ax1.set_xlabel(dataset.sweep_xlabel)
    ax1.set_ylabel("Short-Flow FCT (ms)")
    ax1.set_title("(a) Short-Flow FCT vs. Parameter")
    ax1.legend(loc="best", frameon=True)

    ax2.plot(xs, sweep_df["queue_delay_mean_ms"], marker="o", linewidth=2.0, label="Mean Queue Delay (ms)", color="#2ca02c")
    ax2_r = ax2.twinx()
    ax2_r.plot(xs, sweep_df["short_drop_pct"], marker="D", linestyle="--", linewidth=2.0, label="Short-Flow Drop Rate (%)", color="#9467bd")
    ax2_r.spines["top"].set_visible(False)

    ax2.set_xlabel(dataset.sweep_xlabel)
    ax2.set_ylabel("Mean Queueing Delay (ms)", color="#2ca02c")
    ax2_r.set_ylabel("Short-Flow Drop Rate (%)", color="#9467bd")
    ax2.set_title("(b) Queue Stability & Drop Protection")

    lines1, labels1 = ax2.get_legend_handles_labels()
    lines2, labels2 = ax2_r.get_legend_handles_labels()
    ax2.legend(lines1 + lines2, labels1 + labels2, loc="best", frameon=True)

    fig.suptitle(dataset.title, y=1.02)
    fig.tight_layout()
    return _save_fig(fig, out_dir, "fig_sweep_tradeoff")
