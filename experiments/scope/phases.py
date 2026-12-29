"""回転中の 3 相を PWM 1 周期ごとの平均にして、相の順番と電気の周波数を出す"""
import sys, numpy as np
for n in sys.argv[2:]:
    z = np.load(f'{sys.argv[1]}/{n}.npz'); dt = float(z['dt']); v = z['mv'] / 1000.; w = int(round(50e-6 / dt)); m = v.shape[1] // w
    a = v[:, :m * w].reshape(3, m, w).mean(2); a = a - a.mean(0); T = w * dt
    # 回転する 1 本のベクトルにして、その回る向きを見る
    c = a[0] + a[1] * np.exp(2j * np.pi / 3) + a[2] * np.exp(-2j * np.pi / 3); ph = np.unwrap(np.angle(c * 2 / 3))
    f = (ph[-1] - ph[0]) / (2 * np.pi * m * T); print(n, 'dt', dt, '電気', round(f, 2), 'Hz → 軸', round(f / 7 * 2 * np.pi, 2), 'rad/s  振幅', np.round(np.percentile(abs(c) * 2 / 3, [5, 50, 95]), 2), 'V')
