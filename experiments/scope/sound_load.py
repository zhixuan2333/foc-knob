"""音と感触を同時に出したとき、制御が遅れないか、クリックが効くか、回転がずれないか"""
import threading, time
from knob import Knob
k = Knob(); time.sleep(.5); print('はじめ', k.info['hz'])
def play(name, prep, sec=3):
    prep(); time.sleep(.8); r = k.room and k.room[1]; th = threading.Thread(target=k.tone, args=(440, .3, sec)); th.start(); v = []; hz = []
    while th.is_alive(): k.send(0x11); time.sleep(.1); v.append(k.state['velocity']); hz.append(k.info['hz'])
    print(f'{name}: 制御 {min(hz)}〜{max(hz)} 回/秒、速さ {min(v[3:]):.2f}〜{max(v[3:]):.2f} rad/s、受信ずみ途切れ {r}→{k.room[1]}', k.logs, flush=True); k.logs.clear()
try:
    play('力なし', lambda: k.feel()); play('クリック', lambda: k.feel(clicks=24, strength=.8)); play('33 rpm', lambda: k.feel(drive=33.3 / 60)); 
    a = k.state['raw']; k.feel(); time.sleep(.5); a = k.state['raw']; k.tone(440, .8, 2); time.sleep(.3); print('大きい音の前後の動き %.4f rad' % (k.state['raw'] - a))
finally: k.close()
