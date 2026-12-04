"""Benchmark driver for mapf_solver on TV3 MovingAI manifests with optional
independent path validation via TV4's tv4_cli.

Outputs one JSON object per line (.jsonl) matching the exact top-level record
layout of TV3's tools/run_benchmark.py so results feed directly (without edits)
into TV3's results_schema.py, summarize.py, ablation_report.py,
export_tv4_csv.py, and TV4's analyze_results.py.

Examples:
  # Mode A (throughput batch) with independent TV4 validation:
  python scripts/run-cbs-benchmark.py \
      --manifest .../manifest_test.csv --solvers .../solvers_ablation.json \
      --exe build/mapf_solver.exe --maps-dir .../mapf-map --scen-dir .../movingai \
      --paths-dir benchmark-runs/paths --tv4-cli .../tv4_cli.exe \
      --out benchmark-runs/cbs_test_mode_a.jsonl --timeout 60 --workers 4

  # Mode B (controlled single-process runtime for scaling & profiling):
  python scripts/run-cbs-benchmark.py ... --mode controlled --out cbs_test_mode_b.jsonl
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

GRACE_SECONDS = 10.0

STATUS_ALIASES = {
    "success": "solved",
    "infeasible": "no_solution",
    "memout": "resource_limit",
}


class PathsFormatError(ValueError):
    """Raised when the solver's --paths output is malformed."""


class ValidatorInfraError(RuntimeError):
    """Raised when the external validator harness fails (not a solver defect)."""


def is_strict_int(val: object) -> bool:
    return isinstance(val, int) and not isinstance(val, bool)


def merge_solver_args(
    base_args: list[str], max_nodes: int | None, max_memory_mb: int | None
) -> list[str]:
    strip_flags: set[str] = set()
    if max_nodes is not None:
        strip_flags.add("--max-nodes")
    if max_memory_mb is not None:
        strip_flags.add("--max-memory-mb")

    out: list[str] = []
    skip_next = False
    for raw in base_args:
        tok = str(raw)
        if skip_next:
            skip_next = False
            continue
        if tok in strip_flags:
            skip_next = True
            continue
        if any(tok.startswith(flag + "=") for flag in strip_flags):
            continue
        out.append(tok)

    if max_nodes is not None:
        out += ["--max-nodes", str(max_nodes)]
    if max_memory_mb is not None:
        out += ["--max-memory-mb", str(max_memory_mb)]
    return out


def normalize_status(result: dict) -> str:
    raw = result.get("status", "error")
    st = STATUS_ALIASES.get(raw, raw)
    if st == "solved" and result.get("validity") == "invalid":
        return "invalid"
    return st


def resolve_exe(path_str: str) -> str | None:
    for cand in (path_str, path_str + ".exe"):
        if os.path.isfile(cand):
            return os.path.abspath(cand)
    return shutil.which(path_str)


def detect_git_commit(repo_hint: Path) -> str:
    try:
        proc = subprocess.run(
            ["git", "-C", str(repo_hint), "rev-parse", "--short=12", "HEAD"],
            capture_output=True, text=True, timeout=5,
        )
        if proc.returncode == 0:
            dirty = subprocess.run(
                ["git", "-C", str(repo_hint), "status", "--porcelain"],
                capture_output=True, text=True, timeout=5,
            )
            suffix = "-dirty" if dirty.stdout.strip() else ""
            return proc.stdout.strip() + suffix
    except (OSError, subprocess.SubprocessError):
        pass
    return "unknown"


def load_manifest(
    path: str,
    split: str | None,
    maps: list[str] | None,
    ks: list[int] | None,
    scen_ids: list[int] | None,
) -> list[dict]:
    with open(path, encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    out = []
    for r in rows:
        if split and r["split"] != split:
            continue
        if maps and r["map"] not in maps:
            continue
        if ks and int(r["k"]) not in ks:
            continue
        if scen_ids and int(r["scen_id"]) not in scen_ids:
            continue
        out.append(r)
    return out


def load_done(out_path: str, retry_failed: bool) -> set[str]:
    latest: dict[str, dict] = {}
    if not os.path.exists(out_path):
        return set()
    with open(out_path, encoding="utf-8") as f:
        for ln in f:
            ln = ln.strip()
            if not ln:
                continue
            try:
                rec = json.loads(ln)
            except json.JSONDecodeError:
                continue
            if not isinstance(rec, dict):
                continue
            rid = rec.get("run_id")
            if not isinstance(rid, str):
                continue
            latest[rid] = rec
    return {
        rid
        for rid, rec in latest.items()
        if not (retry_failed and rec.get("runner_status") in ("crash", "killed"))
    }


def plan_runs(
    instances: list[dict], solvers: list[dict], seeds: list[int]
) -> list[tuple[dict, dict, int]]:
    """Interleave and rotate solver order across instances to minimize thermal/cache bias."""
    runs = []
    n = len(solvers)
    for idx, inst in enumerate(instances):
        order = [solvers[(idx + j) % n] for j in range(n)]
        for seed in seeds:
            for s in order:
                runs.append((inst, s, seed))
    return runs


def parse_tv1_paths(paths_file: Path) -> list[list[tuple[int, int]]]:
    """Parses mapf_solver --paths output (x,y per timestep) into (row, col) pairs."""
    lines = [ln.strip() for ln in paths_file.read_text(encoding="utf-8").splitlines() if ln.strip()]
    if not lines:
        raise PathsFormatError("empty paths file")
    header = lines[0].split()
    try:
        declared = int(header[1]) if len(header) == 2 else -1
    except ValueError as exc:
        raise PathsFormatError(f"invalid TV1 paths header: {lines[0]!r}") from exc
    if len(header) != 2 or header[0] != "agents" or declared != len(lines) - 1:
        raise PathsFormatError(f"invalid TV1 paths header: {lines[0]!r}")
    out: list[list[tuple[int, int]]] = []
    for i, line in enumerate(lines[1:]):
        parts = line.split()
        if not parts or parts[0] != str(i) or len(parts) < 2:
            raise PathsFormatError(f"invalid agent row {i}")
        coords: list[tuple[int, int]] = []
        for token in parts[1:]:
            pair = token.split(",")
            if len(pair) != 2:
                raise PathsFormatError(f"invalid coordinate {token!r} in agent row {i}")
            try:
                x, y = int(pair[0]), int(pair[1])
            except ValueError as exc:
                raise PathsFormatError(f"non-integer coordinate {token!r} in agent row {i}") from exc
            coords.append((y, x))
        out.append(coords)
    return out


_MAP_CACHE: dict[str, tuple[int, int, list[str]]] = {}
_MAP_CACHE_LOCK = threading.Lock()


def read_map_for_tv4(map_path: str) -> tuple[int, int, list[str]]:
    with _MAP_CACHE_LOCK:
        cached = _MAP_CACHE.get(map_path)
        if cached is not None:
            return cached
    try:
        raw_lines = Path(map_path).read_text(encoding="utf-8-sig").splitlines()
    except OSError as exc:
        raise ValidatorInfraError(f"cannot read map {map_path}: {exc}") from exc

    h: int | None = None
    w: int | None = None
    map_idx: int | None = None
    for idx, ln in enumerate(raw_lines):
        stripped = ln.strip()
        if not stripped:
            continue
        parts = stripped.split()
        key = parts[0].lower()
        if key == "map":
            map_idx = idx + 1
            break
        if key == "height" and len(parts) == 2:
            try:
                h = int(parts[1])
            except ValueError as exc:
                raise ValidatorInfraError(f"invalid height in {map_path}: {ln!r}") from exc
        elif key == "width" and len(parts) == 2:
            try:
                w = int(parts[1])
            except ValueError as exc:
                raise ValidatorInfraError(f"invalid width in {map_path}: {ln!r}") from exc

    if h is None or w is None or h <= 0 or w <= 0 or map_idx is None:
        raise ValidatorInfraError(f"malformed MovingAI map header in {map_path}")
    grid_lines = [ln.rstrip("\r\n") for ln in raw_lines[map_idx:] if ln.strip()]
    if len(grid_lines) != h or any(len(row) != w for row in grid_lines):
        raise ValidatorInfraError(
            f"map dimensions mismatch in {map_path}: expected {h}x{w}, got {len(grid_lines)} rows"
        )
    rows = ["".join("." if c in ".GS" else "#" for c in row) for row in grid_lines]
    val = (h, w, rows)
    with _MAP_CACHE_LOCK:
        _MAP_CACHE[map_path] = val
    return val


def validate_with_tv4(
    tv4_cli: str, map_path: str, scen_path: str, k: int, paths_file: Path, reported_soc: int | None
) -> dict:
    h, w, rows = read_map_for_tv4(map_path)
    try:
        raw_scen = Path(scen_path).read_text(encoding="utf-8-sig").splitlines()
    except OSError as exc:
        raise ValidatorInfraError(f"cannot read scenario {scen_path}: {exc}") from exc
    scen_lines: list[str] = []
    for ln in raw_scen:
        stripped = ln.strip()
        if not stripped:
            continue
        if not scen_lines and stripped.lower().startswith("version"):
            continue
        scen_lines.append(stripped)
    if len(scen_lines) < k:
        raise ValidatorInfraError(f"scenario has only {len(scen_lines)} lines, need {k}")
    inst_lines = [f"{h} {w}", *rows, str(k)]
    for idx, ln in enumerate(scen_lines[:k]):
        parts = ln.split()
        if len(parts) < 8:
            raise ValidatorInfraError(f"malformed scenario line {idx} in {scen_path}")
        try:
            sx, sy, gx, gy = int(parts[4]), int(parts[5]), int(parts[6]), int(parts[7])
        except ValueError as exc:
            raise ValidatorInfraError(f"non-integer coords on scenario line {idx}") from exc
        inst_lines.append(f"{sy} {sx} {gy} {gx}")

    paths = parse_tv1_paths(paths_file)
    tv4_path_lines = [str(len(paths))]
    for p in paths:
        flat = [str(len(p))]
        for r, c in p:
            flat.append(str(r))
            flat.append(str(c))
        tv4_path_lines.append(" ".join(flat))

    try:
        with tempfile.TemporaryDirectory(prefix="tv4val_") as td:
            inst_f = Path(td) / "inst.mapf"
            path_f = Path(td) / "paths.txt"
            inst_f.write_text("\n".join(inst_lines) + "\n", encoding="utf-8")
            path_f.write_text("\n".join(tv4_path_lines) + "\n", encoding="utf-8")
            proc = subprocess.run(
                [tv4_cli, "--mode", "validate", "--instance", str(inst_f), "--paths", str(path_f)],
                capture_output=True, text=True, timeout=60,
            )
    except (OSError, subprocess.SubprocessError) as exc:
        raise ValidatorInfraError(f"tv4_cli invocation failed: {exc}") from exc

    text = proc.stdout.strip() or proc.stderr.strip()
    try:
        check = json.loads(text)
    except json.JSONDecodeError as exc:
        raise ValidatorInfraError(f"tv4_cli returned invalid JSON: {exc}") from exc
    if not isinstance(check, dict):
        raise ValidatorInfraError("tv4_cli output is not a JSON object")
    if check.get("status") == "error":
        raise ValidatorInfraError(check.get("message", "tv4_cli error"))
    valid = check.get("validity") is True
    tv4_soc = check.get("cost")
    cost_match = (
        valid
        and is_strict_int(reported_soc)
        and is_strict_int(tv4_soc)
        and reported_soc == tv4_soc
    )
    return {
        "source": "independent_tv4",
        "valid": valid and cost_match,
        "tv4_validity": valid,
        "soc": tv4_soc,
        "makespan": check.get("makespan"),
        "reported_cost_matches": cost_match,
        "message": check.get("message", ""),
    }


def safe_filename(run_id: str) -> str:
    return run_id.replace("|", "__").replace("/", "_").replace("\\", "_")


def run_one(
    exe: str,
    inst: dict,
    solver: dict,
    seed: int,
    timeout: float,
    maps_dir: str,
    scen_dir: str,
    paths_dir: str | None,
    keep_paths: bool,
    tv4_cli: str | None,
    max_nodes: int | None,
    max_memory_mb: int | None,
    git_commit: str,
    machine_name: str,
) -> dict:
    run_id = f"{inst['instance_id']}|{solver['name']}|{seed}"
    m, t, sid = inst["map"], inst["scen_type"], inst["scen_id"]
    map_path = os.path.abspath(os.path.join(maps_dir, f"{m}.map"))
    scen_path = os.path.abspath(os.path.join(scen_dir, f"scen-{t}", f"{m}-{t}-{sid}.scen"))
    k = int(inst["k"])

    with tempfile.TemporaryDirectory(prefix="mapf_run_") as run_td:
        out_json = os.path.join(run_td, "result.json")
        temp_paths = False
        if paths_dir is not None:
            os.makedirs(paths_dir, exist_ok=True)
            paths_file: Path | None = Path(
                os.path.abspath(os.path.join(paths_dir, safe_filename(run_id) + ".paths"))
            )
            paths_file.unlink(missing_ok=True)
        elif tv4_cli is not None:
            paths_file = Path(os.path.join(run_td, "result.paths"))
            temp_paths = True
        else:
            paths_file = None

        cmd = [
            exe,
            "--map", map_path,
            "--scen", scen_path,
            "--agents", str(k),
            "--solver", solver["solver"],
            "--w", str(solver.get("w", 1.0)),
            "--seed", str(seed),
            "--timeout", str(timeout),
            "--output", out_json,
        ]
        if paths_file is not None:
            cmd += ["--paths", str(paths_file)]
        cmd += merge_solver_args(solver.get("args", []), max_nodes, max_memory_mb)

        rec: dict = {
            "run_id": run_id,
            "instance_id": inst["instance_id"],
            "split": inst["split"],
            "map": m,
            "scen_type": t,
            "scen_id": int(sid),
            "k": k,
            "instance_sha1": inst.get("sha1"),
            "solver_name": solver["name"],
            "solver": solver["solver"],
            "w": solver.get("w", 1.0),
            "seed": seed,
            "timeout_s": timeout,
            "cmd": cmd,
            "git_commit": git_commit,
            "machine_name": machine_name,
        }

        t0 = time.perf_counter()
        try:
            proc = subprocess.run(
                cmd, capture_output=True, text=True, timeout=timeout + GRACE_SECONDS
            )
            rec["returncode"] = proc.returncode
            rec["stderr_tail"] = proc.stderr[-500:]
            rec["runner_status"] = "ok"
        except subprocess.TimeoutExpired:
            rec["returncode"] = None
            rec["runner_status"] = "killed"
        except OSError as exc:
            rec["returncode"] = None
            rec["runner_status"] = "crash"
            rec["stderr_tail"] = f"cannot start executable: {exc}"
        rec["wall_time_s"] = round(time.perf_counter() - t0, 4)

        result = None
        if os.path.exists(out_json):
            try:
                with open(out_json, encoding="utf-8") as f:
                    result = json.load(f)
            except (OSError, json.JSONDecodeError) as exc:
                rec["parse_error"] = str(exc)

        if result is None:
            if rec["runner_status"] == "ok":
                rec["runner_status"] = "crash"
            rec["status"] = "timeout" if rec["runner_status"] == "killed" else "error"
        else:
            raw_status = result.get("status", "error")
            if raw_status == "solved" and tv4_cli is not None:
                if paths_file is not None and paths_file.exists():
                    try:
                        audit = validate_with_tv4(
                            tv4_cli, map_path, scen_path, k, paths_file, result.get("soc")
                        )
                        rec["tv4_audit"] = audit
                        result["validity"] = "valid" if audit["valid"] else "invalid"
                        if not audit["valid"]:
                            result["status"] = "invalid"
                    except PathsFormatError as exc:
                        rec["tv4_audit"] = {
                            "source": "independent_tv4", "valid": False, "error": str(exc)
                        }
                        result["validity"] = "invalid"
                        result["status"] = "invalid"
                    except ValidatorInfraError as exc:
                        rec["tv4_audit"] = {
                            "source": "independent_tv4", "valid": None, "audit_error": str(exc)
                        }
                        result["validity"] = "unchecked"
                else:
                    rec["tv4_audit"] = {
                        "source": "independent_tv4", "valid": False, "error": "missing paths file"
                    }
                    result["validity"] = "invalid"
                    result["status"] = "invalid"
            rec["result"] = result
            rec["status_raw"] = raw_status
            rec["status"] = normalize_status(result)

        if paths_file is not None and not temp_paths and paths_file.exists():
            if keep_paths:
                rec["paths_file"] = str(paths_file)
            else:
                paths_file.unlink(missing_ok=True)

    rec["finished_utc"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    return rec


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--solvers", required=True, help="JSON list of {name, solver, w?, args?}")
    ap.add_argument("--exe", required=True, help="path to mapf_solver executable")
    ap.add_argument("--out", required=True, help="output .jsonl path (supports resume)")
    ap.add_argument("--maps-dir", required=True, help="directory containing *.map")
    ap.add_argument("--scen-dir", required=True, help="directory containing scen-random/, scen-even/")
    ap.add_argument("--paths-dir", help="optional directory to save --paths files")
    ap.add_argument("--discard-paths-after-audit", action="store_true",
                    help="delete saved .paths file right after TV4 validation to save disk space")
    ap.add_argument("--tv4-cli", help="path to TV4 independent validator tv4_cli")
    ap.add_argument("--timeout", type=float, default=60.0)
    ap.add_argument("--max-nodes", type=int, help="override --max-nodes passed to solver")
    ap.add_argument("--max-memory-mb", type=int, help="override --max-memory-mb passed to solver")
    ap.add_argument("--seeds", type=int, nargs="+", default=[0])
    ap.add_argument("--workers", type=int, default=1)
    ap.add_argument("--mode", choices=["throughput", "controlled"], default="throughput")
    ap.add_argument("--split", choices=["dev", "test"])
    ap.add_argument("--maps", nargs="+")
    ap.add_argument("--ks", type=int, nargs="+")
    ap.add_argument("--scen-ids", type=int, nargs="+", help="restrict to these scenario IDs")
    ap.add_argument("--only-solvers", nargs="+")
    ap.add_argument("--limit", type=int)
    ap.add_argument("--retry-failed", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args(argv)

    exe = resolve_exe(args.exe)
    if exe is None:
        print(f"Executable not found: {args.exe}", file=sys.stderr)
        return 2
    tv4_cli = None
    if args.tv4_cli:
        tv4_cli = resolve_exe(args.tv4_cli)
        if tv4_cli is None:
            print(f"tv4_cli not found: {args.tv4_cli}", file=sys.stderr)
            return 2

    with open(args.solvers, encoding="utf-8") as f:
        solvers = json.load(f)
    if args.only_solvers:
        solvers = [s for s in solvers if s["name"] in args.only_solvers]

    workers = 1 if args.mode == "controlled" else max(1, args.workers)
    instances = load_manifest(args.manifest, args.split, args.maps, args.ks, args.scen_ids)

    # Verify all referenced MovingAI files exist before launching any run.
    missing = []
    for inst in instances:
        m, t, sid = inst["map"], inst["scen_type"], inst["scen_id"]
        mp = os.path.join(args.maps_dir, f"{m}.map")
        sp = os.path.join(args.scen_dir, f"scen-{t}", f"{m}-{t}-{sid}.scen")
        if not os.path.isfile(mp):
            missing.append(mp)
        if not os.path.isfile(sp):
            missing.append(sp)
    if missing:
        uniq = sorted(set(missing))
        print(f"Missing {len(uniq)} MovingAI file(s), first 5: {uniq[:5]}", file=sys.stderr)
        return 2

    raw_runs = plan_runs(instances, solvers, args.seeds)
    runs: list[tuple[dict, dict, int]] = []
    seen_ids: set[str] = set()
    for r in raw_runs:
        rid = f"{r[0]['instance_id']}|{r[1]['name']}|{r[2]}"
        if rid not in seen_ids:
            seen_ids.add(rid)
            runs.append(r)
    done = load_done(args.out, args.retry_failed)
    todo = [r for r in runs if f"{r[0]['instance_id']}|{r[1]['name']}|{r[2]}" not in done]
    already = len(runs) - len(todo)
    if args.limit is not None:
        todo = todo[: args.limit]

    git_commit = detect_git_commit(Path(__file__).resolve().parent.parent)
    machine_name = platform.node()
    print(
        f"{len(instances)} instances x {len(solvers)} solvers x {len(args.seeds)} seed(s) = {len(runs)} unique runs; "
        f"done={already}, todo={len(todo)} (mode={args.mode}, workers={workers}, "
        f"tv4_audit={bool(tv4_cli)}, commit={git_commit})",
        flush=True,
    )
    if args.dry_run or not todo:
        return 0

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    keep_paths = not args.discard_paths_after_audit
    lock = threading.Lock()
    counts: dict[str, int] = {}
    t_batch = time.perf_counter()

    with open(args.out, "a", encoding="utf-8") as out, ThreadPoolExecutor(max_workers=workers) as pool:
        futs = [
            pool.submit(
                run_one, exe, inst, s, seed, args.timeout, args.maps_dir, args.scen_dir,
                args.paths_dir, keep_paths, tv4_cli, args.max_nodes, args.max_memory_mb,
                git_commit, machine_name,
            )
            for inst, s, seed in todo
        ]
        for idx, fut in enumerate(as_completed(futs), start=1):
            rec = fut.result()
            rec["workers"] = workers
            rec["mode"] = args.mode
            with lock:
                out.write(json.dumps(rec, ensure_ascii=False) + "\n")
                out.flush()
                counts[rec["status"]] = counts.get(rec["status"], 0) + 1
            if idx % 10 == 0 or idx == len(futs):
                elapsed = time.perf_counter() - t_batch
                print(f"  [{elapsed:6.1f}s] {idx}/{len(futs)} {counts}", flush=True)
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
