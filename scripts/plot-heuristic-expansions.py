"""Scatter plot of CT expansions with and without CG/WDG.

Usage: python scripts/plot-heuristic-expansions.py results/cg-wdg/mode_a.jsonl <out dir>
"""
import json, sys
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
A = {(r['instance_id'], r['solver_name']): r for r in map(json.loads, open(sys.argv[1], encoding='utf-8'))}
V = ['cbs-cardinal', 'cbs-cardinal-cg', 'cbs-cardinal-wdg']
maps = [('random-32-32-20', 'Random'), ('maze-32-32-2', 'Maze'), ('warehouse-10-20-10-2-1', 'Warehouse')]
sty = [(V[1], 'CG', '#B87900', 'o'), (V[2], 'WDG', '#6A3D9A', '^')]
plt.rcParams.update({'font.size': 9, 'axes.titlesize': 10, 'pdf.fonttype': 42, 'axes.spines.top': False, 'axes.spines.right': False, 'axes.edgecolor': '#444', 'axes.linewidth': .7})
f, ax = plt.subplots(1, 3, figsize=(6.9, 2.75), sharex=True, sharey=True)
n = lambda i, v: max(1, A[i, v]['result']['hl_expanded'])
for a, (m, t) in zip(ax, maps):
    c = [i for i, v in A if v == V[0] and A[i, v]['map'] == m and all(A[i, w]['status'] == 'solved' for w in V)]
    a.plot([1, 3e5], [1, 3e5], color='#666', lw=.9, ls='--', zorder=1)
    for v, lab, col, mk in sty:
        a.scatter([n(i, V[0]) for i in c], [n(i, v) for i in c], s=24, marker=mk, color=col, alpha=.75, edgecolors='white', linewidths=.4, label=lab, zorder=3)
    a.set(xscale='log', yscale='log', xlim=(.8, 3e5), ylim=(.8, 3e5), title=f'{t} ({len(c)} instances)', xlabel='CT expansions, plain CBS')
    a.set_xticks([1, 10, 100, 1000, 10000, 100000]); a.set_yticks([1, 10, 100, 1000, 10000, 100000]); a.minorticks_off()
    a.grid(color='#e2e2e2', lw=.5); a.set_axisbelow(True)
    print(t, len(c), max(n(i, V[0]) for i in c))
ax[0].set_ylabel('CT expansions with heuristic')
f.tight_layout(rect=(0, .08, 1, 1))
h, l = ax[0].get_legend_handles_labels(); f.legend(h, l, loc='lower center', ncol=2, frameon=False)
f.savefig(sys.argv[2] + '/tv1_heuristic.pdf'); f.savefig(sys.argv[2] + '/tv1_heuristic.png', dpi=170)
