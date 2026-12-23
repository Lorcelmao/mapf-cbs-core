"""Print every CG/WDG number used in the report.

Usage: python scripts/print-heuristic-report-numbers.py results/cg-wdg
"""
import collections as C, json, os, statistics as st, sys
from scipy.stats import wilcoxon
V = ["cbs-cardinal", "cbs-cardinal-cg", "cbs-cardinal-wdg"]
L = lambda p: {(r["instance_id"], r["solver_name"]): r for r in map(json.loads, open(p, encoding="utf-8"))}
A, B, OLD = (L(os.path.join(sys.argv[1], f)) for f in ("mode_a.jsonl", "mode_b.jsonl", "policies_mode_b.jsonl"))
ok = lambda d, i, v: d[i, v]["status"] == "solved"
n = lambda i, v: A[i, v]["result"]["hl_expanded"]
ids = list(dict.fromkeys(i for i, _ in A)); meta = {i: A[i, V[0]] for i in ids}
maps = ["random-32-32-20", "maze-32-32-2", "warehouse-10-20-10-2-1"]
print("-- solved / 25 and median nodes on instances all three solve")
for m in maps:
    for k in sorted({meta[i]["k"] for i in ids if meta[i]["map"] == m}):
        g = [i for i in ids if (meta[i]["map"], meta[i]["k"]) == (m, k)]; c = [i for i in g if all(ok(A, i, v) for v in V)]
        print(m[:6], k, [sum(ok(A, i, v) for i in g) for v in V], len(c), [st.median(n(i, v) for i in c) for v in V])
com = [i for i in ids if all(ok(A, i, v) for v in V)]
print("-- node totals"); 
for name in ["all"] + maps:
    c = [i for i in com if name in ("all", meta[i]["map"])]; s = [sum(n(i, v) for i in c) for v in V]
    print(name[:6], len(c), s, [round(100 * (1 - x / s[0]), 1) for x in s[1:]])
print("-- per instance fewer/equal/more nodes than plain")
for v in V[1:]:
    for lab, c in (("all", com), ("plain>=100", [i for i in com if n(i, V[0]) >= 100]), ("plain<100", [i for i in com if n(i, V[0]) < 100])):
        r = [n(i, V[0]) / max(1, n(i, v)) for i in c if n(i, V[0]) > 0]
        print(v[13:], lab, len(c), [sum(n(i, v) < n(i, V[0]) for i in c), sum(n(i, v) == n(i, V[0]) for i in c), sum(n(i, v) > n(i, V[0]) for i in c)], "median ratio %.2f, >=10x %d, worst %.2f" % (st.median(r), sum(x >= 10 for x in r), min(r)))
print("-- scenario level, number of solved agent counts")
sc = C.defaultdict(lambda: [0, 0, 0])
for i in ids:
    for j, v in enumerate(V): sc[meta[i]["map"], meta[i]["scen_id"]][j] += ok(A, i, v)
for a, b in ((0, 1), (0, 2), (1, 2)):
    d = [x[b] - x[a] for x in sc.values()]
    print(V[b][13:], "vs", V[a][13:] or "plain", C.Counter(d), "wilcoxon p", wilcoxon(d).pvalue)
print("-- all three time out: lower bound")
to = [i for i in ids if not any(ok(A, i, v) for v in V)]
lb = lambda i, v: A[i, v]["result"]["lb_certified"]
for v in V[1:]:
    d = [lb(i, v) - lb(i, V[0]) for i in to]
    print(v[13:], len(to), "higher/equal/lower", [sum(x > 0 for x in d), sum(x == 0 for x in d), sum(x < 0 for x in d)], "median", st.median(d), "max", max(d))
print("-- peak RAM MiB", {v: {m[:6]: round(max(r["result"]["peak_memory_bytes"] for (i, s), r in A.items() if s == v and r["map"] == m) / 2**20, 1) for m in maps} for v in V})
print("-- heuristic: evals, pair searches", {v: (sum(A[i, v]["result"].get("hl_heuristic_evals", 0) for i in com), sum(A[i, v]["result"].get("hl_pair_searches", 0) for i in com)) for v in V[1:]})
print("-- old single timing / pinned median")
t = C.defaultdict(list)
for r in map(json.loads, open(os.path.join(sys.argv[1], "timing-pcore.jsonl"), encoding="utf-8")): t[r["instance_id"], r["solver_name"]].append(r["result"]["runtime_s"])
q = sorted(((OLD[i, V[0]]["result"]["runtime_s"] / st.median(x), i) for (i, v), x in t.items() if v == V[0] and (i, v) in OLD and OLD[i, v]["status"] == "solved" and st.median(x) >= .05), reverse=True)
print(len(q), [(round(a, 2), i) for a, i in q[:4]], round(q[-1][0], 2), "median", round(st.median(a for a, _ in q), 3))
print("-- WDG reduces nodes at least 10x, by map", C.Counter(meta[i]["map"][:6] for i in com if n(i, V[0]) >= 10 * n(i, V[2])), "CG", C.Counter(meta[i]["map"][:6] for i in com if n(i, V[0]) >= 10 * n(i, V[1])))
print("-- all three time out: generated nodes, median", [st.median(A[i, v]["result"]["hl_generated"] for i in to) for v in V])
print("-- gained over plain by map", {v[13:]: C.Counter(meta[i]["map"][:6] for i in ids if ok(A, i, v) and not ok(A, i, V[0])) for v in V[1:]}, "lost", sum(ok(A, i, V[0]) and not (ok(A, i, V[1]) and ok(A, i, V[2])) for i in ids), "CG solved, WDG not", sum(ok(A, i, V[1]) and not ok(A, i, V[2]) for i in ids))
m = {k: st.median(x) for k, x in t.items()}; big = "warehouse-10-20-10-2-1-random-3-k70"
tt = sorted({i for i, _ in m})
print("-- pinned totals without", big, {g[:6]: [round(sum(m[i, v] for i in tt if i != big and g in ("all", meta[i]["map"])), 2) for v in V] for g in ["all", maps[2]]}, "itself", [round(m[big, v], 2) for v in V])
easy = [i for i in tt if n(i, V[0]) < 100]; print("-- pinned, plain < 100 nodes", len(easy), "median ms", [round(1000 * st.median(m[i, v] for i in easy), 1) for v in V], "max extra WDG ms", round(1000 * max(m[i, V[2]] - m[i, V[0]] for i in easy), 1))
print("-- sign test", {k: 2 * .5 ** k for k in (9, 5, 4)})
