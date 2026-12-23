"""Repeat the sequential timings with the solver pinned to the performance cores.

Usage: python scripts/measure-heuristic-runtime.py <mode_b.jsonl> <out.jsonl> <rounds> [max instances]
Windows only. Run it from a directory that holds mapf_solver.exe and movingai/, because the
recorded commands use those relative paths.
Runs the instances every variant solved in the sequential pass, one process at a time.
Each round visits all instances; the variant order rotates per round. Resumes from <out.jsonl>.
"""
import ctypes, json, os, subprocess, sys, tempfile, time
from ctypes import wintypes

P_CORES = 0xFFF       # logical CPUs 0-11 of the i7-12700H; child processes inherit this mask
V = ["cbs-cardinal", "cbs-cardinal-cg", "cbs-cardinal-wdg"]

src, out, rounds = sys.argv[1], sys.argv[2], int(sys.argv[3])
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.GetCurrentProcess.restype = wintypes.HANDLE
k32.SetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.c_size_t]
if not k32.SetProcessAffinityMask(k32.GetCurrentProcess(), P_CORES):
    sys.exit(f"cannot set affinity: {ctypes.get_last_error()}")

rec = {(r["instance_id"], r["solver_name"]): r for r in map(json.loads, open(src, encoding="utf-8"))}
inst = [i for i in dict.fromkeys(i for i, _ in rec) if all(rec[i, v]["status"] == "solved" for v in V)]
if len(sys.argv) > 4:
    inst = inst[:int(sys.argv[4])]
done = set()
if os.path.exists(out):
    done = {(r["round"], r["instance_id"], r["solver_name"]) for r in map(json.loads, open(out, encoding="utf-8"))}
start = time.time()
with open(out, "a", encoding="utf-8") as f, tempfile.TemporaryDirectory(prefix="mapf_timing_") as td:
    for n in range(rounds):
        for i in inst:
            for v in V[n % 3:] + V[:n % 3]:
                if (n, i, v) in done:
                    continue
                cmd = list(rec[i, v]["cmd"])
                cmd[0] = os.path.abspath(cmd[0])
                for flag, name in (("--output", "result.json"), ("--paths", "result.paths")):
                    cmd[cmd.index(flag) + 1] = os.path.join(td, name)
                p = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
                if p.returncode:
                    sys.exit(f"{i} {v}: exit {p.returncode} {p.stderr[-300:]}")
                x = json.load(open(cmd[cmd.index("--output") + 1], encoding="utf-8"))
                ref = rec[i, v]["result"]
                if (x["status"], x["soc"], x["hl_expanded"]) != (ref["status"], ref["soc"], ref["hl_expanded"]):
                    sys.exit(f"{i} {v}: result differs from the sequential pass")
                f.write(json.dumps({"round": n, "instance_id": i, "solver_name": v, "map": rec[i, v]["map"],
                                    "k": rec[i, v]["k"], "affinity": hex(P_CORES), "result": x}) + "\n")
                f.flush()
        print(f"round {n + 1}/{rounds} done after {time.time() - start:.0f} s, {len(inst)} instances", flush=True)
