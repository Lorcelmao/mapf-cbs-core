"""Summarise measure-heuristic-runtime.py output: median of the rounds per instance, then totals per map.

Usage: python scripts/summarize-heuristic-runtime.py results/cg-wdg/timing-pcore.jsonl
"""
import collections, json, statistics as st, sys

V = ["cbs-cardinal", "cbs-cardinal-cg", "cbs-cardinal-wdg"]
t, h, node, mp = collections.defaultdict(list), collections.defaultdict(list), {}, {}
for r in map(json.loads, open(sys.argv[1], encoding="utf-8")):
    k = r["instance_id"], r["solver_name"]
    t[k].append(r["result"]["runtime_s"])
    h[k].append(r["result"].get("runtime_heuristic_s", 0))
    node[k] = r["result"]["hl_expanded"]
    mp[k[0]] = r["map"]
rounds = min(map(len, t.values()))
m = {k: st.median(x) for k, x in t.items()}
mh = {k: st.median(x) for k, x in h.items()}
big = [max(x) / min(x) for k, x in t.items() if m[k] >= 0.05]
print(f"instances {len(mp)}, rounds {rounds}; max/min per case with median >= 0.05 s: n {len(big)}, "
      f"median {st.median(big):.3f}, worst {max(big):.3f}, above 1.2: {sum(x > 1.2 for x in big)}")
for name in ["ALL"] + sorted(set(mp.values())):
    g = [i for i in mp if name in ("ALL", mp[i])]
    hard = [i for i in g if node[i, V[0]] >= 100]
    print(f"== {name}: {len(g)} instances, {len(hard)} with >= 100 plain nodes")
    for v in V:
        per = " ".join(f"{sum(t[i, v][n] for i in g):.2f}" for n in range(rounds))
        line = (f"  {v:17s} total {sum(m[i, v] for i in g):7.2f} s (rounds {per}), median {st.median(m[i, v] for i in g):.4f}, "
                f"heuristic {sum(mh[i, v] for i in g):.2f} s, nodes {sum(node[i, v] for i in g)}")
        if hard:
            line += (f", hard: geo speedup {st.geometric_mean(m[i, V[0]] / m[i, v] for i in hard):.2f}, "
                     f"slower {sum(m[i, v] > m[i, V[0]] for i in hard)}/{len(hard)}")
        print(line)
print("largest cases (plain/CG/WDG s):")
for i in sorted(mp, key=lambda i: -max(m[i, v] for v in V))[:6]:
    print("  ", i, " / ".join(f"{m[i, v]:.2f}" for v in V))
