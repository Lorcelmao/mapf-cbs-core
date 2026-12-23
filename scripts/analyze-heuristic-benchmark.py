"""Summarise a CG/WDG benchmark pass and cross-check it against the conflict-policy results.

Usage:
  python scripts/analyze-heuristic-benchmark.py results/cg-wdg/mode_a.jsonl results/cg-wdg/policies_mode_a.jsonl
"""
import collections, json, statistics as st, sys

V = ["cbs-cardinal", "cbs-cardinal-cg", "cbs-cardinal-wdg"]

def load(path):
    last = {}
    for line in open(path, encoding="utf-8"):
        r = json.loads(line)
        last[r["run_id"]] = r          # a retry supersedes the earlier record
    return {(r["instance_id"], r["solver_name"]): r for r in last.values()}

new, old = load(sys.argv[1]), load(sys.argv[2])
res = lambda r: r.get("result") or {}
ok = lambda r: r is not None and r["status"] == "solved"
inst = sorted({i for i, _ in new if all((i, v) in new for v in V)})
info = {i: new[i, V[0]] for i in inst}
print("records", len(new), "complete instances", len(inst))
print("commit", {r["git_commit"] for r in new.values()}, "workers", {r["workers"] for r in new.values()})
for v in V:
    print(" ", v, dict(collections.Counter(new[i, v]["status"] for i in inst)),
          "runner", dict(collections.Counter(new[i, v]["runner_status"] for i in inst)))

bad = []
for (i, v), r in new.items():
    a = r.get("tv4_audit") or {}
    if ok(r) and not (a.get("valid") and a.get("reported_cost_matches") and a.get("soc") == res(r)["soc"]):
        bad.append(("audit", i, v))
    if res(r).get("lb_certified") and ok(r) and res(r)["lb_certified"] != res(r)["soc"]:
        bad.append(("lb", i, v))
for i in inst:
    opt = {res(r)["soc"] for r in [new[i, v] for v in V] + [r for (j, _), r in old.items() if j == i] if ok(r)}
    if len(opt) > 1: bad.append(("soc", i, opt))
    for v in V:
        lb = res(new[i, v]).get("lb_certified")
        if opt and lb is not None and lb > min(opt): bad.append(("lb>opt", i, v))
print("integrity problems", len(bad), bad[:5])

d = [i for i in inst if ok(new[i, V[0]]) and ok(old.get((i, V[0])))]
print("plain vs old: both solved", len(d), "node differences",
      sum(res(new[i, V[0]])["hl_expanded"] != res(old[i, V[0]])["hl_expanded"] for i in d),
      "| solved now only", sum(ok(new[i, V[0]]) and not ok(old.get((i, V[0]))) for i in inst),
      "| solved old only", sum(ok(old.get((i, V[0]))) and not ok(new[i, V[0]]) for i in inst))

def row(name, group):
    print(f"\n== {name} ({len(group)} instances)")
    common = [i for i in group if all(ok(new[i, v]) for v in V)]
    hard = [i for i in common if res(new[i, V[0]])["hl_expanded"] >= 100]
    for v in V:
        s = sum(ok(new[i, v]) for i in group)
        out = f"  {v:17s} solved {s:3d} ({100*s/len(group):.1f}%)"
        for tag, c in (("common", common), ("hard", hard)):
            if c:
                n = [res(new[i, v])["hl_expanded"] for i in c]; t = [res(new[i, v])["runtime_s"] for i in c]
                h = sum(res(new[i, v]).get("runtime_heuristic_s", 0) for i in c)
                out += f" | {tag} {len(c)}: nodes {sum(n)} med {st.median(n):g}, time {sum(t):.1f}s med {st.median(t):.4f}, h {h:.1f}s"
        print(out)
    for a, b in ((V[0], V[1]), (V[0], V[2]), (V[1], V[2])):
        g = sum(ok(new[i, b]) and not ok(new[i, a]) for i in group); l = sum(ok(new[i, a]) and not ok(new[i, b]) for i in group)
        rn = [(res(new[i, a])["hl_expanded"] + 1) / (res(new[i, b])["hl_expanded"] + 1) for i in hard]
        rt = [res(new[i, a])["runtime_s"] / res(new[i, b])["runtime_s"] for i in hard]
        print(f"  {b} vs {a}: +{g} -{l}" + (f" | hard: geo node ratio {st.geometric_mean(rn):.2f}, geo time ratio {st.geometric_mean(rt):.2f}, slower {sum(x < 1 for x in rt)}/{len(rt)}" if hard else ""))

if inst:
    row("ALL", inst)
    for m in sorted({info[i]["map"] for i in inst}):
        row(m, [i for i in inst if info[i]["map"] == m])
    print("\nsolved by map and k (plain/CG/WDG of total)")
    for m, k in sorted({(info[i]["map"], info[i]["k"]) for i in inst}):
        g = [i for i in inst if (info[i]["map"], info[i]["k"]) == (m, k)]
        print(f"  {m} k={k}: " + "/".join(str(sum(ok(new[i, v]) for i in g)) for v in V) + f" of {len(g)}")
