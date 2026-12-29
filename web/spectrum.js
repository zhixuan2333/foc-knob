'use strict';  // keeps the functions inside the braces to themselves
// Two spectrograms on one clock: what was sent to the motor, and what the microphone hears of it. The place
// where both fit best gives the delay; how much better it fits than any other place says whether it is real.
let sentSound = () => { };  // bytes on their way to the board
let spectrum;
{
  const RATE = 20000, SIZE = 1024, HOP = 400, WIDTH = 300, LOW = 200;  // 20 ms a column, 6 s wide
  const FIRST = Math.round(LOW / RATE * SIZE), ROWS = SIZE / 2 - FIRST, BANDS = 32, LAGS = 60;
  const cosine = Float32Array.from({ length: SIZE / 2 }, (_, i) => Math.cos(2 * Math.PI * i / SIZE));
  const sine = Float32Array.from({ length: SIZE / 2 }, (_, i) => Math.sin(2 * Math.PI * i / SIZE));
  const hann = Float32Array.from({ length: SIZE }, (_, i) => 0.5 - 0.5 * Math.cos(2 * Math.PI * i / SIZE));
  const re = new Float32Array(SIZE), im = new Float32Array(SIZE);
  function transform(x) {  // dB from LOW up
    for (let i = 0; i < SIZE; i++) {
      let j = 0;
      for (let b = 1, k = i; b < SIZE; b <<= 1, k >>= 1) j = j << 1 | k & 1;
      re[j] = x[i] * hann[i]; im[j] = 0;
    }
    for (let half = 1; half < SIZE; half *= 2) {
      const step = SIZE / 2 / half;
      for (let from = 0; from < SIZE; from += 2 * half) for (let k = 0; k < half; k++) {
        const a = from + k, b = a + half, c = cosine[k * step], s = -sine[k * step];
        const r = re[b] * c - im[b] * s, i = re[b] * s + im[b] * c;
        re[b] = re[a] - r; im[b] = im[a] - i; re[a] += r; im[a] += i;
      }
    }
    return Float32Array.from({ length: ROWS }, (_, k) => 10 * Math.log10(re[FIRST + k] ** 2 + im[FIRST + k] ** 2 + 1e-7));
  }
  function inBands(column) {
    const sums = new Float32Array(BANDS), counts = new Float32Array(BANDS);
    for (let k = 0; k < ROWS; k++) {
      const b = Math.min(BANDS - 1, Math.floor(Math.log((FIRST + k) / FIRST) / Math.log(SIZE / 2 / FIRST) * BANDS));
      sums[b] += column[k]; counts[b]++;
    }
    return sums.map((v, b) => counts[b] ? v / counts[b] : 0);
  }

  class Track {
    constructor(name) {
      this.canvas = make('canvas', { width: WIDTH, height: ROWS, className: 'spectrogram', role: 'img', aria: { label: `${name}のスペクトログラム。下が 200Hz、上が 10000Hz、右端が今` } });
      this.box = make('figure', { className: 'spectrumBox' }, make('figcaption', null, name), this.canvas);
      this.clear();
    }
    clear() { this.past = new Float32Array(SIZE); this.columns = []; this.bands = []; this.top = -20; this.drawn = null; }
    push(samples) {
      this.past.copyWithin(0, HOP);
      this.past.set(samples, SIZE - HOP);
      const column = transform(this.past);
      this.columns.push(column); this.bands.push(inBands(column));
      if (this.columns.length > WIDTH + LAGS) { this.columns.shift(); this.bands.shift(); }
      this.top = Math.max(this.top - 0.05, Math.max(...column), -20);
    }
    draw(ink, back, late) {  // late: columns, how far this track is ahead of the other
      const context = this.canvas.getContext('2d'), image = context.createImageData(WIDTH, ROWS), end = this.columns.length - late;
      for (let x = 0; x < WIDTH; x++) {
        const column = this.columns[end - WIDTH + x];
        for (let y = 0; y < ROWS; y++) {
          const part = column ? Math.max(0, Math.min(1, 1 + (column[ROWS - 1 - y] - this.top) / 50)) ** 1.6 : 0, at = 4 * (y * WIDTH + x);
          for (let c = 0; c < 3; c++) image.data[at + c] = back[c] + (ink[c] - back[c]) * part;
          image.data[at + 3] = 255;
        }
      }
      context.putImageData(image, 0, 0);
    }
  }
  const color = name => {
    const context = make('canvas', { width: 1, height: 1 }).getContext('2d');
    context.fillStyle = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
    context.fillRect(0, 0, 1, 1);
    return context.getImageData(0, 0, 1, 1).data;
  };

  const sent = new Track('送った音'), heard = new Track('マイクで聞いた音');
  let waiting = [], flowing = false, stream = null, context = null, late = 0, checked = 0, dirty = false;
  const ui = {};

  sentSound = text => {
    if (!ui.box?.isConnected) return;
    const bytes = atob(text);
    for (let i = 0; i < bytes.length; i++) waiting.push((bytes.charCodeAt(i) - 128) / 128);
    if (waiting.length > 10000) waiting.splice(0, waiting.length - 3000);
    if (!stream) while (waiting.length >= HOP) { sent.push(waiting.splice(0, HOP)); dirty = true; }
  };
  function hear(samples) {  // the microphone's clock moves both pictures
    if (waiting.length >= 2000) flowing = true;  // some in hand, because they come in lumps
    if (waiting.length < HOP) flowing = false;
    sent.push(flowing ? waiting.splice(0, HOP) : new Float32Array(HOP));
    heard.push(samples);
    dirty = true;
    if (++checked % 25 === 0) compare();
  }
  function compare() {
    const n = 220, normal = bands => {  // louder or softer than usual for that pitch and that moment
      const part = bands.slice(), mean = new Float32Array(BANDS);
      for (const c of part) for (let b = 0; b < BANDS; b++) mean[b] += c[b] / part.length;
      return part.map(c => { const d = c.map((v, b) => v - mean[b]), m = d.reduce((a, v) => a + v, 0) / BANDS; return d.map(v => v - m); });
    };
    if (heard.bands.length < n + LAGS) { ui.verdict.textContent = '聞いている…'; return; }
    const a = normal(sent.bands.slice(-n - LAGS)), b = normal(heard.bands.slice(-n - LAGS));
    const fitAt = (x, y, lag) => {
      let xy = 0, xx = 0, yy = 0;
      for (let i = Math.max(0, -lag); i < x.length && i + lag < y.length; i++) {
        const p = x[i], q = y[i + lag];
        for (let k = 0; k < BANDS; k++) { xy += p[k] * q[k]; xx += p[k] * p[k]; yy += q[k] * q[k]; }
      }
      return xx > 1 && yy > 1 ? xy / Math.sqrt(xx * yy) : 0;
    };
    const fits = Array.from({ length: 2 * LAGS + 1 }, (_, i) => fitAt(a, b, i - LAGS));
    let best = LAGS;  // the motor cannot be heard before it was told
    for (let i = LAGS - 5; i < fits.length; i++) if (fits[i] > fits[best]) best = i;
    // a tune that repeats itself also fits a beat later: only what goes beyond that speaks against the match
    const fit = fits[best], usual = Math.max(0, ...fits.map((v, i) => Math.abs(i - best) > 8 ? v - fit * Math.max(0, fitAt(a, a, i - best)) : 0));
    const sure = fit > 0.15 && fit > 1.5 * usual;
    if (sure) late = Math.max(0, best - LAGS);
    window.lastFit = { fit, usual, late: best - LAGS, sure };
    ui.verdict.textContent = sure ? `✅ 合っている。一致 ${Math.round(fit * 100)}%。`
      : 'まだ一致が見つからない。音が鳴っていないか、部屋の音に負けている。';
  }
  async function listen() {
    if (stream) return deaf();
    ui.listen.disabled = true;  // the question about the microphone may stay open for a while
    try {
      stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
    } catch { ui.verdict.textContent = 'マイクを使えなかった。ブラウザと macOS の許可を確かめて。'; return; }
    finally { ui.listen.disabled = false; }
    context = new AudioContext({ sampleRate: RATE });
    const code = `registerProcessor('listener', class extends AudioWorkletProcessor {
      constructor() { super(); this.kept = new Float32Array(${HOP}); this.n = 0; }
      process([[x]]) { if (x) for (const v of x) { this.kept[this.n++] = v; if (this.n === ${HOP}) { this.port.postMessage(this.kept.slice()); this.n = 0; } } return true; } })`;
    const url = URL.createObjectURL(new Blob([code], { type: 'text/javascript' }));
    await context.audioWorklet.addModule(url);
    if (!stream) return;
    const ear = new AudioWorkletNode(context, 'listener');
    ear.port.onmessage = e => hear(e.data);
    context.createMediaStreamSource(stream).connect(ear);
    sent.clear(); heard.clear(); waiting = []; late = 0;
    heard.box.hidden = false;
    ui.listen.textContent = '■ マイクを止める';
    ui.verdict.textContent = '聞いている…';
  }
  function deaf() {
    stream?.getTracks().forEach(t => t.stop());
    context?.close();
    stream = context = null;
    late = 0;
    heard.box.hidden = true;
    ui.listen.textContent = '🎤 マイクで聞き比べる';
    ui.verdict.textContent = '';
  }
  function frame() {
    requestAnimationFrame(frame);
    if (stream && !ui.box.offsetParent) deaf();  // another panel is shown
    if (!dirty || !ui.box.offsetParent) return;
    dirty = false;
    const back = color('--bg');
    sent.draw(color('--on'), back, late);
    if (stream) heard.draw(color('--on'), back, 0);
  }
  spectrum = {
    place(body) {
      if (!ui.box) {
        ui.listen = make('button', { onclick: listen }, '🎤 マイクで聞き比べる');
        ui.verdict = make('p', { aria: { live: 'off' } });
        heard.box.hidden = true;
        ui.box = make('div', null, make('h3', null, '音を目で見る'), row(ui.listen), ui.verdict, sent.box, heard.box,
          make('small', null, '右端が今、横は6秒。下が低い音 (200Hz)、上が高い音 (10000Hz)。明るいほど大きい。マイクの音はこの画面の中だけで使う。'));
        requestAnimationFrame(frame);
      }
      if (ui.box.parentNode !== body) body.append(ui.box);
    },
  };
}
