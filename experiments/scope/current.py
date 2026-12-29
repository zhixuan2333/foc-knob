"""CH4 (CN7-28) を A 相の電流に直す。A 相の下側スイッチがオンの間だけ、シャントに相電流が流れる"""
import numpy as np
ZERO = 1.574; GAIN = .33 * 1.53  # V、V/A (シャント 0.33 Ω × アンプ 1.53 倍)
def load(p):
    z = np.load(p); v = z['mv'] / 1000.; return z['t0'] + np.arange(v.shape[1]) * z['dt'], v
def current(t, v, zero=ZERO):
    """PWM 1 周期ごとに、A 相が 0 V の区間の後ろ半分を平均する。返り値は (時刻, A)。+ がモーターへ流れこむ向き"""
    low = v[0] < 3; e = np.flatnonzero(low[1:] != low[:-1]) + 1; T = []; I = []; dt = t[1] - t[0]
    for a, b in zip(e[:-1], e[1:]):
        if low[a] and (b - a) * dt > 8e-6:
            m = (a + b) // 2; q = b - max(1, int(1.5e-6 / dt)); 
            if q > m: T.append(t[(m + q) // 2]); I.append(-(v[3][m:q].mean() - zero) / GAIN)
    return np.array(T), np.array(I)
def phase_volts(t, v):
    dt = t[1] - t[0]; w = int(round(50e-6 / dt)); c = np.cumsum(np.pad(v[:3], ((0, 0), (1, 0))), 1); a = (c[:, w:] - c[:, :-w]) / w
    return t[:a.shape[1]] + w * dt / 2, a[0] - a.mean(0)
if __name__ == '__main__':
    import sys
    for n in ('spin3', 'spin6', 'reverse', 'clicks', 'push', 'pulse', 'sound'):
        t, v = load(f'{sys.argv[1]}/{n}.npz'); T, I = current(t, v); tv, u = phase_volts(t, v); U = np.interp(T, tv, u)
        print(n, len(T), '電流', np.round([I.min(), I.max(), I.mean(), I.std()], 3), 'A 電圧', np.round([U.min(), U.max()], 2), 'V  V/I の傾き', round(np.polyfit(I, U, 1)[0], 2), 'Ω 相関', round(np.corrcoef(I, U)[0, 1], 3))
