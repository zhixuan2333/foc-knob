"""純音のひずみを、角度と音量を変えて測る: sound_test.py 保存先 角度(電気角°)... -- 音量..."""
import math, os, sys, threading, time, numpy as np
from knob import Knob; from scope import Scope
import current as C, deadtime
F = 440
def fit(T, x, f=F):
    A = np.column_stack([np.ones_like(T)] + [g(2 * np.pi * f * h * T) for h in range(1, 11) for g in (np.sin, np.cos)]); c = np.linalg.lstsq(A, x, rcond=None)[0]; a = np.hypot(c[1::2], c[2::2])
    return a, 100 * np.sqrt((a[1:] ** 2).sum()) / a[0]
def analyse(p):
    tm, u, T, I = deadtime.cycles(p); al, be = u[0], (u[1] - u[2]) / 3 ** .5; z = al + 1j * be; z = z - z.mean(); ax = .5 * np.angle((z * z).mean())
    a, d = fit(tm, (z * np.exp(-1j * ax)).real); b, e = fit(T, I); return a[0], d, b[0] * 1e3, e, math.degrees(ax)
if __name__ == '__main__':
    out = sys.argv[1]; k = sys.argv.index('--'); angles = [float(x) for x in sys.argv[2:k]]; levels = [float(x) for x in sys.argv[k + 1:]]; os.makedirs(out, exist_ok=True)
    s = Scope(); n = Knob(); time.sleep(.4); s.setup({1: (2, 6), 2: (2, 6), 3: (2, 6), 4: (.5, 1.5)}, .002, '1M')
    try:
        for ang in angles:
            if ang == ang: n.feel(drive=.15, pull=.3)  # nan: 今の角度のまま
            end = time.time() + 6
            while ang == ang and time.time() < end and abs((n.state['raw'] * 7 * 57.29578 - ang + 180) % 360 - 180) > 8: time.sleep(.003)
            n.rest(); time.sleep(.3); at = n.state['raw'] * 7 * 57.29578 % 360
            for lv in levels:
                def take():
                    th = threading.Thread(target=n.tone, args=(F, lv, 1.0)); th.start(); time.sleep(.5)
                    try: s.arm()
                    finally: th.join()
                    return s.fetch()
                d = s.again(take); p = f'{out}/a{ang:.0f}_l{lv * 100:.0f}.npz'
                np.savez_compressed(p, t0=d['t'][0], dt=d['t'][1] - d['t'][0], mv=np.stack([d[c] * 1000 for c in s.chans]).round().astype(np.int16))
                r = analyse(p); print(f'角度 {at:5.0f}°  音量 {lv * 100:3.0f} %  電圧 {r[0]:.3f} V ひずみ {r[1]:5.1f} %   A相電流 {r[2]:6.1f} mA ひずみ {r[3]:5.1f} %  途切れ {n.room and n.room[1]}', flush=True)
    finally: n.close(); s.w(':RUN')
