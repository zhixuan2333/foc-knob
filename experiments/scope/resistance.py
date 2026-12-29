"""ノブを止めたまま一定の電圧をかけ (無音の「音」のバイアス)、A 相の電圧と電流から巻線の抵抗を出す"""
import threading, time, numpy as np
from knob import Knob; from scope import Scope
from current import current, phase_volts
s = Scope(); k = Knob(); time.sleep(.4); s.setup({1: (2, 6), 2: (2, 6), 3: (2, 6), 4: (.5, 1.5)}, .002, '1M'); P = []
try:
    for i in range(6):
        k.feel(drive=1); time.sleep(.35 + .06 * i); k.rest(); time.sleep(.3)
        def take():
            th = threading.Thread(target=k.tone, args=(440, 0, 1.3)); th.start(); time.sleep(.6); a0 = k.state['raw']
            try: s.arm()
            finally: th.join()
            return a0, k.state['raw'], s.fetch()
        a0, a1, d = s.again(take)
        v = np.stack([d[c] for c in (1, 2, 3, 4)]); T, I = current(d['t'], v); tv, u = phase_volts(d['t'], v); w = (T > -.01) & (T < .01); z = (tv > -.01) & (tv < .01)
        P.append((u[z].mean(), I[w].mean())); print('A 相 %.3f V  %.4f A  ばらつき %.4f A  動き %.4f rad' % (*P[-1], I[w].std(), a1 - a0), flush=True)
finally: k.close(); s.w(':RUN')
u, i = np.array(P).T; m, b = np.polyfit(i, u, 1); print('傾き %.2f Ω  切片 %.3f V  残り %.3f V' % (m, b, np.std(u - m * i - b)))
