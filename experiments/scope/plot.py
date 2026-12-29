"""data/*.npz を図にする: plot.py data 出力先"""
import sys, numpy as np, matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
D, O = sys.argv[1:3]; C = ['#257de0', '#f47230', '#00b894']; INK = '#191919'; SUB = '#666666'; NAMES = ['A 相 (CH1)', 'B 相 (CH2)', 'C 相 (CH3)']
plt.rcParams.update({'font.family': 'Hiragino Sans', 'font.size': 12, 'axes.spines.top': False, 'axes.spines.right': False, 'axes.edgecolor': '#c3c2b7', 'axes.grid': True, 'grid.color': '#e8e7e1', 'grid.linewidth': .8, 'text.color': INK, 'axes.labelcolor': SUB, 'xtick.color': SUB, 'ytick.color': SUB, 'figure.facecolor': '#ffffff', 'axes.facecolor': '#ffffff', 'axes.unicode_minus': False, 'axes.titlelocation': 'left', 'axes.titlesize': 14})
def raw(n):
    z = np.load(f'{D}/{n}.npz'); return z['t0'] + np.arange(z['mv'].shape[1]) * z['dt'], z['mv'] / 1000.
def mean(n, periods=1):
    """PWM の周期で平均して 12 V の切りかえを消し、3 相の平均 (中点) を引く"""
    t, v = raw(n); dt = t[1] - t[0]; w = int(round(50e-6 * periods / dt)); c = np.cumsum(np.pad(v, ((0, 0), (1, 0))), 1); a = (c[:, w:] - c[:, :-w]) / w
    s = max(1, w // (8 * periods)); a = a[:, ::s]; return (t[:-w + 1 or None][:c.shape[1] - w] + w * dt / 2)[::s][:a.shape[1]], a - a.mean(0)
def legend(f, y=.945): f.legend([plt.Line2D([], [], color=c, lw=3) for c in C], NAMES, loc='upper left', bbox_to_anchor=(.055, y), ncol=3, frameon=False)
def lines(ax, t, v, scale=1e3, lw=1.6):
    for i in range(3): ax.plot(t * scale, v[i], color=C[i], lw=lw)
def save(f, n, title, top=.88): f.suptitle(title, x=.06, y=.985, ha='left', fontsize=18, weight='bold'); f.subplots_adjust(left=.075, right=.975, top=top, bottom=.085); f.savefig(f'{O}/{n}.png', dpi=110); plt.close(f)

f, ax = plt.subplots(3, 2, figsize=(14, 8), sharex=True, sharey=True)
for j, (n, ti) in enumerate([('zero_pwm', '力ゼロ: 3 本とも半分ずつ'), ('spin3_pwm', '回転中 (3 回転/秒): 幅が相ごとに違う')]):
    t, v = raw(n); k = abs(t) < 80e-6
    for i in range(3):
        a = ax[i, j]; a.plot(t[k] * 1e6, v[i][k], color=C[i], lw=1.4); m = int(round(50e-6 / (t[1] - t[0]))); on = (v[i][:len(t) // m * m] > 6).mean() * 100
        a.text(.995, 1.02, f'オンの割合 {on:.1f} %', transform=a.transAxes, ha='right', va='bottom', color=SUB); a.set_ylim(-2, 14.5); a.set_yticks([0, 6, 12])
        if j == 0: a.set_ylabel(NAMES[i] + '  V')
    ax[0, j].set_title(ti, pad=24); ax[2, j].set_xlabel('時間 (µs)')
save(f, '1_pwm', 'モーター端子の生の波形 (20 kHz の PWM)', .85); 

f, ax = plt.subplots(1, 2, figsize=(14, 5.6), sharey=True)
for a, n, ti in zip(ax, ('rise', 'fall'), ('オフ → オン', 'オン → オフ')):
    t, v = raw(n); k = abs(t) < 700e-9; lines(a, t[k], v[:, k], 1e9, 2); a.set_title(ti); a.set_xlabel('時間 (ns)、0 は A 相が 6 V を横切る瞬間')
ax[0].set_ylabel('端子の電圧 (V)'); legend(f, .93); save(f, '2_edge', 'スイッチの瞬間 (力ゼロ)', .8)

f, ax = plt.subplots(3, 1, figsize=(14, 9.5), sharex=True, sharey=True)
for a, n, r in zip(ax, ('spin1', 'spin3', 'spin6'), (1, 3, 6)):
    t, v = mean(n, 4); lines(a, t, v); a.set_title(f'{r} 回転/秒'); a.set_ylabel('V')
ax[2].set_xlim(-75, 75); ax[2].set_xlabel('時間 (ms)'); legend(f, .955); save(f, '3_spin', 'PWM を平均すると出てくる三相の波', .87)

f, ax = plt.subplots(4, 1, figsize=(14, 12.5))
for a, n, ti, w, p in zip(ax, ('reverse', 'clicks', 'push', 'pulse'), ('正転 → 逆転 (3 回転/秒)。0 ms ごろに命令', '1 周 24 個のクリックをこえながら回す', 'クリックの谷で 60 ms だけ押す', 'コツンと 1 回 (6 ms のパルス)'), (190, 190, 150, 40), (4, 4, 4, 1)):
    t, v = mean(n, p); lines(a, t, v); a.set_title(ti); a.set_ylabel('V'); a.set_xlim(-w if n != 'pulse' else -10, w)
ax[3].set_xlabel('時間 (ms)'); f.subplots_adjust(hspace=.42); legend(f, .96); save(f, '4_events', 'いろいろな動き (PWM を平均した電圧)', .9)

f, a = plt.subplots(figsize=(14, 5.6)); t, v = mean('sound'); lines(a, t, v); a.set_xlim(-8, 8); a.set_xlabel('時間 (ms)'); a.set_ylabel('V'); legend(f, .93); save(f, '5_sound', '440 Hz の音を鳴らしているとき (PWM を平均した電圧)', .82)
