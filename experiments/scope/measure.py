"""いろいろな動きの相電圧を撮る: measure.py 保存先 [場面の名前...]。CH1=A CH2=B CH3=C (モーター端子)、CURRENT=1 で CH4=CN7-28 も"""
import json, os, sys, time
import numpy as np
from knob import Knob
from scope import Scope

CH = {1: (2, 6), 2: (2, 6), 3: (2, 6)}
if os.environ.get('CURRENT'): CH[4] = (.5, 1.5)  # CN7-28: A 相の電流の信号
UP = (1, 6, 'POS'); DOWN = (1, 6, 'NEG')
def spin(rps): return lambda k: (k.feel(drive=rps), time.sleep(1.2))
def detent(k): k.feel(clicks=24, strength=.8); time.sleep(.8)
# 名前: (説明, 準備, 1 目盛りの秒, トリガー, 0 秒ごろの出来事)
SCENES = {
    'off': ('出力オフ', None, 20e-6, None, None),
    'zero_pwm': ('力ゼロ', lambda k: (k.feel(), time.sleep(.5)), 20e-6, UP, None),
    'rise': ('スイッチの立ち上がり', lambda k: (k.feel(), time.sleep(.3)), 200e-9, UP, None),
    'fall': ('スイッチの立ち下がり', lambda k: (k.feel(), time.sleep(.3)), 200e-9, DOWN, None),
    'spin1': ('ゆっくり回す 1 回転/秒', spin(1), .02, None, None),
    'spin3': ('回す 3 回転/秒', spin(3), .02, None, None),
    'spin6': ('速く回す 6 回転/秒', spin(6), .01, None, None),
    'spin3_pwm': ('3 回転/秒のときの PWM', spin(3), 20e-6, UP, None),
    'reverse': ('逆回転に切りかえ', spin(3), .02, None, lambda k: k.feel(drive=-3)),
    'clicks': ('クリックをこえながら回す', lambda k: (k.feel(clicks=24, strength=.4, drive=1, pull=.6), time.sleep(1.2)), .02, None, None),
    'push': ('クリックの谷で急に押す', detent, .02, None, lambda k: k.force(.3, 60)),
    'pulse': ('コツンと 1 回たたく', detent, .005, None, lambda k: k.pulse(.8)),
    'sound': ('440 Hz の音', detent, .002, None, None),
}

def main(out, names):
    os.makedirs(out, exist_ok=True); s = Scope(); k = Knob(); time.sleep(.5)
    meta = json.load(open(f'{out}/meta.json')) if os.path.exists(f'{out}/meta.json') else {}
    if not k.state: raise SystemExit('ノブから返事がない')
    try:
        for name in names or SCENES:
            title, prep, tdiv, trig, event = SCENES[name]
            s.setup(CH, tdiv, '1M', trig)
            def take():
                seen = []
                def go():
                    seen.append(dict(k.state)); s.arm(event and (lambda: event(k))); time.sleep(s.span / 2 + .1); seen.append(dict(k.state))
                try:
                    if prep: prep(k)
                    if name == 'sound':
                        # 送り続けながら撮る
                        import threading
                        th = threading.Thread(target=k.tone, args=(440, .3, 1.6)); th.start(); time.sleep(.6)
                        try: go()
                        finally: th.join()
                    else: go()
                finally:
                    if name != 'off': k.rest()  # オシロが落ちても、モーターは止めてから待つ
                return seen, s.fetch()
            seen, d = s.again(take)
            np.savez_compressed(f'{out}/{name}.npz', t0=d['t'][0], dt=d['t'][1] - d['t'][0], mv=np.stack([d[c] * 1000 for c in s.chans]).round().astype(np.int16))
            meta[name] = dict(title=title, states=seen, logs=list(k.logs)); k.logs.clear()
            print(name, 'V', [f'{d[c].min():.1f}..{d[c].max():.1f} 平均{d[c].mean():.2f}' for c in s.chans], '速さ', [round(x['velocity'], 1) for x in seen], meta[name]['logs'], flush=True)
            json.dump(meta, open(f'{out}/meta.json', 'w'), ensure_ascii=False, indent=1)
    finally:
        k.close(); s.w(':RUN')
if __name__ == '__main__': main(sys.argv[1], sys.argv[2:])
