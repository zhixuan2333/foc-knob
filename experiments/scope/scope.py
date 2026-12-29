"""DHO804 から深いメモリーの波形を取る。uv run --no-project --with pyvisa,pyvisa-py,pyusb,libusb-package,numpy,pyserial python ..."""
import time
import numpy as np, pyvisa

class Scope:
    def __init__(self, res=None):
        m = pyvisa.ResourceManager('@py'); res = res or next(r for r in m.list_resources('USB?*::INSTR') if '::6833::' in r)  # 6833: RIGOL
        self.i = m.open_resource(res); self.i.timeout = 8000; self.i.read_termination = self.i.write_termination = '\n'
        self.idn = self.q('*IDN?')
    def w(self, *cs):
        for c in cs: self.i.write(c); time.sleep(.02)  # 詰めて送るとオシロが落ちた疑いがある
    def q(self, c): return self.i.query(c).strip()
    def block(self, c):
        self.w(c); b = self.i.read_raw()
        assert b[:1] == b'#', b[:40]
        n = int(b[1:2]); size = int(b[2:2 + n])
        if not size: raise RuntimeError('波形が空だった')
        while len(b) < 2 + n + size: b += self.i.read_raw()
        return b[2 + n:2 + n + size]
    def screenshot(self, path): open(path, 'wb').write(self.block(':DISPlay:DATA? PNG'))
    def tidy(self):
        """計算の波形と測定値の表示を消す"""
        for m in range(1, 5): self.w(f':MATH{m}:DISPlay OFF')
        self.w(':MEASure:CLEar')
    def setup(self, chans, tdiv, depth, trig=None, pos=0):
        """chans: {番号: (V/div, 画面中央の電圧)}、trig: (番号, 電圧, 'POS'|'NEG')、pos: 画面中央がトリガーから何秒後か"""
        self.chans = sorted(chans)
        for c in range(1, 5): self.w(f':CHANnel{c}:DISPlay {int(c in chans)}')
        for c, (v, mid) in chans.items(): self.w(f':CHANnel{c}:PROBe 10', f':CHANnel{c}:COUPling DC', f':CHANnel{c}:BWLimit OFF', f':CHANnel{c}:SCALe {v}', f':CHANnel{c}:OFFSet {-mid}')
        self.w(':RUN', f':TIMebase:MAIN:SCALe {tdiv}', f':TIMebase:MAIN:OFFSet {pos}', f':ACQuire:MDEPth {depth}')
        self.auto = trig is None
        trig = trig or (self.chans[0], 14, 'POS')  # 届かない電圧にして、こちらから :TFORce で始める
        self.w(':TRIGger:MODE EDGE', f':TRIGger:EDGE:SOURce CHANnel{trig[0]}', f':TRIGger:EDGE:SLOPe {trig[2]}', f':TRIGger:EDGE:LEVel {trig[1]}')
        self.q('*OPC?'); time.sleep(.2)
        self.span = float(self.q(':ACQuire:MDEPth?')) / float(self.q(':ACQuire:SRATe?'))  # メモリー全体の長さ (画面より長いことがある)
    def arm(self, event=None):
        """取り込みを始める。event は中央 (0 秒) のころに呼ぶ"""
        self.w(':SINGle'); time.sleep(.25 + self.span)
        if self.auto: self.w(':TFORce')
        if event: event()
    def fetch(self, timeout=10):
        """止まるまで待って {'t': 秒, 1: V, ...} を返す"""
        end = time.time() + timeout + self.span
        stop = 0  # 一瞬だけ STOP と返ることがあるので、続けて 4 回見てから読む
        while stop < 4:
            stop = stop + 1 if self.q(':TRIGger:STATus?') == 'STOP' else 0
            if time.time() > end: raise TimeoutError('トリガーがかからない')
            time.sleep(.15)
        out = {}
        for c in self.chans:
            self.w(f':WAVeform:SOURce CHANnel{c}', ':WAVeform:MODE RAW', ':WAVeform:FORMat WORD')
            self.w(':WAVeform:STARt 1'); n = int(float(self.q(':ACQuire:MDEPth?'))); self.w(f':WAVeform:STOP {n}'); p = [float(x) for x in self.q(':WAVeform:PREamble?').split(',')]; a = []
            for s in range(1, n + 1, 250000):
                self.w(f':WAVeform:STARt {s}', f':WAVeform:STOP {min(n, s + 249999)}'); a.append(np.frombuffer(self.block(':WAVeform:DATA?'), '<u2'))
            a = np.concatenate(a); out[c] = ((a - p[8] - p[9]) * p[7]).astype(np.float32); out['t'] = p[5] + np.arange(len(a)) * p[4]
        return out
