"""A 相の電圧と電流を並べた図: plot_current.py data/current 出力.png"""
import sys, numpy as np, matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
from current import load, current, phase_volts
plt.rcParams.update({'font.family': 'Hiragino Sans', 'font.size': 12, 'axes.spines.top': False, 'axes.spines.right': False, 'axes.edgecolor': '#c3c2b7', 'axes.grid': True, 'grid.color': '#e8e7e1', 'grid.linewidth': .8, 'text.color': '#191919', 'axes.labelcolor': '#666666', 'xtick.color': '#666666', 'ytick.color': '#666666', 'axes.unicode_minus': False, 'axes.titlelocation': 'left', 'axes.titlesize': 14})
S = [('spin6', '6 回転/秒で回す', (-50, 50), 9), ('clicks', 'クリックをこえながら回す', (-100, 100), 9), ('pulse', 'コツンと 1 回', (10, 40), 1), ('sound', '440 Hz の音', (-6, 6), 1)]
f, ax = plt.subplots(4, 2, figsize=(15, 13))
for a, (n, ti, x, sm) in zip(ax, S):
    t, v = load(f'{sys.argv[1]}/{n}.npz'); T, I = current(t, v); tv, u = phase_volts(t, v); q = max(1, len(tv) // 20000)
    if sm > 1: I = np.convolve(I, np.ones(sm) / sm, 'same')
    a[0].plot(tv[::q] * 1e3, u[::q], color='#257de0', lw=1.6); a[1].plot(T * 1e3, I, color='#f47230', lw=1.6)
    a[0].set_title(ti + ' — A 相の電圧 (V)'); a[1].set_title('A 相の電流 (A)'); a[0].set_ylim(-5, 5); a[1].set_ylim(-.45, .45)
    for b in a: b.set_xlim(*x); b.set_xlabel('時間 (ms)')
f.suptitle('電圧と電流 (PWM 1 周期ごと、縦軸は全部同じ)', x=.05, y=.985, ha='left', fontsize=18, weight='bold'); f.tight_layout(rect=(0.01, 0, 1, .97)); f.savefig(sys.argv[2], dpi=100)
