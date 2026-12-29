"""音の波形から、デッドタイムによる電圧のずれを求める: u = 正弦波 + g(iA) - 3相の平均、g(i) = -D * clip(i / i0, -1, 1)"""
import sys, numpy as np
from current import *
def cycles(p):
    """PWM 1 周期 (50 µs) ごとの 3 相の電圧。周期の区切りを A 相の立ち上がりに合わせる"""
    t, v = load(p); dt = t[1] - t[0]; n = 50e-6 / dt; k = int(t.size / n) - 2; c = np.cumsum(np.pad(v[:3], ((0, 0), (1, 0))), 1)
    up = np.flatnonzero((v[0][1:] > 6) & (v[0][:-1] <= 6))[2]; s = (up - .2 * n) % n; x = s + n * np.arange(k + 1); x = x[x < c.shape[1] - 1]
    cc = np.stack([np.interp(x, np.arange(c.shape[1]), y) for y in c]); u = np.diff(cc, axis=1) / n; T, I = current(t, v)
    tm = t[0] + (x[:-1] + n / 2) * dt; return tm, u - u.mean(0), T, I
def rl(u, R, tau):
    a = 1 - np.exp(-50e-6 / tau); i = np.zeros_like(u); s = u[:, :200].mean(1) / R
    for k in range(u.shape[1]): s = s + a * (u[:, k] / R - s); i[:, k] = s
    return i
if __name__ == '__main__':
    tm, u, T, I = cycles(sys.argv[1]); F = float(sys.argv[2]); j = tm > tm[0] + 3e-3
    best = min((np.std(np.interp(tm[j], T, I) - rl(u, 10.4, tau)[0][j]), tau) for tau in np.arange(.05e-3, .8e-3, .02e-3)); tau = best[1]
    print('L/R %.2f ms → L %.1f mH、電流モデルと実測の差 %.1f mA' % (tau * 1e3, tau * 1e4 * 1.04, best[0] * 1e3)); i = rl(u, 10.4, tau)
    B = np.column_stack([np.ones(j.sum()), np.sin(2 * np.pi * F * tm[j]), np.cos(2 * np.pi * F * tm[j])]); res = []
    for i0 in (.005, .01, .02, .03, .045, .06, .08, .11, .15):
        g = np.clip(i / i0, -1, 1); g = g - g.mean(0); X = np.zeros((0, 10)); Y = []
        for p in range(3): row = np.zeros((j.sum(), 10)); row[:, 3 * p:3 * p + 3] = B; row[:, 9] = -g[p][j]; X = np.vstack([X, row]); Y.append(u[p][j])
        Y = np.concatenate(Y); c, *_ = np.linalg.lstsq(X, Y, rcond=None); res.append((np.std(Y - X @ c), i0, c[9]))
    X0 = X[:, :9]; c0 = np.linalg.lstsq(X0, Y, rcond=None)[0]; print('補正なしの残り %.1f mV' % (np.std(Y - X0 @ c0) * 1e3))
    for r in res: print('i0 %.3f A  D %.0f mV (%.2f µs)  残り %.1f mV' % (r[1], r[2] * 1e3, r[2] / 12.4 * 50, r[0] * 1e3))
