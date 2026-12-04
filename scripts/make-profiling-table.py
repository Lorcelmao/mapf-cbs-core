"""Builds per-(map, solver, k, status_group) profiling tables (CSV + Markdown)
from a controlled Mode B benchmark JSONL log.

Separates solved runs from timed-out / resource-limited runs so percentages are
never distorted by mixing fast solved cases with 60s timeouts.

Usage:
  python scripts/make-profiling-table.py \
      --input benchmark-runs/cbs_test_mode_b.jsonl \
      --out-dir benchmark-runs/figures
"""
from __future__ import annotations

import argparse
import csv
import json
from collections import defaultdict
from pathlib import Path
import statistics


def load_jsonl(path: str) -> list[dict]:
    recs: dict[str, dict] = {}
    with open(path, encoding="utf-8") as f:
        for ln in f:
            ln = ln.strip()
            if ln:
                r = json.loads(ln)
                recs[r["run_id"]] = r
    return list(recs.values())


def status_group(rec: dict) -> str:
    st = rec.get("status", "error")
    res = rec.get("result") or {}
    if st == "solved":
        val = res.get("validity")
        if val == "valid":
            return "solved"
        if val == "invalid":
            return "invalid"
        return "solved_unchecked"
    if st in ("timeout", "resource_limit"):
        return "timeout_or_limit"
    return st


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--input", required=True, help="Mode B controlled JSONL")
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--solvers", nargs="+")
    args = ap.parse_args()

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    recs = load_jsonl(args.input)
    if args.solvers:
        recs = [r for r in recs if r["solver_name"] in args.solvers]

    groups: dict[tuple[str, str, int, str], list[dict]] = defaultdict(list)
    for r in recs:
        if r.get("result") is None:
            continue
        groups[(r["map"], r["solver_name"], int(r["k"]), status_group(r))].append(r)

    rows = []
    for (m, s, k, grp), rs in sorted(groups.items()):
        tot_t = sum(float(r["result"].get("runtime_s") or 0.0) for r in rs)
        ll_t = sum(float(r["result"].get("runtime_lowlevel_s") or 0.0) for r in rs)
        det_t = sum(float(r["result"].get("runtime_detect_s") or 0.0) for r in rs)
        hl_t = max(0.0, tot_t - ll_t - det_t)
        ll_pct = (100.0 * ll_t / tot_t) if tot_t > 0 else 0.0
        det_pct = (100.0 * det_t / tot_t) if tot_t > 0 else 0.0
        hl_pct = (100.0 * hl_t / tot_t) if tot_t > 0 else 0.0

        tot_ll_calls = sum(int(r["result"].get("ll_calls") or 0) for r in rs)
        tot_ll_exp = sum(int(r["result"].get("ll_expanded") or 0) for r in rs)
        avg_ll_exp = (tot_ll_exp / tot_ll_calls) if tot_ll_calls > 0 else 0.0

        hl_exps = [int(r["result"].get("hl_expanded") or 0) for r in rs]
        mems_mb = [int(r["result"].get("peak_memory_bytes") or 0) / 1048576.0 for r in rs]
        n_res_limit = sum(1 for r in rs if r.get("status") == "resource_limit")

        rows.append({
            "map": m,
            "solver_name": s,
            "k": k,
            "group": grp,
            "n": len(rs),
            "resource_limit_n": n_res_limit,
            "hl_expanded_med": round(statistics.median(hl_exps), 1),
            "ll_exp_per_call": round(avg_ll_exp, 1),
            "lowlevel_pct": round(ll_pct, 1),
            "detect_pct": round(det_pct, 1),
            "highlevel_pct": round(hl_pct, 1),
            "peak_mem_med_mb": round(statistics.median(mems_mb), 1),
            "peak_mem_max_mb": round(max(mems_mb), 1),
        })

    csv_path = out_dir / "profiling_table.csv"
    fields = list(rows[0].keys()) if rows else [
        "map", "solver_name", "k", "group", "n", "resource_limit_n", "hl_expanded_med",
        "ll_exp_per_call", "lowlevel_pct", "detect_pct", "highlevel_pct",
        "peak_mem_med_mb", "peak_mem_max_mb",
    ]
    with open(csv_path, "w", newline="", encoding="utf-8") as f:
        wr = csv.DictWriter(f, fieldnames=fields)
        wr.writeheader()
        wr.writerows(rows)

    md_lines = [
        "| Map | Solver | k | Group | n | Med HL exp | LL exp/call | LL % | Detect/MDD % | HL % | Peak RAM med/max (MiB) |",
        "|---|---|---:|---|---:|---:|---:|---:|---:|---:|---:|",
    ]
    for r in rows:
        md_lines.append(
            f"| {r['map']} | {r['solver_name']} | {r['k']} | {r['group']} | {r['n']} | "
            f"{r['hl_expanded_med']} | {r['ll_exp_per_call']} | {r['lowlevel_pct']}% | "
            f"{r['detect_pct']}% | {r['highlevel_pct']}% | "
            f"{r['peak_mem_med_mb']} / {r['peak_mem_max_mb']} |"
        )
    md_path = out_dir / "profiling_table.md"
    md_path.write_text("\n".join(md_lines) + "\n", encoding="utf-8")
    print(f"Wrote {csv_path} and {md_path} ({len(rows)} rows)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
