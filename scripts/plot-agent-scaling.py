"""Generates E2 agent-scaling figures (log-log runtime, semi-log runtime, CT nodes,
and success rate) from benchmark JSONL logs.

Keeps Mode A (throughput: success rate, CT nodes) strictly separate from Mode B
(controlled single-process runtime), per V5 section 6.2.

Usage:
  python scripts/plot-agent-scaling.py \
      --mode-a benchmark-runs/cbs_test_mode_a.jsonl \
      --mode-b benchmark-runs/cbs_test_mode_b.jsonl \
      --out-dir benchmark-runs/figures
"""
from __future__ import annotations

import argparse
import csv
import json
import sys
from collections import defaultdict
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

STYLE = {
    "cbs": ("CBS", "#4C72B0", "o"),
    "cbs-first": ("CBS (First)", "#4C72B0", "o"),
    "cbs-earliest": ("CBS (Earliest)", "#DD8452", "s"),
    "cbs-cardinal": ("CBS (Cardinal-first)", "#55A868", "^"),
}


def load_jsonl(path: str) -> list[dict]:
    recs: dict[str, dict] = {}
    with open(path, encoding="utf-8") as f:
        for ln in f:
            ln = ln.strip()
            if ln:
                r = json.loads(ln)
                recs[r["run_id"]] = r
    return list(recs.values())


def is_valid_solved(rec: dict) -> bool:
    res = rec.get("result") or {}
    return rec.get("status") == "solved" and res.get("validity") == "valid"


def pct(xs: list[float], p: float) -> float:
    return float(np.percentile(xs, p)) if xs else float("nan")


def summarize(recs: list[dict], metric: str) -> dict[tuple[str, str, int], dict]:
    groups: dict[tuple[str, str, int], list[dict]] = defaultdict(list)
    for r in recs:
        groups[(r["map"], r["solver_name"], int(r["k"]))].append(r)
    out = {}
    for key, rs in groups.items():
        ok = [r for r in rs if is_valid_solved(r)]
        vals = [float(r["result"][metric]) for r in ok if r["result"].get(metric) is not None]
        out[key] = {
            "n": len(rs),
            "solved": len(ok),
            "sr": 100.0 * len(ok) / len(rs) if rs else 0.0,
            "med": pct(vals, 50),
            "q1": pct(vals, 25),
            "q3": pct(vals, 75),
        }
    return out


def plot_runtime(summary_rt: dict, summary_sr: dict, maps: list[str], solvers: list[str],
                 logx: bool, title_note: str, out_base: Path) -> None:
    fig, axes = plt.subplots(2, len(maps), figsize=(4.5 * len(maps), 5.4),
                             gridspec_kw={"height_ratios": [2.2, 1.0]}, sharex="col")
    if len(maps) == 1:
        axes = axes.reshape(2, 1)
    for col, m in enumerate(maps):
        ax_top, ax_bot = axes[0, col], axes[1, col]
        ks = sorted({k for (mm, _, k) in summary_sr if mm == m})
        for s in solvers:
            label, color, marker = STYLE.get(s, (s, "#666666", "d"))
            xs_rt, med, q1, q3 = [], [], [], []
            xs_sr, sr = [], []
            for k in ks:
                d_sr = summary_sr.get((m, s, k))
                if d_sr:
                    xs_sr.append(k)
                    sr.append(d_sr["sr"])
                d_rt = summary_rt.get((m, s, k))
                if d_rt and d_rt["solved"] > 0 and np.isfinite(d_rt["med"]):
                    xs_rt.append(k)
                    med.append(max(d_rt["med"], 1e-6))
                    q1.append(max(d_rt["q1"], 1e-6))
                    q3.append(max(d_rt["q3"], 1e-6))
            if xs_rt:
                ax_top.plot(xs_rt, med, marker=marker, color=color, label=label, lw=1.6)
                ax_top.fill_between(xs_rt, q1, q3, color=color, alpha=0.14)
            if xs_sr:
                ax_bot.plot(xs_sr, sr, marker=marker, color=color, label=label, lw=1.4)
        if logx:
            ax_top.set_xscale("log")
            ax_bot.set_xscale("log")
            ax_top.xaxis.set_minor_formatter(plt.NullFormatter())
            ax_bot.xaxis.set_minor_formatter(plt.NullFormatter())
        ax_top.set_yscale("log")
        ax_top.set_title(m, fontsize=10)
        ax_top.grid(True, which="both", alpha=0.25)
        ax_bot.set_ylim(-5, 105)
        ax_bot.set_xlabel("Number of agents k" + (" (log scale)" if logx else ""))
        ax_bot.set_xticks(ks)
        ax_bot.set_xticklabels([str(k) for k in ks], fontsize=8)
        ax_bot.grid(True, alpha=0.25)
    axes[0, 0].set_ylabel("Median runtime (s) [IQR]\n(solved instances only)")
    axes[1, 0].set_ylabel("Success rate (%)")
    axes[0, 0].legend(fontsize=8, loc="upper left")
    fig.suptitle(title_note, fontsize=10)
    fig.tight_layout()
    fig.savefig(out_base.with_suffix(".png"), dpi=180)
    fig.savefig(out_base.with_suffix(".svg"))
    plt.close(fig)


def plot_ct_nodes(
    summary_hl: dict, maps: list[str], solvers: list[str], timeout_label: str, out_base: Path
) -> None:
    fig, axes = plt.subplots(1, len(maps), figsize=(4.5 * len(maps), 3.6))
    if len(maps) == 1:
        axes = [axes]
    for ax, m in zip(axes, maps):
        ks = sorted({k for (mm, _, k) in summary_hl if mm == m})
        for s in solvers:
            label, color, marker = STYLE.get(s, (s, "#666666", "d"))
            xs, med, q1, q3 = [], [], [], []
            for k in ks:
                d = summary_hl.get((m, s, k))
                if d and d["solved"] > 0:
                    xs.append(k)
                    med.append(max(d["med"], 1.0))
                    q1.append(max(d["q1"], 1.0))
                    q3.append(max(d["q3"], 1.0))
            if xs:
                ax.plot(xs, med, marker=marker, color=color, label=label, lw=1.6)
                ax.fill_between(xs, q1, q3, color=color, alpha=0.14)
        ax.set_yscale("log")
        ax.set_title(m, fontsize=10)
        ax.set_xlabel("Number of agents k")
        ax.set_xticks(ks)
        ax.grid(True, which="both", alpha=0.25)
    axes[0].set_ylabel("Median CT nodes expanded [IQR]\n(solved instances only)")
    axes[0].legend(fontsize=8, loc="upper left")
    fig.suptitle(
        f"E2: Machine-independent CT expansions vs agent count k (Mode A, {timeout_label} timeout)",
        fontsize=10,
    )
    fig.tight_layout()
    fig.savefig(out_base.with_suffix(".png"), dpi=180)
    fig.savefig(out_base.with_suffix(".svg"))
    plt.close(fig)


def infer_timeout_label(recs: list[dict]) -> str:
    vals = sorted({float(r["timeout_s"]) for r in recs if r.get("timeout_s") is not None})
    if not vals:
        return "unknown"
    if len(vals) == 1:
        t = vals[0]
        return f"{int(t)}s" if t.is_integer() else f"{t:g}s"
    return "/".join(f"{int(t)}s" if t.is_integer() else f"{t:g}s" for t in vals)


def warn_unchecked(label: str, recs: list[dict]) -> None:
    n_unchecked = sum(
        1 for r in recs
        if r.get("status") == "solved" and (r.get("result") or {}).get("validity") == "unchecked"
    )
    if n_unchecked:
        print(
            f"WARNING: {label} contains {n_unchecked} solved record(s) with validity='unchecked' "
            "(excluded from valid solved counts).",
            file=sys.stderr,
        )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--mode-a", required=True, help="Mode A JSONL (success rate & CT nodes)")
    ap.add_argument("--mode-b", help="Mode B JSONL (controlled single-process runtime)")
    ap.add_argument("--solvers", nargs="+", help="optional solver_name filter/order")
    ap.add_argument("--out-dir", required=True)
    args = ap.parse_args()

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    recs_a = load_jsonl(args.mode_a)
    if not recs_a:
        print(f"No records found in {args.mode_a}", file=sys.stderr)
        return 1
    recs_b = load_jsonl(args.mode_b) if args.mode_b else recs_a
    warn_unchecked("Mode A", recs_a)
    if args.mode_b:
        warn_unchecked("Mode B", recs_b)
    rt_source = "Mode B controlled, 1 worker" if args.mode_b else "Mode A throughput (noisy!)"
    timeout_label = infer_timeout_label(recs_a)

    maps = sorted({r["map"] for r in recs_a})
    found_solvers = sorted({r["solver_name"] for r in recs_a})
    order = ["cbs", "cbs-first", "cbs-earliest", "cbs-cardinal"]
    solvers = args.solvers or [s for s in order if s in found_solvers] + [s for s in found_solvers if s not in order]

    sr_a = summarize(recs_a, "soc")
    hl_a = summarize(recs_a, "hl_expanded")
    rt_b = summarize(recs_b, "runtime_s")

    plot_runtime(rt_b, sr_a, maps, solvers, logx=True,
                 title_note=f"E2: Log-log runtime ({rt_source}) & success rate (Mode A, {timeout_label})",
                 out_base=out_dir / "fig_e2_runtime_loglog")
    plot_runtime(rt_b, sr_a, maps, solvers, logx=False,
                 title_note=f"E2: Semi-log runtime ({rt_source}) & success rate (Mode A, {timeout_label})",
                 out_base=out_dir / "fig_e2_runtime_semilog")
    plot_ct_nodes(hl_a, maps, solvers, timeout_label, out_base=out_dir / "fig_e2_ct_nodes")

    csv_path = out_dir / "e2_scaling_summary.csv"
    with open(csv_path, "w", newline="", encoding="utf-8") as f:
        fields = [
            "map", "solver_name", "k", "n_mode_a", "solved_mode_a", "success_rate_pct",
            "hl_expanded_med", "hl_expanded_q1", "hl_expanded_q3",
            "n_rt", "solved_rt", "runtime_med_s", "runtime_q1_s", "runtime_q3_s", "rt_source",
        ]
        wr = csv.DictWriter(f, fieldnames=fields)
        wr.writeheader()
        for m in maps:
            ks = sorted({k for (mm, _, k) in sr_a if mm == m})
            for k in ks:
                for s in solvers:
                    da = sr_a.get((m, s, k))
                    dh = hl_a.get((m, s, k))
                    db = rt_b.get((m, s, k))
                    if not da:
                        continue
                    wr.writerow({
                        "map": m, "solver_name": s, "k": k,
                        "n_mode_a": da["n"], "solved_mode_a": da["solved"],
                        "success_rate_pct": round(da["sr"], 2),
                        "hl_expanded_med": round(dh["med"], 1) if dh and dh["solved"] else "",
                        "hl_expanded_q1": round(dh["q1"], 1) if dh and dh["solved"] else "",
                        "hl_expanded_q3": round(dh["q3"], 1) if dh and dh["solved"] else "",
                        "n_rt": db["n"] if db else 0,
                        "solved_rt": db["solved"] if db else 0,
                        "runtime_med_s": f"{db['med']:.6f}" if db and db["solved"] else "",
                        "runtime_q1_s": f"{db['q1']:.6f}" if db and db["solved"] else "",
                        "runtime_q3_s": f"{db['q3']:.6f}" if db and db["solved"] else "",
                        "rt_source": "mode_b" if args.mode_b else "mode_a",
                    })
    print(f"Wrote figures and {csv_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
