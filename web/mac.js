'use strict';  // keeps the functions inside the braces to themselves
// The Mac's own sound through the motor (mac_audio.py does the work), and the measurement that evens the
// motor out: it plays a hiss with all pitches in it, as in music (single quiet tones get stuck in the friction),
// hears it with the microphone and turns the difference into a filter.
{
  const RATE = 20000, SIZE = 1 << 17, WINDOW = 2048;  // 6.6 s
  const PITCHES = Array.from({ length: 32 }, (_, i) => Math.round(250 * (8800 / 250) ** (i / 31)));
  const useful = i => PITCHES[i] >= 330 && PITCHES[i] <= 7500;
  const ui = {};
  let measuring = false, starting = false;
  const wait = ms => new Promise(r => setTimeout(r, ms));
  const mean = list => list.reduce((a, b) => a + b, 0) / list.length;
  const spread = levels => { const l = levels.filter((_, i) => useful(i)), m = mean(l); return Math.sqrt(mean(l.map(v => (v - m) ** 2))); };

  function fft(re, im) {  // in place; the size is a power of two
    const n = re.length;
    for (let i = 1, j = 0; i < n; i++) {
      let bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) { [re[i], re[j]] = [re[j], re[i]]; [im[i], im[j]] = [im[j], im[i]]; }
    }
    for (let half = 1; half < n; half *= 2) for (let k = 0; k < half; k++) {
      const c = Math.cos(Math.PI * k / half), s = -Math.sin(Math.PI * k / half);
      for (let a = k; a < n; a += 2 * half) {
        const b = a + half, r = re[b] * c - im[b] * s, i = re[b] * s + im[b] * c;
        re[b] = re[a] - r; im[b] = im[a] - i; re[a] += r; im[a] += i;
      }
    }
  }
  function gainAt(gains, hz) {
    const at = Math.max(0, Math.min(PITCHES.length - 1, Math.log(hz / PITCHES[0]) / Math.log(PITCHES.at(-1) / PITCHES[0]) * (PITCHES.length - 1)));
    const i = Math.min(PITCHES.length - 2, Math.floor(at));
    return gains[i] + (gains[i + 1] - gains[i]) * (at - i);
  }
  function hiss(gains) {  // as loud in every octave
    const re = new Float64Array(SIZE), im = new Float64Array(SIZE);
    for (let k = Math.round(230 * SIZE / RATE); k < 9300 * SIZE / RATE; k++) {
      const hz = k * RATE / SIZE, size = 10 ** (gainAt(gains, hz) / 20) / Math.sqrt(hz), turn = 2 * Math.PI * Math.random();
      re[k] = size * Math.cos(turn); im[k] = size * Math.sin(turn);
    }
    fft(re, im);
    const rms = Math.sqrt(re.reduce((a, v) => a + v * v, 0) / SIZE);
    return Int16Array.from(re, v => 32767 * Math.max(-0.95, Math.min(0.95, 0.38 * v / rms)));
  }
  async function play(bytes) {
    for (let at = 0; at < bytes.length && measuring;) {
      const reply = await fetch('/wave', { method: 'POST', headers: { 'X-Knob': '1', 'X-Page': me }, body: bytes.slice(at, at + 4000) });
      if (reply.ok) at += 4000;
      else if (reply.status === 429) await wait(400);
      else throw Error('ボードに音を送れなかった');
    }
  }
  function listen(x, sent) {  // for every pitch: how loud it arrives (dB), and which part of it is not noise
    const n = 2 * SIZE, a = [new Float64Array(n), new Float64Array(n)], b = [new Float64Array(n), new Float64Array(n)];
    a[0].set(sent); b[0].set(x.subarray(0, n));
    fft(...a); fft(...b);
    const re = new Float64Array(n), im = new Float64Array(n);  // where both fit best
    for (let k = 0; k < n; k++) { re[k] = a[0][k] * b[0][k] + a[1][k] * b[1][k]; im[k] = a[0][k] * b[1][k] - a[1][k] * b[0][k]; }
    fft(im, re);  // swapped: backwards
    let start = 0;
    for (let i = 0; i < 2 * RATE; i++) if (Math.abs(re[i]) > Math.abs(re[start])) start = i;
    start = Math.max(0, start - 20);
    const bins = WINDOW / 2, both = new Float64Array(bins), went = new Float64Array(bins), came = new Float64Array(bins), GROUP = 8;
    let cr = new Float64Array(bins), ci = new Float64Array(bins);
    for (let w = 0, at = 0; at + WINDOW <= SIZE; w++, at += WINDOW / 2) {
      const pr = new Float64Array(WINDOW), pi = new Float64Array(WINDOW), qr = new Float64Array(WINDOW), qi = new Float64Array(WINDOW);
      for (let i = 0; i < WINDOW; i++) {
        const h = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / WINDOW);
        pr[i] = h * sent[at + i] / 32768; qr[i] = h * (x[start + at + i] || 0);
      }
      fft(pr, pi); fft(qr, qi);
      for (let k = 0; k < bins; k++) {
        cr[k] += pr[k] * qr[k] + pi[k] * qi[k]; ci[k] += pr[k] * qi[k] - pi[k] * qr[k];
        went[k] += pr[k] ** 2 + pi[k] ** 2; came[k] += qr[k] ** 2 + qi[k] ** 2;
      }
      if (w % GROUP === GROUP - 1) {  // short groups, because the clocks of motor and microphone drift apart
        for (let k = 0; k < bins; k++) both[k] += Math.hypot(cr[k], ci[k]);
        cr = new Float64Array(bins); ci = new Float64Array(bins);
      }
    }
    const width = (PITCHES[1] / PITCHES[0]) ** 0.75, levels = [], clear = [];
    for (const hz of PITCHES) {
      let power = 0, part = 0, all = 0, count = 0;
      for (let k = Math.floor(hz / width * WINDOW / RATE); k <= Math.ceil(hz * width * WINDOW / RATE) && k < bins; k++) {
        power += (both[k] / went[k]) ** 2; part += both[k] ** 2 / went[k]; all += came[k]; count++;
      }
      levels.push(10 * Math.log10(power / count + 1e-12)); clear.push(part / (all + 1e-12));
    }
    return { levels, clear, start: start / RATE };
  }
  async function measure() {
    let stream, context;
    const volume = motorSound.volume;
    measuring = true;
    try {
      stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } })
        .catch(() => { throw Error('マイクを使えなかった。ブラウザと macOS の許可を確かめて。'); });
      await send('A0');
      if (state?.mode !== 3 || state.feel !== 6) { await pick(6); openTool('mac'); await wait(900); }
      await send('O');
      await send('V100');
      context = new AudioContext({ sampleRate: RATE });
      const code = `registerProcessor('ear', class extends AudioWorkletProcessor { process([[x]]) { if (x) this.port.postMessage(x.slice()); return true; } })`;
      await context.audioWorklet.addModule(URL.createObjectURL(new Blob([code], { type: 'text/javascript' })));
      const ear = new AudioWorkletNode(context, 'ear');
      context.createMediaStreamSource(stream).connect(ear);
      const once = async (gains, text) => {
        const sent = hiss(gains), parts = [];
        ear.port.onmessage = e => parts.push(e.data);
        const began = performance.now(), clock = setInterval(() => {
          ui.message.textContent = `${text} あと ${Math.max(0, Math.ceil(SIZE / RATE + 1 - (performance.now() - began) / 1000))}秒。触らないで。`;
        }, 200);
        try { await play(new Int16Array([...sent, ...new Int16Array(3000)])); await wait(1700); /* what is still in the server and the board */ } finally { clearInterval(clock); ear.port.onmessage = null; }
        if (!measuring) throw Error('やめた。');
        const x = new Float32Array(2 * SIZE);
        parts.slice(0, 2 * SIZE / 128).forEach((p, i) => x.set(p, i * 128));
        return listen(x, sent);
      };
      const first = await once(PITCHES.map(() => 0), '測っている。'), levels = first.levels;
      window.lastMeasure = { pitches: PITCHES, ...first };
      if (first.clear.filter((v, i) => useful(i) && v > 0.05).length < 16) throw Error('音がよく聞こえなかった。部屋を静かにするか、モーターを Mac の近くに置いて。');
      const smooth = levels.map((v, i) => (levels[Math.max(0, i - 1)] + 2 * v + levels[Math.min(levels.length - 1, i + 1)]) / 4);
      const middle = mean(smooth.filter((_, i) => useful(i)));
      const earlier = load('motorLoudness', null), more = earlier === null ? '' : `大きさは前に測ったときより ${middle > earlier ? '+' : ''}${(middle - earlier).toFixed(1)} dB。`;
      save('motorLoudness', middle);
      const gains = smooth.map((v, i) => Math.max(-10, Math.min(PITCHES[i] < 300 ? 3 : 10, middle - v)));
      const second = await once(gains, '直した音を確かめている。');
      const after = second.levels.map((v, i) => v + gains[i]), was = spread(levels), is = spread(after);
      Object.assign(window.lastMeasure, { after, gains });
      draw2(levels, after);
      if (is > was - 0.3) { ui.message.textContent = `でこぼこは ±${was.toFixed(1)} dB で、直しても減らなかったので前のままにした。${more}`; return; }
      const reply = await fetch('/eq', { method: 'POST', headers: { 'X-Knob': '1' }, body: JSON.stringify(PITCHES.map((hz, i) => [hz, +gains[i].toFixed(1)])) });
      if (!reply.ok) throw Error('残せなかった。');
      ui.message.textContent = `できた。音の大きさのでこぼこ ±${was.toFixed(1)} → ±${is.toFixed(1)} dB。${more}`;
    } catch (error) { ui.message.textContent = error.message; }
    finally { measuring = false; stream?.getTracks().forEach(t => t.stop()); context?.close(); send('T0,0,0'); send('V' + volume); }
  }
  function draw2(before, after) {
    const top = Math.max(...before, ...after), line = l => 'M' + l.map((v, i) => `${(i / (l.length - 1) * 300).toFixed(1)} ${Math.min(66, 4 + (top - v) * 1.6).toFixed(1)}`).join('L');
    ui.before.setAttribute('d', line(before)); ui.after.setAttribute('d', line(after));
    ui.graph.hidden = false;
  }

  macShow = () => { starting = false; if (ui.run) show(); };
  function show() {
    if (ui.body.offsetParent) spectrum.place(ui.body);
    ui.run.textContent = motorSound.on ? '■ Mac のスピーカーに戻す' : starting ? '準備中…' : '▶ モーターから出す';
    ui.run.disabled = !state || state.busy || measuring || starting;
    ui.measure.disabled = !state || state.busy || measuring;
    ui.cancel.hidden = !measuring;
    ui.status.textContent = motorSound.error || (motorSound.on ? 'Mac の音がモーターから出ている。この画面を閉じても続く。' : 'Mac で鳴っている音を、そのままモーターから出す。');
    ui.mute.input.disabled = ui.dial.input.disabled = starting;
    ui.volume.update();
  }
  const flag = box => box.input.checked ? 1 : 0;
  const start = () => { starting = true; show(); send(`A1,${flag(ui.mute)},${load('macSound', 'loud') === 'clean' ? 1 : 0},${flag(ui.dial)}`); };

  addPanel({
    tool: 'mac', title: 'Mac の音を出す',
    build(body) {
      ui.body = body;
      ui.status = make('p', { aria: { live: 'polite' } });
      ui.run = make('button', { className: 'main', onclick: () => { if (motorSound.on) send('A0'); else start(); } });
      ui.volume = motorVolume();
      ui.dial = check('始めたら、ダイヤルを音量つまみにする', load('macDial', true), v => save('macDial', v));
      ui.character = choices('macSound', '鳴らし方', [['loud', '大きく (小さい音も持ち上げる)'], ['clean', 'きれいに (強弱を残す)']], load('macSound', 'loud'),
        v => { save('macSound', v); if (motorSound.on) send(v === 'clean' ? 'C1' : 'C0'); });
      ui.mute = check('その間は Mac のスピーカーを黙らせる', load('macMute', true), v => { save('macMute', v); if (motorSound.on) start(); });
      ui.message = make('p', { aria: { live: 'polite' } }, 'モーターを使う場所に置いてから測る。置き方で音が変わるので、動かしたらもう一度。箱に載せたときの大きさ比べにも使える。約20秒、ザーと鳴る。');
      ui.measure = make('button', { onclick: () => { measure(); show(); } }, '🎤 音を校正する');
      ui.cancel = make('button', { onclick: () => { measuring = false; } }, 'やめる');
      const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
      svg.setAttribute('viewBox', '0 0 300 68'); svg.setAttribute('class', 'graph'); svg.setAttribute('preserveAspectRatio', 'none');
      svg.innerHTML = '<path style="opacity:.35"></path><path></path>';
      [ui.before, ui.after] = svg.children;
      ui.graph = make('div', { hidden: true }, svg, make('small', null, '左が低い音、右が高い音 (250〜8800Hz)。薄い線が直す前、濃い線が直した後。'));
      body.append(ui.status, row(ui.run), ui.volume, ui.character, ui.dial, ui.mute, make('small', null, '映像より約0.1秒遅れる。低い音はほとんど出ない。'),
        make('h3', null, '音の校正'), ui.message, row(ui.measure, ui.cancel), ui.graph);
      show();
    },
    show,
  });
}
