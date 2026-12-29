'use strict';  // keeps the functions inside the braces to themselves
// The motor as a loudspeaker. Files and tunes go out as sound (20000 samples a second, made by motor-audio.js,
// to /wave), the small keyboard as single notes (T).
{
  const RATE = 20000, CHUNK = 4000, WAITING = 15000;  // samples; the server takes up to 20000
  // note:beats, the second voice is the left hand. All of them are in the public domain.
  const TUNES = [
    ['きらきら星', 110, ['C5:1 C5:1 G5:1 G5:1 A5:1 A5:1 G5:2 F5:1 F5:1 E5:1 E5:1 D5:1 D5:1 C5:2 G5:1 G5:1 F5:1 F5:1 E5:1 E5:1 D5:2 G5:1 G5:1 F5:1 F5:1 E5:1 E5:1 D5:2 C5:1 C5:1 G5:1 G5:1 A5:1 A5:1 G5:2 F5:1 F5:1 E5:1 E5:1 D5:1 D5:1 C5:2',
      'C4+E4+G4:4 F3+A3+C4:2 C4+E4:2 F3+A3:2 C4+E4:2 G3+B3:2 C4+E4:2 C4+E4:2 F3+A3:2 C4+E4:2 G3+B3:2 C4+E4:2 F3+A3:2 C4+E4:2 G3+B3:2 C4+E4+G4:4 F3+A3+C4:2 C4+E4:2 F3+A3:2 C4+E4:2 G3+B3:2 C4+E4:2']],
    ['歓喜の歌', 120, ['E5:1 E5:1 F5:1 G5:1 G5:1 F5:1 E5:1 D5:1 C5:1 C5:1 D5:1 E5:1 E5:1.5 D5:.5 D5:2 E5:1 E5:1 F5:1 G5:1 G5:1 F5:1 E5:1 D5:1 C5:1 C5:1 D5:1 E5:1 D5:1.5 C5:.5 C5:2',
      'C4+E4+G4:4 G3+B3+D4:4 C4+E4+G4:4 C4+E4:2 G3+B3:2 C4+E4+G4:4 G3+B3+D4:4 C4+E4+G4:4 G3+B3:2 C4+E4:2']],
    ['さくらさくら', 84, ['A5:1 A5:1 B5:2 A5:1 A5:1 B5:2 A5:1 B5:1 C6:1 B5:1 A5:1 B5:.5 A5:.5 F5:2 E5:1 C5:1 E5:1 F5:1 E5:1 E5:.5 C5:.5 B4:2',
      'A3+E4:4 A3+E4:4 A3+E4:4 F3+C4:4 A3+E4:4 E3+B3:4']],
    ['エリーゼのために', 144, ['E6:.5 D#6:.5 E6:.5 D#6:.5 E6:.5 B5:.5 D6:.5 C6:.5 A5:1 R:.5 C5:.5 E5:.5 A5:.5 B5:1 R:.5 E5:.5 G#5:.5 B5:.5 C6:1 R:.5 E5:.5 E6:.5 D#6:.5 E6:.5 D#6:.5 E6:.5 B5:.5 D6:.5 C6:.5 A5:1 R:.5 C5:.5 E5:.5 A5:.5 B5:1 R:.5 E5:.5 C6:.5 B5:.5 A5:2',
      'R:4 A3:.5 E4:.5 A4:.5 R:1.5 E3:.5 E4:.5 G#4:.5 R:1.5 A3:.5 E4:.5 A4:.5 R:4.5 A3:.5 E4:.5 A4:.5 R:1.5 E3:.5 E4:.5 G#4:.5 R:1.5 A3:.5 E4:.5 A4:1']],
    ['メヌエット', 132, ['D6:1 G5:.5 A5:.5 B5:.5 C6:.5 D6:1 G5:1 G5:1 E6:1 C6:.5 D6:.5 E6:.5 F#6:.5 G6:1 G5:1 G5:1 C6:1 D6:.5 C6:.5 B5:.5 A5:.5 B5:1 C6:.5 B5:.5 A5:.5 G5:.5 F#5:1 G5:.5 A5:.5 B5:.5 G5:.5 A5:3',
      'G3+B3+D4:2 A3:1 B3:3 C4:3 B3:3 A3:3 G3:3 D4:1 B3:1 G3:1 D4:3']],
  ];
  const NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  const KEYS = 'awsedftgyhujkolp';  // computer keys, from C upwards
  const DO = ['ド', 'ド#', 'レ', 'レ#', 'ミ', 'ファ', 'ファ#', 'ソ', 'ソ#', 'ラ', 'ラ#', 'シ'];
  const hertz = midi => Math.round(440 * 2 ** ((midi - 69) / 12));
  const midi = name => NAMES.indexOf(name.slice(0, -1)) + 12 * (+name.slice(-1) + 1);
  let song = null;      // { name, samples: 20000 a second }
  let loadedFile = null, busy = false, job = 0;
  let playing = false, from = 0, sent = 0, posting = false, report = null;  // from, sent: places in the samples
  let at = 0, ending = 0;
  let held = null;      // { note, until }
  let octave = 5;
  const ui = {}, keys = new Map();
  const force = () => Math.round(100 * (motorSound.volume / 100) ** 1.7);  // as the server does with the rest

  // ---- sound from files and tunes ----
  function render(name, message, transfer = []) {  // in a worker, because it takes a second or two
    const mine = ++job, worker = new Worker('/motor-audio.js');
    busy = true;
    ui.message.textContent = `${name} を準備中…`;
    const done = error => { worker.terminate(); if (mine === job) busy = false; if (error && mine === job) ui.message.textContent = `使えなかった: ${error}`; };
    return new Promise(result => {
      worker.onerror = () => { done('計算に失敗した'); result(false); };
      worker.onmessage = ({ data }) => {
        done(data.error);
        if (data.error || mine !== job) return result(false);
        song = { name, samples: data.samples };
        at = 0;
        ui.message.textContent = name;
        result(true);
      };
      fetch('/eq').then(r => r.json()).then(eq => eq.taps, () => null).then(taps => worker.postMessage({ ...message, taps }, transfer));
    });
  }
  async function playTune([name, beat, voices]) {
    quiet();
    loadedFile = null;
    if (await render(name, { tune: { beat, voices } })) play(0);
  }
  async function openFile(file, start) {
    if (!file) return;
    quiet();
    loadedFile = file;
    let message, transfer = [];
    try {
      const data = await file.arrayBuffer();
      if (new TextDecoder('latin1').decode(data.slice(0, 4)) === 'MThd') message = { midi: new Uint8Array(data) };
      else {
        ui.message.textContent = '読み込み中…';
        songFile = file;  // the record can play it too
        const sounds = await new OfflineAudioContext(1, 1, 48000).decodeAudioData(data);
        if (sounds.duration > 20 * 60) throw 0;
        const tracks = Array.from({ length: Math.min(2, sounds.numberOfChannels) }, (_, c) => sounds.getChannelData(c).slice());
        message = { tracks, rate: sounds.sampleRate, presence: ui.presence.input.checked };
        transfer = tracks.map(t => t.buffer);
      }
    } catch (error) {
      ui.message.textContent = error === 0 ? '長すぎる。20分までの曲にして。' : 'このファイルは音として読めなかった。';
      return;
    }
    if (loadedFile === file && await render(file.name, message, transfer) && start) play(0);
  }
  function play(place) {
    if (!song || !active) return;
    release();
    from = sent = at = Math.max(0, Math.min(song.samples.length - 1, Math.round(place)));
    playing = true;
    ending = 0;
    const clear = posting = Promise.resolve(posting).then(() => send('T0,0,0')).then(() => {  // counts from 0 again
      report = null;
      if (posting === clear) posting = null;
    });
  }
  function quiet() {
    if (playing) { send('T0,0,0'); if (posting) posting.then(() => { if (!playing) send('T0,0,0'); }); }
    playing = false;
    release();
  }
  function seek(place) {
    at = Math.max(0, Math.min(song.samples.length - 1, place));
    if (!playing) return;
    quiet();
    const wanted = at;
    play(wanted);
  }
  function feed() {
    const now = performance.now(), end = song.samples.length + RATE / 4;  // a little silence: the board starts at half full
    // before the first report: nothing has been played
    const gone = report ? report.taken - report.level + (now - report.at) / 1000 * RATE : 0;
    const heard = Math.max(0, Math.min(sent - from, gone));
    at = Math.min(song.samples.length, from + heard);
    if (sent >= end) {
      ending ||= now + (sent - from - heard) / RATE * 1000 + 200;
      if (now > ending) { playing = false; at = 0; }
      return;
    }
    const waiting = report ? sent - from - report.taken - (now - report.at) / 1000 * RATE : sent - from;
    if (posting || waiting > WAITING - CHUNK) return;
    const count = Math.min(CHUNK, end - sent), bytes = toBytes(song.samples, sent, count);
    const post = posting = fetch('/wave', { method: 'POST', headers: { 'X-Knob': '1', 'X-Page': me }, body: bytes, signal: AbortSignal.timeout(3000) })
      .then(reply => { if (reply.ok) sent += count; else if (reply.status !== 429) playing = false; }, () => { playing = false; })
      .finally(() => { if (posting === post) posting = null; });
  }
  waveReport = data => {
    report = { ...data, at: performance.now() };
    if (data.error && playing) { playing = false; ui.message.textContent = data.error; }
  };

  // ---- the keyboard ----
  function light(note) { for (const [n, key] of keys) key.classList.toggle('down', n === note); }

  function press(note) {
    if (!active || held?.note === note) return;
    if (playing) quiet(); else if (held) send('T0,0,0');
    held = { note, until: 0 };
    hold();
    light(note);
  }
  function hold() {  // one long note, renewed while the key is down
    const now = performance.now();
    if (held.until - now > 100) return;
    held.until = Math.max(now, held.until) + 1500;
    send(`T${hertz(held.note)},1500,${force()}`);
  }
  function release(note) {
    if (!held || note !== undefined && held.note !== note) return;
    held = null;
    send('T0,0,0');
    light(null);
  }

  function piano() {
    keys.clear();
    const white = [], black = [];
    for (let i = 0; i <= 16; i++) {
      const note = 12 * (octave + 1) + i, dark = NAMES[i % 12].includes('#');
      const key = make('button', { className: dark ? 'black' : 'white', aria: { label: DO[i % 12] } },
        make('span', null, KEYS[i]?.toUpperCase() || ''));
      if (dark) key.style.left = `${white.length * 10}%`;
      key.onpointerdown = e => { key.setPointerCapture(e.pointerId); press(note); };
      key.onpointerup = key.onpointercancel = key.onlostpointercapture = () => release(note);
      key.onkeydown = e => { if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) { press(note); e.preventDefault(); } };
      key.onkeyup = key.onblur = () => release(note);
      keys.set(note, key);
      (dark ? black : white).push(key);
    }
    ui.piano.replaceChildren(...white, ...black);
  }
  const computerKey = e => {
    if (!active || panel?.tool !== 'sing' || e.metaKey || e.ctrlKey || e.altKey || e.target.matches('input[type=text], textarea')) return null;
    const i = KEYS.indexOf(e.key.toLowerCase());
    return i < 0 || e.key.length > 1 ? null : 12 * (octave + 1) + i;
  };
  document.addEventListener('keydown', e => { const note = computerKey(e); if (note !== null && !e.repeat) press(note); });
  document.addEventListener('keyup', e => { const note = computerKey(e); if (note !== null) release(note); });
  addEventListener('blur', () => release());

  addPanel({
    tool: 'sing', title: 'モーターで歌う', drives: true, anyFeel: true,
    build(body) {
      ui.body = body;
      ui.off = make('div', { className: 'ask' }, make('p', null, 'ダイヤルが動いている間だけ鳴る。'),
        make('button', { onclick: async () => { await pick(6); openTool('sing'); } }, '「力なし」で入れる'));
      ui.message = make('p', { aria: { live: 'polite' } }, '曲を選ぶ。');
      ui.time = make('output');
      ui.place = make('input', { type: 'range', min: 0, max: 1000, value: 0, aria: { label: '曲の位置' } });
      ui.place.onchange = () => { if (song) seek(ui.place.value / 1000 * song.samples.length); ui.place.blur(); };
      ui.run = make('button', { className: 'main', onclick: () => { if (playing) { const stay = at; quiet(); at = stay; } else play(at); } });
      ui.songs = make('div', { className: 'row' }, ...TUNES.map(tune => make('button', { onclick: () => playTune(tune) }, `♪ ${tune[0]}`)));
      ui.file = make('input', { type: 'file', accept: 'audio/*,.mid,.midi' });
      ui.file.onchange = () => openFile(ui.file.files[0], true);
      ui.shared = make('button', { onclick: () => openFile(songFile, true) });
      ui.presence = check('高い音をはっきりさせる', load('singPresence', true), v => {
        save('singPresence', v);
        if (loadedFile && songFile === loadedFile) openFile(loadedFile, playing);
      });
      ui.volume = motorVolume();
      ui.piano = make('div', { className: 'piano', role: 'group', aria: { label: '鍵盤' } });
      piano();
      body.append(ui.off, ui.message,
        make('label', { className: 'slide' }, '位置 ', ui.time, ui.place), row(ui.run, ui.shared), ui.volume,
        make('h3', null, '用意した曲'), ui.songs,
        make('h3', null, '自分の曲'), make('label', null, '音楽か MIDI のファイル ', ui.file), ui.presence,
        make('small', null, 'モーターは小さく粗いスピーカー。低い音はほとんど出ない。曲はこの Mac の外へ出ない。'),
        make('h3', null, '鍵盤'), choices('octave', '鍵盤の高さ', [['4', '低い'], ['5', 'ふつう'], ['6', '高い']], '5',
        v => { release(); octave = +v; piano(); }), ui.piano,
        make('small', { className: 'keyHelp' }, 'パソコンのキーでも弾ける。1度に1音だけ。「力なし」がいちばんきれいに鳴る。'));
    },
    stop() { quiet(); },
    tick() { if (playing) feed(); if (held) hold(); },
    show(s, on) {
      spectrum.place(ui.body);
      ui.volume.update();
      ui.off.hidden = s.mode === 3;
      for (const b of ui.songs.children) b.disabled = !on || busy;
      ui.run.disabled = !on || !song || busy;
      ui.run.textContent = playing ? '■ 止める' : '▶ 鳴らす';
      ui.shared.hidden = !songFile || songFile === loadedFile;
      ui.shared.textContent = songFile ? `スクラッチの曲「${songFile.name.slice(0, 20)}」` : '';
      ui.file.disabled = !on || busy;
      ui.place.disabled = !song;
      if (document.activeElement !== ui.place) ui.place.value = song ? at / song.samples.length * 1000 : 0;
      ui.time.textContent = song ? `${clockText(at / RATE)} / ${clockText(song.samples.length / RATE)}` : '–';
      ui.piano.classList.toggle('off', !on);
    },
  });
}
