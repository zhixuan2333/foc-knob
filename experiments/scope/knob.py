"""ノブに Detent Dial の命令を送る (third_party/detent-dial/dd_protocol.h)。画面 (dial-ui) は切断しておく"""
import glob, math, os, struct, threading, time
import serial

def crc16(b):
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8): c = ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c
def cobs(b):
    o = bytearray([0]); at = 0; code = 1
    for x in b:
        if x == 0: o[at] = code; at = len(o); o.append(0); code = 1
        else:
            o.append(x); code += 1
            if code == 255: o[at] = code; at = len(o); o.append(0); code = 1
    o[at] = code; return bytes(o)
def uncobs(b):
    o = bytearray(); i = 0
    while i < len(b):
        n = b[i]; i += 1
        if n == 0 or i + n - 1 > len(b): return b''
        o += b[i:i + n - 1]; i += n - 1
        if n != 255 and i < len(b): o.append(0)
    return bytes(o)

class Knob:
    def __init__(self, port=None):
        port = port or os.environ.get('KNOB') or (glob.glob('/dev/cu.usbmodem*') + [None])[0]
        self.s = serial.Serial(port, 115200 if port.startswith('/dev/ttys') else 921600, timeout=.05, exclusive=True); self.logs = []; self.state = None; self.acks = {}; self.info = None; self.room = None; self.n = 0
        self.live = True; threading.Thread(target=self._read, daemon=True).start()
        self.send(0x12, struct.pack('<H', 100)); self.send(0x11)
    def send(self, t, p=b''):
        f = bytes([t]) + p; self.s.write(cobs(f + struct.pack('<H', crc16(f))) + b'\0')
    def _read(self):
        b = bytearray()
        while self.live:
            try: b += self.s.read(256)
            except (serial.SerialException, TypeError, OSError): return
            while 0 in b:
                i = b.index(0); f = uncobs(bytes(b[:i])); del b[:i + 1]
                if len(f) < 3 or crc16(f[:-2]) != struct.unpack('<H', f[-2:])[0]: continue
                t, p = f[0], f[1:-2]
                if t == 1 and len(p) == 36:
                    v = struct.unpack('<I5fi4Bf', p); self.state = dict(zip(('ms', 'angle', 'raw', 'velocity', 'torque', 'press', 'index', 'flags', 'presses', 'profile', 'triggers', 'hand'), v)); self.at = time.time()
                elif t == 2: self.acks[p[0]] = p[1]
                elif t == 3: self.logs.append(p.decode(errors='replace'))
                elif t == 4: self.info = dict(flags=p[4], hz=struct.unpack('<H', p[6:8])[0], glob=struct.unpack('<%df' % ((len(p) - 8) // 4), p[8:]))
                elif t == 0x61: self.room = struct.unpack('<3H', p)
    def feel(self, clicks=0, strength=0, drive=0, pull=.3, viscous=0, limit=None):
        """clicks: 1周のクリック数、drive: 回す速さ (回転/秒)、limit: 壁の角度 (±度)"""
        self.n = self.n % 255 + 1; n = 64 if clicks else 0; per = 2 * math.pi / clicks if clicks else 0
        f = [float('nan'), per, strength, viscous, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0]; flags = 0
        if limit: flags = 1; f[0] = 0; f[9], f[10] = -math.radians(limit), math.radians(limit); f[11], f[12] = 6, .05
        h = struct.pack('<BBH18f4B12f32s', self.n, flags, n, *f, 99, 0, 0, 0, 0, .05 if drive else 0, 0, 0, 0, 0, drive * 2 * math.pi, pull if drive else 0, 0, 0, 0, 0, b'')
        assert len(h) == 160
        self.acks.pop(self.n, None); self.send(0x10, h + bytes(int(round(-127 * math.sin(2 * math.pi * i / n))) & 255 for i in range(n)))
        for _ in range(100):
            if self.n in self.acks: break
            time.sleep(.01)
        if self.acks.get(self.n) != 0: raise RuntimeError('感触を受け付けなかった: %s %s' % (self.acks.get(self.n), self.logs[-3:]))
    def force(self, x, ms=500): self.send(0x19, struct.pack('<2f', x, ms))
    def pulse(self, amp, ms=6): self.send(0x14, struct.pack('<2f', amp, ms))
    def tone(self, hz, level, seconds, during=None):
        """正弦波を流す。1秒 20000 個、空きを見ながら送る"""
        i = 0; end = int(20000 * seconds); t0 = time.time(); called = False
        while i < end:
            due = int((time.time() - t0) * 20000) + 800
            while i < min(due, end):
                m = min(160, end - i); self.send(0x60, struct.pack('<%dh' % m, *[int(32767 * level * math.sin(2 * math.pi * hz * (i + k) / 20000)) for k in range(m)])); i += m
            if during and not called and time.time() - t0 > .5: called = True; threading.Thread(target=during, daemon=True).start()
            time.sleep(.003)
    def rest(self): self.send(0x60); self.force(0, 1); self.feel()
    def close(self):
        try: self.rest()
        finally: self.live = False; time.sleep(.1); self.s.close()
