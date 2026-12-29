"""補正の前後を比べる。力を出す向き (音の向き) の電流を、3 相の電圧から計算して使う"""
import sys, glob, os, numpy as np
import deadtime; from sound_test import fit, F
def one(p):
    tm, u, T, I = deadtime.cycles(p); i = deadtime.rl(u, 10.4, .27e-3); j = tm > tm[0] + 3e-3
    z = i[0] + 1j * (i[1] - i[2]) / 3 ** .5; z = z[j] - z[j].mean(); ax = .5 * np.angle((z * z).mean()); a, d = fit(tm[j], (z * np.exp(-1j * ax)).real); m = np.interp(T, tm, i[0]); w = T > tm[0] + 3e-3
    return d, a, len(T) / len(tm), np.std(I[w] - m[w]) * 1e3, u.max(1) , np.degrees(np.angle(np.exp(1j * (ax))))
if __name__ == '__main__':
    for p in sys.argv[1:]:
        d, a, share, err, *_ = one(p); print(f'{p[5:]:32s} 音の向きの電流 {a[0] * 1e3:6.1f} mA ひずみ {d:5.1f} %  2次 {a[1] / a[0] * 100:4.1f} 3次 {a[2] / a[0] * 100:4.1f} 5次 {a[4] / a[0] * 100:4.1f}   A相を測れた周期 {share * 100:3.0f} %、計算との差 {err:.1f} mA')
