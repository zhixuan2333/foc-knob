"""DHO804 (公式のソフト) から深いメモリーの波形を LAN で取る。uv run --no-project --with numpy,pyserial python ...
アドレスは毎回変わってよい。同じ LAN に呼びかけて探す (環境変数 SCOPE にアドレスを書けば決め打ち)。
オシロの LAN の設定: Mac と直結なら DHCP オフ、Auto IP オン。ルーターにつなぐなら DHCP もオン"""
import os, select, socket, struct, time
import numpy as np

class Lost(Exception): """オシロから返事がない。公式のアプリは命令を受けたときにまれに落ち、30 秒ほどで自分で起き直す"""

def find(seconds=6):
    """LAN にいる RIGOL を探して、つないだソケットを返す。mDNS は電源を切るとオフに戻るので、測定器を探す決まりの VXI-11 の呼びかけを使う"""
    if os.environ.get('SCOPE'): return socket.create_connection((os.environ['SCOPE'], 5555), 8)
    ask = struct.pack('!14I', 1, 0, 2, 100000, 2, 3, 0, 0, 0, 0, 0x0607AF, 1, 6, 0); end = time.time() + seconds; socks = []
    try:
        for n, _ in socket.if_nameindex():
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); socks.append(s)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1); s.setsockopt(socket.IPPROTO_IP, 25, n)  # 25: macOS の IP_BOUND_IF。口ごとに送る
        while time.time() < end:
            for s in socks:
                try: s.sendto(ask, ('255.255.255.255', 111))
                except OSError: pass  # アドレスのない口
            for s in select.select(socks, [], [], 1)[0]:
                try:
                    c = socket.create_connection((s.recvfrom(999)[1][0], 5555), 2); c.settimeout(8); c.sendall(b'*IDN?\n')
                    if b'RIGOL' in c.recv(200): return c
                    c.close()
                except OSError: pass
    finally:
        for s in socks: s.close()
    raise ConnectionError('オシロが LAN に見つからない')
class Lan:
    """TCP 5555 番に SCPI をそのまま流す"""
    def __init__(self): self.s = find(); self.f = self.s.makefile('rb')
    def write(self, c): self.s.sendall(c.encode() + b'\n')
    def query(self, c):
        self.write(c); r = self.f.readline()
        if not r: raise ConnectionError('切れた')
        return r.decode()
    def block(self):
        """#9000500000 のような頭、中身、改行を読んで中身を返す"""
        b = self.f.read(2)
        if b[:1] != b'#': raise ConnectionError(f'波形の頭が違う: {b}')
        size = int(self.f.read(int(b[1:]))); d = self.f.read(size + 1)
        if len(d) <= size: raise ConnectionError('途中で切れた')
        return d[:size]
    def close(self): self.f.close(); self.s.close()

class Scope:
    def __init__(self): self.args = None; self.lost = False; self.i = Lan(); self.idn = self.q('*IDN?')
    def _io(self, f, *a):
        try: return f(*a)
        except Exception as e: self.lost = True; raise Lost(f'{a[0] if a else "波形"}: {e!r}') from e
    def w(self, *cs):
        for c in cs: self._io(self.i.write, c); time.sleep(.02)
    def q(self, c): return self._io(self.i.query, c).strip()
    def block(self, c):
        self.w(c); b = self._io(self.i.block)
        if not b: raise RuntimeError('波形が空だった')
        return b
    def reopen(self):
        """起き直すのを待ってつなぎ直し、設定を入れ直す"""
        try: self.i.close()
        except Exception: pass
        time.sleep(30); end = time.time() + 60
        while True:
            try: self.i = Lan(); break
            except Exception:
                if time.time() > end: raise
                time.sleep(2)
        self.idn = self.q('*IDN?'); self.lost = False
        if self.args: self._setup()
    def again(self, f, n=3):
        """f を呼ぶ。途中でオシロの返事がなくなったら、つなぎ直して f を最初からやり直す"""
        for left in range(n - 1, -1, -1):
            try:
                if self.lost: self.reopen()
                return f()
            except Lost as e:
                if not left: raise
                print('オシロの返事がない。つなぎ直してやり直す:', e, flush=True)
    def screenshot(self, path): open(path, 'wb').write(self.block(':DISPlay:DATA? PNG'))
    def tidy(self):
        """計算の波形と測定値の表示を消す"""
        for m in range(1, 5): self.w(f':MATH{m}:DISPlay OFF')
        self.w(':MEASure:CLEar')
    def setup(self, chans, tdiv, depth, trig=None, pos=0):
        """chans: {番号: (V/div, 画面中央の電圧)}、trig: (番号, 電圧, 'POS'|'NEG')、pos: 画面中央がトリガーから何秒後か"""
        self.args = chans, tdiv, depth, trig, pos; self.again(self._setup)
    def _setup(self):
        chans, tdiv, depth, trig, pos = self.args; self.chans = sorted(chans)
        for c in range(1, 5): self.w(f':CHANnel{c}:DISPlay {int(c in chans)}')
        for c, (v, mid) in chans.items(): self.w(f':CHANnel{c}:PROBe 10', f':CHANnel{c}:COUPling DC', f':CHANnel{c}:BWLimit OFF', f':CHANnel{c}:SCALe {v}', f':CHANnel{c}:OFFSet {-mid}')
        self.w(':RUN', f':TIMebase:MAIN:SCALe {tdiv}', f':TIMebase:MAIN:OFFSet {pos}', f':ACQuire:MDEPth {depth}')
        self.auto = trig is None
        trig = trig or (self.chans[0], 14, 'POS')  # 届かない電圧にして、こちらから :TFORce で始める
        self.w(':TRIGger:MODE EDGE', f':TRIGger:EDGE:SOURce CHANnel{trig[0]}', f':TRIGger:EDGE:SLOPe {trig[2]}', f':TRIGger:EDGE:LEVel {trig[1]}')
        self.q('*OPC?'); time.sleep(.2)
        self.span = float(self.q(':ACQ:MDEP?')) / float(self.q(':ACQ:SRAT?'))  # メモリー全体の長さ (画面より長いことがある)
    def arm(self, event=None):
        """取り込みを始める。event は中央 (0 秒) のころに呼ぶ"""
        self.w(':SINGle'); time.sleep(.25 + self.span)
        if self.auto: self.w(':TFORce')
        if event: event()
    def fetch(self, timeout=10):
        """止まるまで待って {'t': 秒, 1: V, ...} を返す"""
        end = time.time() + timeout + self.span
        stop = 0  # 公式が落ちるのは :TRIGger:STATus? のような 16 文字の命令だったので、短い形で聞く。一瞬だけ STOP と返ることがあるので、続けて 4 回見てから読む
        while stop < 4:
            stop = stop + 1 if self.q(':TRIG:STAT?') == 'STOP' else 0
            if time.time() > end: raise TimeoutError('トリガーがかからない')
            time.sleep(.15)
        out = {}
        for c in self.chans:
            self.w(f':WAV:SOUR CHAN{c}', ':WAV:MODE RAW', ':WAV:FORM WORD')
            n = int(float(self.q(':ACQ:MDEP?'))); self.w(f':WAV:STOP {n}', ':WAV:STAR 1'); p = [float(x) for x in self.q(':WAV:PRE?').split(',')]; a = []  # STOP が先: 今の STOP より後ろの STARt は無視される
            for s in range(1, n + 1, 250000):
                self.w(f':WAV:STOP {min(n, s + 249999)}', f':WAV:STAR {s}'); a.append(np.frombuffer(self.block(':WAV:DATA?'), '<u2'))
            a = np.concatenate(a)
            if len(a) != n: raise RuntimeError(f'CH{c} の点が足りない: {len(a)}/{n}')
            out[c] = ((a - p[8] - p[9]) * p[7]).astype(np.float32); out['t'] = p[5] + np.arange(len(a)) * p[4]
        return out
