"""モーターの線をつなぎ直した後に使う: キャリブレーションして、正しい向きに回るか確かめる"""
import time
from knob import Knob
k = Knob(); time.sleep(.4); k.rest(); k.send(0x16, b'\0'); end = time.time() + 16
while time.time() < end and not any('saved' in l or 'FAILED' in l for l in k.logs): time.sleep(.1)
print(*k.logs, sep='\n'); time.sleep(.5)
if any('and saved' in l for l in k.logs):
    try:
        for r in (1, -1, 3):
            k.feel(drive=r); time.sleep(1.3); v = k.state['velocity']; print(f'目標 {r * 6.283:.1f} 実際 {v:.1f} rad/s'); 
            if v * r < 0: print('まだ逆に回る'); break
    finally: k.close()
