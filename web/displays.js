'use strict';  // keeps the functions inside the braces to themselves
// Panels that mostly show what the board does: metronome, timer, heartbeat, wheel of fortune, wind-up, scroll.
function drawing(size, html, className = '') {
  const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  svg.setAttribute('viewBox', size);
  svg.setAttribute('class', className);
  svg.setAttribute('aria-hidden', 'true');
  svg.innerHTML = html;
  return svg;
}
const radians = rpm => rpm * Math.PI / 30;

// ---- metronome ----
{
  const FEEL = 28, WORDS = [[60, 'とてもゆっくり'], [76, 'ゆっくり'], [108, '歩く速さ'], [132, 'やや速い'], [168, '速い'], [999, 'とても速い']];
  const ui = {};
  let phase = null, last = 0, count = 0;
  const change = by => { if (state) send('i' + Math.max(0, Math.min(168, state.index + by))); };
  addPanel({
    feels: [FEEL], title: 'メトロノーム',
    build(body) {
      ui.bpm = make('p', { className: 'big' });
      ui.lamps = [0, 1, 2, 3].map(() => make('i'));
      const step = by => make('button', { onclick: () => change(by), aria: { label: `${Math.abs(by)} ${by < 0 ? '遅く' : '速く'}` } }, (by > 0 ? '+' : '−') + Math.abs(by));
      body.append(ui.bpm, ui.beats = make('div', { className: 'beats', aria: { hidden: 'true' } }, ...ui.lamps),
        row(step(-10), step(-1), step(1), step(10)));
    },
    start(s, fresh) { phase = fresh ? 0 : null; last = performance.now(); count = 0; },
    stop() { phase = null; },
    tick(s) {  // the same sum as in knob.h, so that the light goes with the knock
      const now = performance.now();
      if (phase !== null) {
        phase += (now - last) / 60000 * (s.index + 40);
        if (phase >= 1) { phase %= 1; count++; }
      }
      last = now;
    },
    show(s) {
      const bpm = s.index + 40;
      ui.bpm.textContent = `${bpm} BPM ${WORDS.find(([to]) => bpm < to)[1]}`;
      ui.beats.hidden = phase === null;
      ui.lamps.forEach((lamp, i) => lamp.classList.toggle('lit', phase !== null && count > 0 && phase < 0.25 && (count - 1) % 4 === i));
      for (const b of ui.bpm.parentNode.querySelectorAll('button')) b.disabled = !active;
    },
  });
}

// ---- the timer that keeps real time ----
{
  const ui = {}, title = document.title;
  let last = null, rung = 0;
  const left = s => Math.max(0, s.index + s.x / 60);  // minutes
  addPanel({
    feels: [29], title: '本物のタイマー', sounds: true,
    build(body) {
      ui.left = make('p', { className: 'big', role: 'timer' });
      ui.done = make('p', { aria: { live: 'assertive' } });
      ui.bar = make('div', { className: 'bar', aria: { hidden: 'true' } }, make('i'));
      ui.set = row(...[1, 3, 5, 10, 25, 45].map(n => make('button', { onclick: () => { sound(); send('i' + n); } }, `${n}分`)));
      body.append(ui.left, ui.bar, ui.done, ui.set, make('small', null, 'ダイヤルを巻いて手を離すか、ボタンで決める。画面を閉じても、ダイヤルは進む。'));
    },
    start() { last = null; },
    stop() { last = null; rung = 0; document.title = title; ui.done.textContent = ''; },
    tick(s) {
      const now = left(s);
      if (last !== null && last > 0 && now === 0 && last < 0.2 && Math.abs(s.rpm) < 15) {
        rung = 5;
        ui.done.textContent = '時間！';
      }
      if (now > 0) { rung = 0; ui.done.textContent = ''; }
      if (rung && performance.now() - (this.rang || 0) > 1100) { this.rang = performance.now(); rung--; chime(988, 1319, 988); }
      last = now;
      document.title = now > 0 ? `${clockText(now * 60)} 残り` : ui.done.textContent || title;
    },
    show(s) {
      ui.left.textContent = `残り ${clockText(left(s) * 60)}`;
      ui.bar.firstChild.style.width = left(s) / 60 * 100 + '%';
      for (const b of ui.set.children) b.disabled = !active;
    },
  });
}

// ---- heartbeat ----
{
  const ui = {};
  let rate = 60, phase = 0, last = 0, fresh = false;
  addPanel({
    feels: [30], title: '心拍',
    build(body) {
      ui.heart = drawing('0 0 100 90', '<path d="M50 86C20 62 5 45 5 27 5 13 16 4 28 4c9 0 17 5 22 14C55 9 63 4 72 4c12 0 23 9 23 23 0 18-15 35-45 59z"/>', 'heart');
      ui.rate = make('p', { className: 'big' });
      body.append(ui.heart, ui.rate, make('small', null, '数は、ダイヤルを回した速さから計算した目安。'));
    },
    start(s, began) { rate = 60; phase = 0; last = performance.now(); fresh = began; },
    tick(s) {  // the same sum as in knob.h
      const now = performance.now(), dt = Math.min(0.2, (now - last) / 1000);
      last = now;
      const wanted = 60 + 110 * Math.min(1, Math.abs(radians(s.rpm)) / 15) - rate;
      rate += wanted * Math.min(1, (wanted > 0 ? 0.7 : 0.25) * dt);
      phase = (phase + rate / 60 * dt) % 1;
    },
    show() {
      ui.rate.textContent = active ? `約 ${Math.round(rate)} 回/分` : '止まっている';
      ui.heart.classList.toggle('beat', !!active && (phase < 0.14 || phase > 0.32 && phase < 0.42));
    },
    view: () => ({ value: Math.round(rate), unit: '回/分' }),
  });
}

// ---- wheel of fortune ----
{
  const SLOTS = 24, START = ['大吉', '中吉', '小吉', '吉', '末吉', '凶'];
  const ui = {};
  let labels = load('wheelLabels', START), spun = false, still = 0, turning = 0, top = 0;
  const at = slot => labels[Math.floor(slot * labels.length / SLOTS)];
  function draw() {
    const point = (slot, r) => { const a = (slot - 0.5) / SLOTS * 2 * Math.PI; return `${(r * Math.sin(a)).toFixed(2)} ${(-r * Math.cos(a)).toFixed(2)}`; };
    ui.sectors.replaceChildren();
    const n = labels.length;
    labels.forEach((text, i) => {
      const from = Math.ceil(i * SLOTS / n), to = Math.ceil((i + 1) * SLOTS / n), middle = ((from + to) / 2 - 0.5) / SLOTS * 360;
      const path = document.createElementNS('http://www.w3.org/2000/svg', 'path');
      path.setAttribute('d', `M0 0L${point(from, 100)}A100 100 0 ${to - from > SLOTS / 2 ? 1 : 0} 1 ${point(to, 100)}Z`);
      path.setAttribute('class', `sector tone${n % 2 && i === n - 1 ? 2 : i % 2}`);
      const word = document.createElementNS('http://www.w3.org/2000/svg', 'text');
      word.textContent = text.length > 6 ? text.slice(0, 5) + '…' : text;
      word.setAttribute('transform', `rotate(${middle}) translate(0 -62)` + (n > 8 ? ' rotate(-90)' : ''));
      word.setAttribute('font-size', Math.min(16, 78 / Math.max(3, word.textContent.length)));
      ui.sectors.append(path, word);
    });
    for (let i = 0; i < SLOTS; i++) {
      const [x, y] = point(i, 97).split(' '), peg = document.createElementNS('http://www.w3.org/2000/svg', 'circle');
      peg.setAttribute('cx', x); peg.setAttribute('cy', y); peg.setAttribute('r', 1.8); peg.setAttribute('class', 'peg');
      ui.sectors.append(peg);
    }
  }
  addPanel({
    feels: [23], title: 'ルーレット', sounds: true,
    build(body) {
      const svg = drawing('-106 -112 212 218', '<g></g><path class="needle" d="M-7 -111L7 -111L0 -92Z"></path>', 'wheel');
      ui.sectors = svg.firstChild;
      ui.result = make('p', { className: 'big', aria: { live: 'polite' } }, 'はじいて回す。');
      ui.text = make('textarea', { rows: 6, value: labels.join('\n') });
      ui.text.oninput = () => {
        const typed = ui.text.value.split('\n').map(t => t.trim()).filter(Boolean).slice(0, 12);
        labels = typed.length ? typed : START;
        save('wheelLabels', labels);
        draw();
      };
      body.append(make('div', { className: 'wheelRow' }, svg, make('div', null, ui.result,
        make('label', null, '書いてあること (1行に1つ、12まで)', ui.text),
        make('small', null, '2・3・4・6・8・12個なら、どれも同じ広さになる。'))));
      draw();
    },
    start() { spun = false; },
    tick(s) {
      const now = performance.now();
      turning += (s.index * 15 + s.x / 10 - turning) * (matchMedia('(prefers-reduced-motion: reduce)').matches ? 1 : 0.6);
      if (Math.abs(s.rpm) > 40) { if (!spun) ui.result.textContent = '…'; spun = true; }
      const place = modulo(-s.index, SLOTS);
      if (Math.abs(s.rpm) > 1 || place !== top) still = now;
      top = place;
      if (spun && now - still > 600) {
        spun = false;
        ui.result.textContent = `「${at(top)}」に止まった`;
        chime(659, 880);
      }
    },
    show() { ui.sectors.setAttribute('transform', `rotate(${(turning * side()).toFixed(2)})`); },
    view: () => { const text = at(top); return { value: text.length > 6 ? text.slice(0, 5) + '…' : text, unit: '' }; },
  });
}

// ---- wind-up ----
{
  const FULL = 3, ui = {};  // turns
  let most = 0;
  const spiral = turns => {
    const points = [];
    for (let a = 0; a <= 4.5 * 360; a += 12) {
      const r = 8 + (a / 1620) * (88 - 11 * Math.min(turns, 4)), t = (a + turns * 360) * Math.PI / 180;
      points.push(`${(r * Math.cos(t)).toFixed(1)} ${(r * Math.sin(t)).toFixed(1)}`);
    }
    return 'M' + points.join('L');
  };
  addPanel({
    feels: [31], title: 'ゼンマイ',
    build(body) {
      const svg = drawing('-100 -100 200 200', '<path class="spring"></path>', 'coil');
      ui.path = svg.firstChild;
      ui.turns = make('p', { className: 'big' });
      ui.bar = make('div', { className: 'bar', aria: { hidden: 'true' } }, make('i'));
      ui.most = make('p');
      body.append(svg, ui.turns, ui.bar, ui.most);
    },
    start() { most = 0; },
    show(s) {
      const turns = Math.abs(s.x) / 3600;
      most = Math.max(most, turns);
      ui.path.setAttribute('d', spiral(turns));
      ui.turns.textContent = `${turns.toFixed(1)} 回転 巻いてある`;
      ui.bar.firstChild.style.width = Math.min(1, turns / FULL) * 100 + '%';
      ui.most.textContent = `いちばん巻いたとき ${most.toFixed(1)} 回転。${FULL}回転でいっぱい。`;
    },
    view: s => ({ value: (Math.abs(s.x) / 3600).toFixed(1), unit: '回転' }),
  });
}

// ---- scroll ----
{
  const ui = {};
  const tell = () => { if (active) send(`Y${ui.speed.input.value},${ui.back.input.checked ? 1 : 0}`); };
  addPanel({
    feels: [26], title: 'スクロール',
    build(body) {
      ui.denied = make('div', { className: 'ask', role: 'status' },
        make('p', null, 'macOS がスクロールを許していない。「システム設定 → プライバシーとセキュリティ → アクセシビリティ」で、start.command を動かしているアプリ (ふつうは「ターミナル」) をオンにする。オンにすれば、数秒でここが変わる。変わらないときは start.command を開き直す。'),
        make('a', { href: 'x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility' }, 'アクセシビリティの設定を開く'));
      ui.ok = make('p', null, '動かしたいウィンドウの上にポインタを置いて、ダイヤルを回す。この感触の間だけ動く。');
      ui.speed = slider('1回転で動く量', { min: 200, max: 4000, step: 100, value: load('scrollSpeed', 1200) }, v => v + ' px');
      ui.speed.input.addEventListener('change', () => { save('scrollSpeed', +ui.speed.input.value); tell(); });
      ui.back = check('向きを逆にする', load('scrollBack', false), v => { save('scrollBack', v); tell(); });
      body.append(ui.denied, ui.ok, ui.speed, ui.back);
    },
    start() { tell(); },
    show(s, on) {
      ui.denied.hidden = !on || !scrolling || scrolling.allowed;
      ui.ok.hidden = !ui.denied.hidden;
    },
  });
}
