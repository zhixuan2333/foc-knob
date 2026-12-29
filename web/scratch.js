'use strict';  // keeps the functions inside the braces to themselves
// Scratch (feel 27): the knob is a record, and the page plays the sound itself (scratch-worklet.js).
// The motor turns it like a turntable (w), the real rotation decides what is heard.
{
  const FEEL = 27, LONGEST = 20 * 60;  // s
  const ui = {};
  let openedFile = null, node = null, volume = null, starting = null, track = null, at = 0, speed = 0, running = true, driven = 0;
  let seconds = load('scratchTurn', '1.8');  // of music in one turn

  // Eight bars of drums, bass and chords: 14.4 s, one turn of 1.8 s = one bar of 4 beats.
  function builtIn(rate) {
    const beat = 0.45, bars = 8, n = Math.round(beat * 4 * bars * rate), sides = [new Float32Array(n), new Float32Array(n)];
    const add = (start, length, wave, left = 1, right = left) => {
      const from = Math.round(start * rate), count = Math.round(length * rate);
      for (let i = 0; i < count; i++) {
        const t = i / rate, v = wave(t) * Math.min(1, t / 0.002, (length - t) / 0.01), k = (from + i) % n;
        sides[0][k] += v * left; sides[1][k] += v * right;
      }
    };
    let seed = 1;
    const noise = () => (seed = seed * 16807 % 2147483647) / 1073741823.5 - 1;
    const tone = (hz, t) => Math.sin(2 * Math.PI * hz * t);
    const roots = [45, 45, 41, 43], chords = [[57, 60, 64], [57, 60, 64], [53, 57, 60], [55, 59, 62]];
    const hz = midi => 440 * 2 ** ((midi - 69) / 12);
    for (let bar = 0; bar < bars; bar++) {
      const t = bar * 4 * beat, chord = bar % 4;
      for (const b of [0, 1.5, 2]) add(t + b * beat, 0.3, u => 0.75 * Math.sin(2 * Math.PI * (48 * u - 6 * Math.exp(-u * 30) + 6)) * Math.exp(-u * 11));
      for (const b of [1, 3]) add(t + b * beat, 0.22, u => (0.32 * noise() + 0.25 * tone(190, u)) * Math.exp(-u * 20));
      for (let b = 0; b < 4; b += 0.5) add(t + b * beat, 0.05, u => 0.11 * noise() * Math.exp(-u * 70), 0.6, 1);
      for (const b of [0, 0.75, 1.5, 2.5, 3]) add(t + b * beat, 0.3, u => 0.3 * Math.tanh(2 * tone(hz(roots[chord]), u)) * Math.exp(-u * 5));
      for (const b of [0.5, 2.5]) for (const [i, note] of chords[chord].entries())
        add(t + b * beat, 0.6, u => 0.09 * (tone(hz(note), u) + 0.5 * tone(2 * hz(note), u) + 0.25 * tone(3 * hz(note), u)) * Math.exp(-u * 4), 1 - i * 0.3, 0.4 + i * 0.3);
      if (bar % 2) for (const [i, note] of [76, 74, 72, 69].entries()) add(t + (2 + i * 0.5) * beat, 0.35, u => 0.1 * tone(hz(note), u) * Math.exp(-u * 6), 0.5, 0.9);
    }
    return sides.map(side => side.map(v => Math.tanh(v)));
  }

  const ready = () => starting ??= (async () => {
    const context = sound();
    await context.audioWorklet.addModule('/scratch-worklet.js');
    node = new AudioWorkletNode(context, 'turntable', { numberOfInputs: 0, outputChannelCount: [2] });
    volume = context.createGain();
    node.connect(volume).connect(context.destination);
    node.port.onmessage = ({ data }) => { [at, speed] = data; };
    volume.gain.value = ui.volume.input.value / 100;
    node.port.postMessage({ perTurn: +seconds });
    use(builtIn(context.sampleRate), context.sampleRate, '用意した曲');
  })().catch(error => { starting = null; ui.message.textContent = `音を用意できなかった: ${error.message}`; });

  function use(tracks, rate, name) {
    const length = tracks[0].length / rate;
    track = { name, length, peaks: peaks(tracks) };
    at = 0;
    node.port.postMessage({ tracks, rate, loop: ui.loop.input.checked }, tracks.map(t => t.buffer));
    ui.message.textContent = `${name} (${clockText(length)})`;
    paint();
  }
  async function open(file) {
    if (!file) return;
    songFile = openedFile = file;
    ui.message.textContent = '読み込み中…';
    await ready();
    if (!node) return;
    try {
      const sounds = await sound().decodeAudioData(await file.arrayBuffer());
      if (sounds.duration > LONGEST) { ui.message.textContent = '長すぎる。20分までの曲にして。'; return; }
      const tracks = Array.from({ length: Math.min(2, sounds.numberOfChannels) }, (_, c) => sounds.getChannelData(c).slice());
      use(tracks, sounds.sampleRate, file.name);
    } catch { ui.message.textContent = 'このファイルは音として読めなかった。'; }
  }
  function peaks(tracks) {
    const count = 600, size = tracks[0].length / count, high = new Float32Array(count);
    for (let i = 0; i < count; i++) {
      for (let k = Math.floor(i * size), end = Math.min(tracks[0].length, Math.floor((i + 1) * size)); k < end; k += 3) {
        high[i] = Math.max(high[i], Math.abs(tracks[0][k]));
      }
    }
    const most = Math.max(0.05, ...high);
    return high.map(v => v / most);
  }
  function paint() {
    if (!track) return;
    let d = '';
    track.peaks.forEach((v, i) => { const h = Math.max(0.5, v * 28); d += `M${i + 0.5} ${32 - h}V${32 + h}`; });
    ui.wave.setAttribute('d', d);
  }
  function seek(to) {
    if (!track || !node) return;
    at = Math.max(0, Math.min(track.length - 0.05, to));
    node.port.postMessage({ seek: at });
  }

  addPanel({
    feels: [FEEL], title: 'スクラッチ', drives: true, sounds: true,
    build(body) {
      ui.message = make('p', { aria: { live: 'polite' } });
      ui.svg = drawing('0 0 600 64', '<path></path><line y1="0" y2="64" x1="0" x2="0"></line>', 'graph');
      ui.svg.setAttribute('preserveAspectRatio', 'none');
      [ui.wave, ui.head] = ui.svg.children;
      ui.place = make('div', { className: 'place', tabIndex: 0, role: 'slider', aria: { label: '曲の位置', valuemin: 0 } }, ui.svg);
      ui.place.onclick = e => { const box = ui.place.getBoundingClientRect(); if (track) seek((e.clientX - box.x) / box.width * track.length); };
      ui.place.onkeydown = e => {
        const step = { ArrowRight: 2, ArrowUp: 2, ArrowLeft: -2, ArrowDown: -2, PageUp: 15, PageDown: -15 }[e.key];
        if (step) { seek(at + step); e.preventDefault(); }
      };
      ui.file = make('input', { type: 'file', accept: 'audio/*' });
      ui.file.onchange = () => open(ui.file.files[0]);
      ui.own = make('button', { onclick: async () => { songFile = openedFile = null; ui.file.value = ''; await ready(); if (node) use(builtIn(audio.sampleRate), audio.sampleRate, '用意した曲'); } }, '用意した曲');
      ui.run = make('button', { onclick() { sound(); running = !running; driven = 0; if (!running && active) { newest.delete('w'); send('w0'); } } });
      ui.volume = slider('音量', { min: 0, max: 100, step: 5, value: load('scratchVolume', 80) }, v => v + '%');
      ui.volume.input.addEventListener('input', () => {
        save('scratchVolume', +ui.volume.input.value);
        if (volume) volume.gain.setTargetAtTime(ui.volume.input.value / 100, audio.currentTime, 0.02);
      });
      ui.loop = check('終わったら最初から', load('scratchLoop', true), v => { save('scratchLoop', v); node?.port.postMessage({ loop: v }); });
      ui.drop = make('div', { className: 'drop' }, make('label', null, '自分の曲を選ぶ ', ui.file), make('small', null, 'ここへファイルを落としてもよい。曲はこの画面の中だけで使い、どこにも送らない。'));
      body.append(ui.message, ui.place, row(ui.run, ui.own, ui.loop), ui.drop, ui.volume,
        choices('scratchTurn', '1周で動く長さ', [['1.8', '1.8秒 (本物と同じ)'], ['4', '4秒'], ['10', '10秒']], seconds, v => {
          seconds = v;
          save('scratchTurn', v);
          driven = 0;
          node?.port.postMessage({ perTurn: +v });
        }));
      const over = e => {
        if (body.hidden || !e.dataTransfer?.types.includes('Files')) return false;
        e.preventDefault();
        return true;
      };
      addEventListener('dragover', e => ui.drop.classList.toggle('over', over(e)));
      addEventListener('dragleave', e => { if (!e.relatedTarget) ui.drop.classList.remove('over'); });
      addEventListener('drop', e => { ui.drop.classList.remove('over'); if (over(e)) open(e.dataTransfer.files[0]); });
    },
    start() {
      driven = 0;
      running = true;
      ready().then(() => { if (songFile && songFile !== openedFile) open(songFile); });
    },
    stop() { send('w0'); },
    tick() {
      const now = performance.now();
      if (running && node && now - driven > 500) { driven = now; stream('w' + Math.round(360 / seconds)); }
    },
    turn(t) { node?.port.postMessage({ turn: [t.turned, t.speed, t.ms] }); },
    show(s, on) {
      const part = track ? modulo(at / track.length, 1) : 0;
      ui.head.setAttribute('x1', part * 600); ui.head.setAttribute('x2', part * 600);
      ui.place.setAttribute('aria-valuemax', Math.round(track?.length || 0));
      ui.place.setAttribute('aria-valuenow', Math.round(at));
      ui.place.setAttribute('aria-valuetext', clockText(at));
      ui.run.textContent = running ? '■ 回転を止める' : '▶ 回す';
      ui.run.disabled = !on;
    },
    view: () => track && { value: clockText(at), unit: `速さ ${(Math.abs(speed) < 0.05 ? 0 : speed).toFixed(1)}`, ring: modulo(at / track.length, 1) },
  });
}
