"""33 rpm で回したときの、まっすぐな回転からのずれ (rms)。音なしと音ありを交互に"""
import threading, time, numpy as np
from knob import Knob
k = Knob(); time.sleep(.4)
try:
    k.feel(drive=33.3 / 60); time.sleep(1.5)
    for r in range(3):
        for lv in (0, .05, .3):
            th = threading.Thread(target=k.tone, args=(440, lv, 2.6)) if lv else None
            if th: th.start(); time.sleep(.5)
            P = {}; end = time.time() + 2
            while time.time() < end: s = k.state; P[s['ms']] = (s['raw'], s['velocity']); time.sleep(.004)
            if th: th.join()
            t = np.array(list(P)) / 1e3; x, v = np.array(list(P.values())).T; c = np.polyfit(t - t[0], x, 1); print(f'音 {lv * 100:3.0f} %: {c[0] * 9.549:.2f} rpm、ずれ {np.degrees(np.std(x - np.polyval(c, t - t[0]))):.2f}°、速さ {v.min():.1f}〜{v.max():.1f}', flush=True); time.sleep(.3)
finally: k.close()
