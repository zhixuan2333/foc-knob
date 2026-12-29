'use strict';  // keeps the functions inside the braces to themselves
// "Follow" (feel 24): the Mac moves the knob. A clock, a dial to drag on the page, and movements that
// were recorded by hand in the free feel (6).
{
  const FREE = 6, FOLLOW = 24, LONGEST = 20000, STEP = 40;  // ms between the points of a recording
  let mode = load('followMode', 'clock'), hand = load('clockHand', 'second');
  let noon = load('clockNoon', 0);  // the shaft's own angle that is 12 o'clock
  let base = null;                  // shaft angle = turned + base; new at every start of the dial
  let aim = null, aligning = false;
  let recording = null, playing = null, made = null, wantPlay = false;
  let saved = load('motions', []);
  const ui = {};

  const nearest = (angle, to) => angle + Math.round((to - angle) / 360) * 360;
  const go = degrees => stream('G' + Math.round(degrees * 10));

  function setMode(next) {
    mode = next;
    save('followMode', mode);
    playing = null; aligning = false; aim = null;
    newest.delete('G');
    layout();
  }
  function layout() {
    ui.clock.hidden = mode !== 'clock';
    ui.drag.hidden = mode !== 'drag';
    ui.replay.hidden = mode !== 'replay';
    ui.align.textContent = aligning ? 'ここを12時にする' : '12時の向きを決める';
    ui.alignHelp.textContent = aligning ? '力を抜いた。ダイヤルを手で回して、目印を12時へ向けてから押す。'
      : '目印の向きが合っていないときに使う。次からも覚えている。';
    $('dial').classList.toggle('drag', dragging());
    if (dragging()) {
      $('dial').setAttribute('role', 'slider');
      $('dial').setAttribute('aria-label', 'ダイヤルの角度。矢印キーで動く');
      $('dial').removeAttribute('aria-labelledby');
      $('dial').tabIndex = 0;
    } else {
      $('dial').setAttribute('role', 'img');
      $('dial').setAttribute('aria-labelledby', 'feelName');
      for (const name of ['tabindex', 'aria-label', 'aria-valuenow', 'aria-valuemin', 'aria-valuemax']) $('dial').removeAttribute(name);
    }
  }
  const dragging = () => !!active && panel === motion && state?.feel === FOLLOW && mode === 'drag';

  // ---- dragging the dial on the page ----
  let grabbed = null;
  const pointerAngle = e => {
    const box = $('dial').getBoundingClientRect();
    return Math.atan2(e.clientX - box.x - box.width / 2, -(e.clientY - box.y - box.height / 2)) * 180 / Math.PI;
  };
  $('dial').addEventListener('pointerdown', e => {
    if (!dragging() || aim === null || e.button) return;
    grabbed = pointerAngle(e);
    $('dial').setPointerCapture(e.pointerId);
    $('dial').focus({ preventScroll: true });
    e.preventDefault();
  });
  $('dial').addEventListener('pointermove', e => {
    if (grabbed === null || !dragging() || aim === null) return;
    const now = pointerAngle(e);
    aim += side() * (modulo(now - grabbed + 180, 360) - 180);
    grabbed = now;
  });
  for (const name of ['pointerup', 'pointercancel']) $('dial').addEventListener(name, () => { grabbed = null; });
  $('dial').addEventListener('keydown', e => {
    const step = { ArrowRight: 6, ArrowUp: 6, ArrowLeft: -6, ArrowDown: -6, PageUp: 30, PageDown: -30 }[e.key];
    if (!step || !dragging() || aim === null) return;
    aim += step;
    e.preventDefault();
  });

  // ---- recordings: { name, points }, one angle in 0.1 degrees every 40 ms, from 0 ----
  function startRecording() {
    playing = null;
    recording = { from: null, first: null, points: [] };
    ui.message.textContent = 'ダイヤルを動かすと、記録が始まる。';
    if (state.feel !== FREE || !active) pick(FREE);
  }
  function record(t) {
    const r = recording;
    if (r.from === null) {
      r.first ??= t.turned;
      if (Math.abs(t.turned - r.first) < 1) return;
      r.from = t.ms;
      ui.message.textContent = '記録中…';
    }
    while (r.points.length * STEP <= t.ms - r.from) r.points.push(Math.round((t.turned - r.first) * 10));
    if (t.ms - r.from >= LONGEST) endRecording();
  }
  function endRecording() {
    const points = recording?.points || [];
    recording = null;
    let end = points.length;
    while (end > 2 && Math.abs(points[end - 2] - points[points.length - 1]) < 10) end--;  // the still end
    if (end < 8) { ui.message.textContent = '動きが短すぎて、記録できなかった。'; return; }
    made = points.slice(0, end);
    ui.message.textContent = `${(end * STEP / 1000).toFixed(1)}秒の動きを記録した。`;
    drawMotion();
  }
  function play(points) {
    if (points) made = points;
    recording = null;
    drawMotion();
    if (!made) return;
    mode = 'replay';
    save('followMode', mode);
    wantPlay = true;
    layout();
    if (state.feel !== FOLLOW || !active) pick(FOLLOW);
  }
  function stopPlaying(text) {
    playing = null;
    wantPlay = false;
    newest.delete('G');
    ui.message.textContent = text || '止めた。';
  }
  function replay() {  // at every "@" line
    const p = playing, now = performance.now(), length = (made.length - 1) * STEP;
    let at = now - p.began;
    if (at >= length + p.back) {
      if (!ui.loop.input.checked) return stopPlaying('終わり。');
      p.began = now;
      at = 0;
    }
    let angle;
    if (at <= length) {
      const i = Math.min(made.length - 2, Math.floor(at / STEP)), part = at / STEP - i;
      angle = made[i] + (made[i + 1] - made[i]) * part;
    } else {  // softly back to where it began, for the next round
      const part = (at - length) / p.back;
      angle = made[made.length - 1] * (1 + Math.cos(Math.PI * part)) / 2;
    }
    ui.head.setAttribute('x1', Math.min(1, at / length) * 300);
    ui.head.setAttribute('x2', Math.min(1, at / length) * 300);
    go(p.from + angle / 10);
  }
  function drawMotion() {
    if (!made) { ui.path.setAttribute('d', ''); return; }
    const low = Math.min(...made), high = Math.max(...made), size = Math.max(high - low, 50);
    ui.path.setAttribute('d', 'M' + made.map((v, i) => `${(i / (made.length - 1) * 300).toFixed(1)} ${(64 - (v - low) / size * 56).toFixed(1)}`).join('L'));
  }
  function list() {
    ui.list.replaceChildren(...saved.map((m, i) => make('li', null,
      make('button', { onclick: () => play(m.points) }, `▶ ${m.name}`),
      make('small', null, `${(m.points.length * STEP / 1000).toFixed(1)}秒`),
      make('button', { className: 'quiet', aria: { label: `${m.name} を消す` },
        onclick: () => { saved.splice(i, 1); save('motions', saved); list(); } }, '消す'))));
  }

  const motion = {
    feels: [FOLLOW, FREE], title: '時計・画面から動かす・動きの再生', drives: true,
    build(body) {
      ui.modes = choices('followMode', '何で動かすか',
        [['clock', '時計'], ['drag', '画面から'], ['replay', '動きの再生']], mode, setMode);
      ui.time = make('p', { className: 'big' });
      ui.align = make('button', {
        onclick() {
          if (aligning && state && active) { noon = state.angle / 10; save('clockNoon', noon); }
          aligning = !aligning && !!active;
          aim = null;
          newest.delete('G');
          layout();
        },
      });
      ui.alignHelp = make('small');
      ui.clock = make('div', null, ui.time,
        choices('clockHand', 'ダイヤルの針', [['second', '秒針'], ['minute', '分針']], hand,
          v => { hand = v; save('clockHand', v); aim = null; }),
        row(ui.align), ui.alignHelp);
      const nudge = (text, by) => make('button', { onclick: () => { if (aim !== null) aim += by; } }, text);
      ui.drag = make('div', null, make('p', null, '画面のダイヤルを指やマウスで回すと、本物も回る。本物を手で押すと、画面の針がずれる。'),
        row(nudge('左へ90°', -90), nudge('右へ90°', 90), nudge('1回転', 360)));
      ui.message = make('p', { aria: { live: 'polite' } }, 'ダイヤルを手で動かすと、同じ動きをくり返す。20秒まで。');
      ui.record = make('button', { onclick: () => { if (recording) endRecording(); else if (state) startRecording(); } });
      ui.play = make('button', { onclick: () => { if (playing || wantPlay) stopPlaying(); else if (state) play(); } });
      ui.loop = check('くり返す', load('motionLoop', true), v => save('motionLoop', v));
      const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
      svg.setAttribute('viewBox', '0 0 300 68');
      svg.setAttribute('class', 'graph');
      svg.setAttribute('preserveAspectRatio', 'none');
      svg.setAttribute('aria-hidden', 'true');
      svg.innerHTML = '<path></path><line y1="0" y2="68" x1="0" x2="0"></line>';
      [ui.path, ui.head] = svg.children;
      ui.name = make('input', { type: 'text', maxLength: 20, placeholder: '名前' });
      ui.save = make('button', { type: 'submit' }, '残す');
      const form = make('form', { className: 'row', onsubmit(e) {
        e.preventDefault();
        if (!made) return;
        saved = [...saved, { name: ui.name.value.trim() || `動き ${saved.length + 1}`, points: made }].slice(-8);
        save('motions', saved);
        ui.name.value = '';
        list();
      } }, make('label', null, '名前をつけて残す ', ui.name), ui.save);
      ui.list = make('ul', { className: 'saved', aria: { label: '残した動き' } });
      ui.recorder = make('div', null, ui.message, row(ui.record, ui.play, ui.loop), svg, form, ui.list);
      ui.replay = make('div', null, ui.recorder);
      body.append(ui.modes, ui.clock, ui.drag, ui.replay);
      list();
      layout();
    },
    start(s) {
      base = aim = playing = null;
      grabbed = null;
      if (s.feel === FREE) mode = 'replay';
      else recording = null;
      ui.modes.querySelectorAll('input').forEach(i => { i.checked = i.value === mode; });
      layout();
    },
    stop() {
      if (recording && recording.from !== null) endRecording();
      playing = null; base = aim = null; aligning = false; grabbed = null;
      layout();
    },
    tick(s) {
      if (s.feel === FREE) {
        if (recording && performance.now() - (this.asked || 0) > 1000) { this.asked = performance.now(); send('E1'); }
        return;
      }
      if (!shaft || performance.now() - shaft.at > 300) return;
      if (base === null) {
        // both numbers belong together only while the shaft is nearly still
        if (Math.abs(shaft.speed) > 10 && performance.now() - (this.began ??= performance.now()) < 1500) return;
        this.began = undefined;
        base = s.angle / 10 - shaft.turned;
      }
      if (mode === 'clock' && !aligning) {
        const now = new Date(), seconds = now.getSeconds();
        const angle = hand === 'second' ? seconds * 6 : (now.getMinutes() + seconds / 60) * 6;
        const to = noon + angle - base;
        aim = Math.abs(nearest(to, aim ?? shaft.turned) - shaft.turned) > 200 ? nearest(to, shaft.turned) : nearest(to, aim ?? shaft.turned);
        go(aim);
      } else if (mode === 'drag') {
        aim ??= shaft.turned;
        go(aim);
        $('dial').setAttribute('aria-valuemin', 0);
        $('dial').setAttribute('aria-valuemax', 359);
        $('dial').setAttribute('aria-valuenow', Math.round(modulo(aim + base, 360)) % 360);
      } else if (mode === 'replay') {
        if (wantPlay && made) {
          wantPlay = false;
          playing = { began: performance.now(), from: shaft.turned,
            back: ui.loop.input.checked ? Math.max(300, Math.abs(made[made.length - 1]) / 10 / 300 * 1000) : 0 };
          ui.message.textContent = '再生中…';
        }
        if (playing) replay();
      }
    },
    turn(t) { if (recording && state.feel === FREE) record(t); },
    show(s, on) {
      const free = s.feel === FREE;
      $('panelTitle').textContent = free ? '動きの記録' : motion.title;
      ui.modes.hidden = free;
      if (free) { ui.clock.hidden = ui.drag.hidden = true; ui.replay.hidden = false; }
      ui.time.textContent = new Date().toLocaleTimeString('ja-JP');
      ui.align.disabled = !on;
      ui.record.textContent = recording ? '記録を終える' : '● 記録する';
      ui.play.textContent = playing || wantPlay ? '■ 止める' : '▶ 再生';
      ui.play.disabled = !made || !!recording;
      ui.save.disabled = !made;
      ui.record.classList.toggle('on', !!recording);
    },
    view(s) {
      if (s.feel === FREE || !active) return;
      if (mode === 'clock') {
        return { angle: s.angle / 10 - noon, value: ui.time.textContent, unit: hand === 'second' ? '秒針' : '分針', mark: aligning ? 0 : null };
      }
      if (mode === 'drag' && aim !== null && base !== null) return { mark: aim + base };
      if (playing) return { unit: '再生中' };
    },
  };
  addPanel(motion);
}
