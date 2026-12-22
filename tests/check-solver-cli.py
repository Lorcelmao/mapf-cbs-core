"""End-to-end check of the mapf_solver command line.

Runs the executable the way the benchmark runner does and verifies the
contract the runner relies on: exit codes, and a result file that is valid
JSON with the documented keys.

Usage: check-solver-cli.py <mapf_solver executable> <tests/data directory>
"""

import json
import subprocess
import sys
import tempfile
from pathlib import Path

EXPECTED_KEYS = [
    "schema_version", "map", "scen", "agents", "solver", "w", "conflict_policy",
    "seed", "timeout_s", "status", "error", "validity", "soc", "makespan",
    "lb_independent", "lb_frontier", "lb_certified", "lb_source",
    "frontier_consistent", "hl_expanded", "hl_generated", "ll_calls",
    "ll_expanded", "ll_generated", "runtime_s", "runtime_lowlevel_s",
    "runtime_detect_s", "peak_memory_bytes", "compiler", "build_type",
]
STATUSES = {"solved", "timeout", "no_solution", "resource_limit", "error", "invalid"}

failures = []


def check(condition, message):
    if not condition:
        failures.append(message)


def run(solver, *args):
    return subprocess.run([solver, *args], capture_output=True, text=True, timeout=120)


def main():
    solver, data = sys.argv[1], Path(sys.argv[2])
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        # A normal CBS run solves tiny.scen, writes a complete JSON result and paths file.
        out = tmp / "tiny.json"
        paths_file = tmp / "tiny.paths"
        done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                   "--agents", "3", "--solver", "cbs", "--timeout", "5", "--output", str(out),
                   "--paths", str(paths_file))
        check(done.returncode == 0, f"normal run: exit code {done.returncode}, expected 0")
        check(out.exists(), "normal run: no result file")
        tiny_soc = None
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(list(result.keys()) == EXPECTED_KEYS, f"normal run: keys are {list(result.keys())}")
            check(result.get("schema_version") == 1, "normal run: schema_version is not 1")
            check(result.get("agents") == 3, "normal run: agents is not 3")
            check(result.get("status") == "solved", f"normal run: status {result.get('status')!r}, expected 'solved'")
            check(result.get("map") == str(data / "tiny.map"), "normal run: map path changed")
            # Shortest paths of the three agents in tiny.scen are 4, 5 and 3.
            check(result.get("lb_independent") == 12,
                  f"normal run: lb_independent is {result.get('lb_independent')}, expected 12")
            check(isinstance(result.get("peak_memory_bytes"), int) and result["peak_memory_bytes"] > 0,
                  "normal run: peak_memory_bytes is not a positive integer")
            tiny_soc = result.get("soc")
            check(isinstance(tiny_soc, int) and tiny_soc >= 12,
                  f"normal run: expected integer soc >= 12, got {tiny_soc!r}")
            check(result.get("lb_certified") == tiny_soc and result.get("lb_source") == "optimal",
                  "normal run: optimal lower bound fields mismatch")
            check(result.get("ll_calls") == 3 + 2 * (result.get("hl_expanded", 0) - 1),
                  "normal run: ll_calls invariant violated")
            check(result.get("runtime_s", 99.0) < 5.0, "normal run: runtime_s >= timeout_s")
        check(paths_file.exists(), "normal run: --paths file was not written")
        if paths_file.exists():
            plines = [ln.strip() for ln in paths_file.read_text(encoding="utf-8").splitlines() if ln.strip()]
            check(len(plines) == 4 and plines[0] == "agents 3",
                  f"normal run: unexpected paths header/lines: {plines[:2]!r}")

        # Earliest and cardinal policies produce the exact same optimal SOC.
        for pol in ("earliest", "cardinal"):
            p_out = tmp / f"tiny_{pol}.json"
            done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                       "--agents", "3", "--solver", "cbs", "--conflict", pol, "--timeout", "5",
                       "--output", str(p_out))
            check(done.returncode == 0, f"{pol} run: exit code {done.returncode}")
            if p_out.exists():
                pres = json.loads(p_out.read_text(encoding="utf-8"))
                check(pres.get("status") == "solved" and pres.get("soc") == tiny_soc,
                      f"{pol} run: expected solved with soc {tiny_soc}, got {pres.get('status')}/{pres.get('soc')}")

        # High-level heuristics keep the optimal SOC and add their own output fields.
        for heuristic in ("cg", "wdg"):
            out = tmp / f"tiny_{heuristic}.json"
            done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                       "--agents", "3", "--solver", "cbs", "--conflict", "cardinal",
                       "--heuristic", heuristic, "--timeout", "5", "--output", str(out))
            check(done.returncode == 0, f"{heuristic} run: exit code {done.returncode}")
            if out.exists():
                result = json.loads(out.read_text(encoding="utf-8"))
                check(result.get("status") == "solved" and result.get("soc") == tiny_soc,
                      f"{heuristic} run: expected solved with soc {tiny_soc}, got {result.get('status')}/{result.get('soc')}")
                check(result.get("hl_heuristic") == heuristic and result.get("hl_heuristic_evals", 0) >= 1,
                      f"{heuristic} run: heuristic fields missing from the output")

        # CBS rejects w > 1; ECBS remains unavailable in standalone builds.
        out = tmp / "cbs_w.json"
        done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                   "--agents", "2", "--solver", "cbs", "--w", "1.1", "--output", str(out))
        check(done.returncode == 0, f"cbs w>1: exit code {done.returncode}")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "error", f"cbs w>1: expected error, got {result.get('status')!r}")

        out = tmp / "ecbs.json"
        done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                   "--agents", "3", "--solver", "ecbs", "--output", str(out))
        check(done.returncode == 0, f"ecbs run: exit code {done.returncode}")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "error" and result.get("lb_independent") == 12,
                  f"ecbs run: unexpected result {result.get('status')}/{result.get('lb_independent')}")

        # Closed 1x2 swap corridor exercises timeout and resource_limit (--max-nodes).
        swap_map = tmp / "swap.map"
        swap_scen = tmp / "swap.scen"
        swap_map.write_text("type octile\nheight 1\nwidth 2\nmap\n..\n", encoding="utf-8")
        swap_scen.write_text(
            "version 1\n0\tswap.map\t2\t1\t0\t0\t1\t0\t1.0\n0\tswap.map\t2\t1\t1\t0\t0\t0\t1.0\n",
            encoding="utf-8",
        )
        out = tmp / "swap_to.json"
        done = run(solver, "--map", str(swap_map), "--scen", str(swap_scen), "--agents", "2",
                   "--solver", "cbs", "--timeout", "0.1", "--max-nodes", "0", "--output", str(out))
        check(done.returncode == 0, f"swap timeout: exit code {done.returncode}")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "timeout" and result.get("frontier_consistent") is True,
                  f"swap timeout: unexpected {result.get('status')}/{result.get('frontier_consistent')}")

        out = tmp / "swap_cap.json"
        done = run(solver, "--map", str(swap_map), "--scen", str(swap_scen), "--agents", "2",
                   "--solver", "cbs", "--timeout", "5", "--max-nodes", "3", "--output", str(out))
        check(done.returncode == 0, f"swap cap: exit code {done.returncode}")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "resource_limit" and result.get("frontier_consistent") is True,
                  f"swap cap: unexpected {result.get('status')}/{result.get('frontier_consistent')}")

        # An agent that cannot reach its goal is reported as no_solution.
        out = tmp / "walled.json"
        done = run(solver, "--map", str(data / "walled.map"), "--scen", str(data / "walled.scen"),
                   "--agents", "1", "--solver", "cbs", "--output", str(out))
        check(done.returncode == 0, f"walled run: exit code {done.returncode}, expected 0")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "no_solution", f"walled run: status {result.get('status')!r}")
            check("cannot reach its goal" in result.get("error", ""), "walled run: error text missing")
        else:
            check(False, "walled run: no result file")

        # An unreadable map still produces a result file, with exit code 1.
        out = tmp / "missing.json"
        done = run(solver, "--map", str(data / "no_such.map"), "--scen", str(data / "tiny.scen"),
                   "--agents", "1", "--solver", "cbs", "--output", str(out))
        check(done.returncode == 1, f"missing map: exit code {done.returncode}, expected 1")
        if out.exists():
            result = json.loads(out.read_text(encoding="utf-8"))
            check(result.get("status") == "error", f"missing map: status {result.get('status')!r}")
            check("cannot open map file" in result.get("error", ""), "missing map: error text missing")
        else:
            check(False, "missing map: no result file")

        # A command-line error exits with 2, explains itself and writes nothing.
        out = tmp / "usage.json"
        done = run(solver, "--map", "a.map", "--bogus", "1", "--output", str(out))
        check(done.returncode == 2, f"bad option: exit code {done.returncode}, expected 2")
        check("unknown option '--bogus'" in done.stderr, "bad option: message missing on stderr")
        check(not out.exists(), "bad option: a result file was written")

        # --help prints the usage text and exits with 0.
        done = run(solver, "--help")
        check(done.returncode == 0, f"help: exit code {done.returncode}, expected 0")
        check(done.stdout.startswith("Usage: mapf_solver"), "help: usage text missing on stdout")

        # An unwritable result path exits with 3.
        done = run(solver, "--map", str(data / "tiny.map"), "--scen", str(data / "tiny.scen"),
                   "--agents", "1", "--solver", "cbs", "--output", str(tmp / "no_such_dir" / "r.json"))
        check(done.returncode == 3, f"unwritable output: exit code {done.returncode}, expected 3")

    for message in failures:
        print("FAIL:", message)
    print(f"{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
