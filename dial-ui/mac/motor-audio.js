// Makes sound for the motor: a very poor loudspeaker that takes 20000 samples a second. Runs as a worker of
// src/ours/player.ts, and in tests. In: { tracks, rate, presence } or { midi } or { tune }; out: { samples: Int16Array }.
const MOTOR_RATE = 20000, LONGEST_MOTOR = 20 * 60;

// ---- recorded music ----
function resample(tracks, rate) {
  // Windowed sinc: everything up to 8.6 kHz passes, everything from 10 kHz is gone before the rate goes down.
  const cut = 9300 / rate, half = Math.ceil(62 / (2.285 * 2 * Math.PI * 1400 / rate) / 2), FINE = 32;
  const bessel = x => { let sum = 1, term = 1; for (let k = 1; k < 25; k++) sum += term *= (x / (2 * k)) ** 2; return sum; };
  const kernel = new Float64Array((half + 1) * FINE + 2);
  for (let i = 0; i <= half * FINE; i++) {
    const t = i / FINE, x = 2 * Math.PI * cut * t;
    kernel[i] = (i ? Math.sin(x) / x : 1) * 2 * cut * bessel(6.5 * Math.sqrt(1 - (t / half) ** 2)) / bessel(6.5);
  }
  const n = tracks[0].length, mono = new Float32Array(n);
  for (const track of tracks) for (let i = 0; i < n; i++) mono[i] += track[i] / tracks.length;
  const out = new Float32Array(Math.floor(n * MOTOR_RATE / rate));
  for (let k = 0; k < out.length; k++) {
    const at = k * rate / MOTOR_RATE, from = Math.max(0, Math.ceil(at - half)), to = Math.min(n - 1, Math.floor(at + half));
    let sum = 0;
    for (let i = from; i <= to; i++) {
      const t = Math.abs(at - i) * FINE, j = t | 0;
      sum += mono[i] * (kernel[j] + (kernel[j + 1] - kernel[j]) * (t - j));
    }
    out[k] = sum;
  }
  return out;
}
function biquad(x, b0, b1, b2, a0, a1, a2) {
  let x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  for (let i = 0; i < x.length; i++) {
    const y = (b0 * x[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0;
    x2 = x1; x1 = x[i]; y2 = y1; y1 = y;
    x[i] = y;
  }
}
function highPass(x, hz, q) {
  const w = 2 * Math.PI * hz / MOTOR_RATE, c = Math.cos(w), a = Math.sin(w) / (2 * q);
  biquad(x, (1 + c) / 2, -1 - c, (1 + c) / 2, 1 + a, -2 * c, 1 - a);
}
function peak(x, hz, q, db) {
  const w = 2 * Math.PI * hz / MOTOR_RATE, c = Math.cos(w), a = Math.sin(w) / (2 * q), g = 10 ** (db / 40);
  biquad(x, 1 + a * g, -2 * c, 1 - a * g, 1 + a / g, -2 * c, 1 - a / g);
}
function lowPass(x, hz, q) {
  const w = 2 * Math.PI * hz / MOTOR_RATE, c = Math.cos(w), a = Math.sin(w) / (2 * q);
  biquad(x, (1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a);
}
// The motor plays hardly anything below 250 Hz. Its overtones, made here, let the ear hear a bass all the same.
function bassToOvertones(x, much) {
  const low = x.slice();
  lowPass(low, 240, 0.541); lowPass(low, 240, 1.307);
  let size = 0;
  for (let i = 0; i < x.length; i++) {
    size = Math.max(Math.abs(low[i]), size * 0.9994);
    if (size > 1e-5) x[i] += much * size * Math.tanh(4 * low[i] / size + 0.8);  // off centre: even overtones too
  }
}
// Evens out what a microphone heard from the motor: the filter comes from the measurement in mac.js.
let evenTaps = [1];
function evenOut(x) {
  highPass(x, 230, 0.541); highPass(x, 230, 1.307);
  const from = x.slice(), half = evenTaps.length >> 1;
  for (let i = 0; i < x.length; i++) {
    let sum = 0;
    for (let k = Math.max(0, i + half - x.length + 1); k < evenTaps.length && k <= i + half; k++) sum += evenTaps[k] * from[i + half - k];
    x[i] = sum;
  }
}
// Quiet passages come up, loud ones stay below full scale. `clean`: only half as much and slowly, so that loud and
// soft stay different.
function squeeze(x, clean) {
  const n = x.length, gain = new Float32Array(n), up = 1 - Math.exp(-1 / (0.01 * MOTOR_RATE)), down = 1 - Math.exp(-1 / ((clean ? 1.2 : 0.25) * MOTOR_RATE));
  const TARGET = clean ? 0.28 : 0.4, FLOOR = 0.002, MOST = clean ? 12 : 30, HOW = clean ? 0.5 : 0.85;
  let power = 0;
  for (let i = 0; i < n; i++) {
    const p = x[i] * x[i];
    power += (p - power) * (p > power ? up : down);
    const rms = Math.sqrt(power);
    // 7:1 (clean: 2:1) towards the target; below the floor it is noise, not music
    gain[i] = Math.min(MOST, (TARGET / Math.max(rms, 1e-5)) ** HOW) * Math.min(1, (rms / FLOOR) ** 2);
  }
  // and the whole piece to one loudness: its loud tenth of a second blocks (90th percentile) reach TARGET
  const blocks = [];
  for (let from = 0; from < n; from += 2000) {
    let sum = 0, end = Math.min(n, from + 2000);
    for (let i = from; i < end; i++) sum += (x[i] * gain[i]) ** 2;
    blocks.push(Math.sqrt(sum / (end - from)));
  }
  const loud = blocks.sort((a, b) => a - b)[Math.floor(blocks.length * 0.9)] || 0;
  const makeUp = loud > 0.01 ? Math.min(4, TARGET / loud) : 1;
  for (let i = 0; i < n; i++) gain[i] *= makeUp;
  // look 6 ms ahead and hold the peaks, so that the limiter does not have to cut them
  const AHEAD = 120, out = new Int16Array(n), queue = new Int32Array(n);
  let first = 0, last = 0, level = 1;
  const need = i => Math.abs(x[i]) * gain[i];
  for (let i = 0, next = 0; i < n; i++) {
    for (; next < n && next <= i + AHEAD; next++) {
      while (last > first && need(queue[last - 1]) <= need(next)) last--;
      queue[last++] = next;
    }
    while (queue[first] < i) first++;
    const want = Math.min(1, 0.92 / Math.max(1e-6, need(queue[first])));
    level += (want - level) * (want < level ? 0.037 : 0.0008);
    const v = x[i] * gain[i] * level;
    out[i] = Math.round(32767 * (Math.abs(v) < 0.8 ? v : Math.sign(v) * (0.8 + 0.19 * Math.tanh((Math.abs(v) - 0.8) / 0.19))));
  }
  return out;
}
function forMotor(tracks, rate, presence, clean) {
  const x = resample(tracks, rate);
  bassToOvertones(x, clean ? 0.4 : 0.7);
  evenOut(x);
  if (presence) peak(x, 2800, 0.8, 5);
  return squeeze(x, clean);
}

// ---- MIDI files ----
// Notes: { at, length (s), key, force 0..1, drum }
function parseMidi(bytes) {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const word = at => String.fromCharCode(...bytes.subarray(at, at + 4));
  if (bytes.length < 14 || word(0) !== 'MThd') throw new Error('MIDI ファイルではない');
  const count = view.getUint16(10), division = view.getUint16(12);
  const events = [];  // { tick, order, ... }
  let at = 8 + view.getUint32(4);
  for (let track = 0; track < count && at + 8 <= bytes.length; ) {
    const end = Math.min(bytes.length, at + 8 + view.getUint32(at + 4)), known = word(at) === 'MTrk';
    let i = at + 8, tick = 0, status = 0;
    at = end;
    if (!known) continue;
    track++;
    const number = () => { let v = 0, b; do { b = bytes[i++] ?? 0; v = v * 128 + (b & 127); } while (b & 128 && i < end); return v; };
    while (i < end) {
      tick += number();
      if (bytes[i] & 128) status = bytes[i++];
      if (status === 0xff) {
        const kind = bytes[i++], length = number();
        if (kind === 0x51 && length >= 3) events.push({ tick, tempo: bytes[i] << 16 | bytes[i + 1] << 8 | bytes[i + 2] });
        if (kind === 0x2f) break;
        i += length;
        status = 0;
      } else if (status === 0xf0 || status === 0xf7) { i += number(); status = 0; }
      else if (status >= 0x80 && status < 0xf0) {
        const kind = status >> 4, channel = status & 15, a = bytes[i++], b = kind === 12 || kind === 13 ? 0 : bytes[i++];
        if (kind === 9 && b > 0) events.push({ tick, on: a, channel, force: b / 127 });
        else if (kind === 8 || kind === 9) events.push({ tick, off: a, channel });
        else if (kind === 11) events.push({ tick, control: a, value: b, channel });
      } else break;  // broken
    }
  }
  events.sort((a, b) => a.tick - b.tick);  // stable: the order within a track stays
  const perSecond = division & 0x8000 ? (256 - (division >> 8)) * (division & 255) : 0;
  let time = 0, before = 0, tempo = 500000;
  const notes = [], down = new Map(), held = new Map(), pedal = Array(16).fill(false), volume = Array(16).fill(1), expression = Array(16).fill(1);
  const finish = note => { note.length = Math.max(0.03, time - note.at); };
  for (const e of events) {
    time += perSecond ? (e.tick - before) / perSecond : (e.tick - before) * tempo / 1e6 / (division || 480);
    before = e.tick;
    if (time > LONGEST_MOTOR || notes.length > 60000) break;
    const id = e.channel * 128 + (e.on ?? e.off ?? 0);
    if (e.tempo) tempo = e.tempo;
    else if (e.on !== undefined) {
      for (const map of [down, held]) if (map.has(id)) { finish(map.get(id)); map.delete(id); }
      const note = { at: time, length: 0, key: e.on, force: e.force * volume[e.channel] * expression[e.channel], drum: e.channel === 9 };
      notes.push(note);
      down.set(id, note);
    } else if (e.off !== undefined) {
      if (!down.has(id)) continue;
      if (pedal[e.channel]) held.set(id, down.get(id)); else finish(down.get(id));
      down.delete(id);
    } else if (e.control === 7) volume[e.channel] = e.value / 100;
    else if (e.control === 11) expression[e.channel] = e.value / 127;
    else if (e.control === 64) {
      pedal[e.channel] = e.value >= 64;
      if (!pedal[e.channel]) for (const [key, note] of held) if (key >> 7 === e.channel) { finish(note); held.delete(key); }
    }
  }
  for (const map of [down, held]) for (const note of map.values()) finish(note);
  if (!notes.length) throw new Error('音符が入っていない');
  return notes;
}

// "C5:1 R:.5 C3+E3:2" = note(s):beats
function readTune({ beat, voices }) {
  const NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'], notes = [];
  voices.forEach((voice, low) => {
    let at = 0;
    for (const word of voice.split(' ')) {
      const [keys, beats] = word.split(':'), length = beats * 60 / beat;
      if (keys !== 'R') for (const name of keys.split('+')) {
        notes.push({ at, length: length * 0.92, key: NAMES.indexOf(name.slice(0, -1)) + 12 * (+name.slice(-1) + 1), force: low ? 0.4 : 0.9 });
      }
      at += length;
    }
  });
  return notes;
}

// A plucked tone of a few partials. Notes go up or down by octaves to where the motor can be heard.
function renderNotes(notes) {
  const end = Math.min(LONGEST_MOTOR, Math.max(...notes.map(n => n.at + n.length)) + 0.4);
  const out = new Float32Array(Math.ceil(end * MOTOR_RATE));
  const TABLE = 4096, sine = Float32Array.from({ length: TABLE + 1 }, (_, i) => Math.sin(2 * Math.PI * i / TABLE));
  let seed = 1;
  for (const { at, length, key: written, force, drum } of notes) {
    let key = written;
    if (!drum) { while (key < 62) key += 12; while (key > 102) key -= 12; }  // 294 to 2960 Hz
    const from = Math.round(at * MOTOR_RATE);
    if (drum) {
      const low = key < 37, size = Math.round((low ? 0.15 : key < 42 ? 0.12 : 0.05) * MOTOR_RATE);
      for (let i = 0; i < size && from + i < out.length; i++) {
        const t = i / MOTOR_RATE;
        seed = seed * 16807 % 2147483647;
        const noise = seed / 1073741823.5 - 1, thump = Math.sin(2 * Math.PI * (300 * t - 6 * Math.exp(-t * 35)));
        out[from + i] += 0.22 * force * (low ? thump + 0.1 * noise : noise * 0.7) * (1 - i / size) ** 2;
      }
      continue;
    }
    const hz = 440 * 2 ** ((key - 69) / 12), fall = 1.2 + hz / 700, release = 0.06;
    const size = Math.round((length + release) * MOTOR_RATE);
    for (let h = 1; h <= 16 && h * hz < 9000; h++) {
      const step = h * hz / MOTOR_RATE * TABLE, loud = 0.2 * force / h, sink = Math.exp(-(fall + 0.8 * h) / MOTOR_RATE);
      let phase = 0, level = loud;
      for (let i = 0; i < size && from + i < out.length; i++) {
        const edge = Math.min(1, i / 80, (size - i) / (release * MOTOR_RATE));
        out[from + i] += sine[phase | 0] * level * edge;
        level *= sink;
        phase += step;
        if (phase >= TABLE) phase -= TABLE;
      }
    }
  }
  return out;
}
function fromNotes(notes, clean) {
  const x = renderNotes(notes);
  evenOut(x);
  return squeeze(x, clean);
}

// 16 bit, low byte first; silence after the end.
function toBytes(samples, from, count) {
  const out = new Int16Array(count);
  out.set(samples.subarray(from, from + count));
  return out;
}

if (typeof WorkerGlobalScope === 'function' && self instanceof WorkerGlobalScope) {
  onmessage = ({ data }) => {
    try {
      if (data.taps) evenTaps = data.taps;
      const samples = data.tracks ? forMotor(data.tracks, data.rate, data.presence, data.clean) : fromNotes(data.midi ? parseMidi(data.midi) : readTune(data.tune), data.clean);
      postMessage({ samples }, [samples.buffer]);
    } catch (error) { postMessage({ error: error.message }); }
  };
}
