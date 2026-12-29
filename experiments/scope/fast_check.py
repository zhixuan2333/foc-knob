"""「爆速で回す」の速さを、角度の進みから測る。飾りを外し、画面を切断してから。uv run --no-project --with pyserial python fast_check.py"""
import math, time
from knob import Knob
k = Knob(); time.sleep(.5)
if not k.state: raise SystemExit('ノブから返事がない')
print('info', k.info)
try:
    for rpm in (1000, -1000):
        k.feel(drive=rpm / 60); top = 0; end = time.time() + 2
        while time.time() < end: top = max(top, abs(k.state['velocity'])); time.sleep(.01)
        for _ in range(3):
            a = k.state; time.sleep(2); b = k.state
            print(rpm, '-> %.0f rpm' % ((b['raw'] - a['raw']) / (b['ms'] - a['ms']) * 60000 / 2 / math.pi), '一番速いとき %.0f' % (top * 30 / math.pi), k.logs, flush=True)
        k.feel(); time.sleep(1.5); print('止めて 1.5 秒後 %.1f rad/s' % k.state['velocity'])
    k.send(0x11); time.sleep(.3); print('info', k.info, k.logs)
finally: k.close()
