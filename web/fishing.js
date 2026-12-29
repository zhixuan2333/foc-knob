'use strict';  // keeps the functions inside the braces to themselves
// Fishing (feel 32): the page is the fish. U = its pull, minus = it takes line (turns the knob back).
{
  const FEEL = 32, WIND = 1.5;  // metres of line in one turn
  const LIMIT = 0.9;            // the line suffers above this tension
  const FISH = [  // power 0..1, how fast it changes its mind, size in cm, how often it comes
    { name: 'アジ', power: 0.35, lively: 1.6, size: [15, 35], often: 5 },
    { name: 'イカ', power: 0.45, lively: 0.7, size: [20, 45], often: 3 },
    { name: 'タイ', power: 0.65, lively: 1.0, size: [30, 80], often: 3 },
    { name: 'カツオ', power: 0.85, lively: 1.8, size: [40, 90], often: 2 },
    { name: 'マグロ', power: 1.0, lively: 0.8, size: [100, 280], often: 1 },
    { name: '長ぐつ', power: 0.3, lively: 0, size: [24, 29], often: 1 },
  ];
  let phase = 'idle', since = 0, last = 0, turnedLast = 0, trip = null, text = '';
  let caught = load('fishCaught', {}), wanted = false;
  const ui = {};
  const between = ([a, b]) => a + Math.random() * (b - a);
  const enter = (next, say) => { phase = next; since = performance.now(); if (say) text = say; };

  function choose() {
    let at = Math.random() * FISH.reduce((sum, f) => sum + f.often, 0);
    const kind = FISH.find(f => (at -= f.often) < 0) || FISH[0], part = Math.random();
    return { kind, size: Math.round(kind.size[0] + part * part * (kind.size[1] - kind.size[0])),
      power: kind.power * (0.75 + 0.25 * part), seeds: [Math.random() * 9, Math.random() * 9] };
  }
  function begin() {
    trip = { peak: 0, away: 0, start: 0, tension: 0, strain: 0, slack: 0, tired: 0, pull: 0, sent: 0 };
    enter('cast', '強くはじいて、仕掛けを投げる。');
  }
  function end(say) {
    newest.delete('U');
    send('U0');
    if (trip) trip.pull = trip.tension = 0;
    enter('over', say);
  }
  function land() {
    const { kind, size } = trip.fish, before = caught[kind.name], record = !before || size > before.size;
    caught[kind.name] = { count: (before?.count || 0) + 1, size: Math.max(size, before?.size || 0) };
    save('fishCaught', caught);
    end(`${kind.name} ${size}cm を釣った！${before && record ? ' いちばん大きい。' : ''}`);
    stream('B80');
    chime(523, 659, 784);
    list();
  }
  function pullNow(t) {  // 0..1: quiet moments between the rushes
    const { kind, seeds, power, } = trip.fish;
    if (!kind.lively) return power;
    const wave = Math.sin(t * kind.lively * 1.7 + seeds[0]) + 0.7 * Math.sin(t * kind.lively * 2.9 + seeds[1]);
    const shake = 0.12 * Math.sin(t * 22);  // its tail
    return power * (1 - 0.6 * trip.tired) * Math.max(0.12, Math.min(1, 0.45 + 0.42 * wave + shake));
  }

  function fight(now, dt, moved) {
    trip.pull += (pullNow((now - since) / 1000) - trip.pull) * Math.min(1, dt / 0.06);
    if (now - trip.sent > 55) { trip.sent = now; stream('U' + -Math.round(trip.pull * 85)); }
    trip.away -= moved / 360 * WIND;
    const wind = Math.max(0, shaft.speed) / 720;
    const tension = trip.pull * 0.75 + wind * 0.6 * (0.5 + trip.pull);
    trip.tension += (tension - trip.tension) * Math.min(1, dt / 0.1);
    trip.strain = Math.max(0, trip.strain + (trip.tension > LIMIT ? (trip.tension - LIMIT) * 3.5 + 0.25 : -0.4) * dt);
    trip.slack = trip.tension < 0.07 ? trip.slack + dt : 0;
    trip.tired = Math.min(1, trip.tired + dt * (0.015 + 0.06 * trip.tension));
    text = trip.tension > LIMIT ? '糸が切れそう！ ゆるめて。' : trip.slack > 1 ? '糸がたるんでいる。巻いて。'
      : trip.pull > 0.55 ? '強く引いている。こらえて。' : '今のうちに右へ巻く。';
    if (trip.strain >= 1) { stream('B100'); chime(220, 165); return end('糸が切れた。'); }
    if (trip.slack > 4) return end('針が外れて、逃げられた。');
    if (trip.away > trip.start + 25) return end('糸を全部持っていかれた。');
    if (trip.away <= 0) land();
  }

  function list() {
    const rows = FISH.filter(f => caught[f.name]);
    ui.list.replaceChildren(...rows.map(f => make('li', null, make('span', null, f.name),
      make('small', null, `${caught[f.name].count}匹　最大 ${caught[f.name].size}cm`))));
    ui.none.hidden = rows.length > 0;
  }

  addPanel({
    feels: [FEEL], title: '釣り', drives: true, sounds: true,
    build(body) {
      ui.scene = drawing('0 0 320 110', '<rect class="water" y="34" width="320" height="76"></rect><path class="rod" d="M4 60L34 12"></path>'
        + '<path class="line"></path><ellipse class="fish" rx="11" ry="5"></ellipse><circle class="float" r="4"></circle>', 'sea');
      [, , ui.line, ui.fish, ui.float] = ui.scene.children;
      ui.text = make('p', { className: 'big', aria: { live: 'polite' } });
      ui.away = make('output');
      ui.tension = make('div', { className: 'bar limit' }, make('i'));
      ui.start = make('button', { className: 'main', onclick() {
        sound();
        if (phase !== 'idle' && phase !== 'over') return end('やめた。');
        wanted = true;
        if (state && state.mode !== 3) pick(FEEL);
      } });
      ui.list = make('ul', { className: 'saved', aria: { label: '釣った魚' } });
      ui.none = make('small', null, 'まだ何も釣っていない。');
      body.append(ui.text, ui.scene, make('p', { className: 'figures' }, '残り ', ui.away), make('div', null, '糸の張り', ui.tension), row(ui.start),
        make('h3', null, '釣った魚'), ui.none, ui.list);
      list();
      enter('idle', 'はじめると、仕掛けを投げられる。');
    },
    start() { last = performance.now(); turnedLast = null; },
    stop() {
      wanted = false;
      if (phase !== 'idle' && phase !== 'over') end('途中で止まった。');
    },
    tick() {
      const now = performance.now(), dt = Math.min(0.1, (now - last) / 1000);
      last = now;
      if (wanted) { wanted = false; begin(); }
      if (!shaft || now - shaft.at > 300 || !trip || phase === 'over' || phase === 'idle') return;
      const moved = turnedLast === null ? 0 : shaft.turned - turnedLast;
      turnedLast = shaft.turned;
      if (phase === 'cast') {
        trip.peak = Math.max(trip.peak, Math.abs(shaft.speed));
        if (trip.peak < 250) since = now;
        else if (now - since > 350) {
          trip.start = trip.away = 8 + Math.min(1, (trip.peak - 250) / 1500) * 20;
          trip.bite = 2500 + Math.random() * 5000;
          trip.nibble = trip.bite > 4000 ? trip.bite - 1300 : null;
          trip.fish = choose();
          enter('wait', `${trip.away.toFixed(0)}m 飛んだ。引きを待つ。`);
        }
      } else if (phase === 'wait') {
        if (trip.nibble && now - since > trip.nibble) { trip.nibble = null; stream('B25'); }
        if (now - since > trip.bite) { trip.wound = 0; stream('B100'); enter('bite', '来た！ すぐ右へ巻く！'); }
      } else if (phase === 'bite') {
        trip.wound = Math.max(0, trip.wound + moved);
        if (trip.wound > 40) enter('fight', 'かかった！');
        else if (now - since > 2200) end('遅かった。逃げられた。');
      } else if (phase === 'fight') fight(now, dt, moved);
    },
    show(s, on) {
      if (ui.text.textContent !== text) ui.text.textContent = text;
      const out = trip && ['wait', 'bite', 'fight'].includes(phase);
      ui.away.textContent = out ? `${Math.max(0, trip.away).toFixed(1)}m` : '–';
      const x = out ? 48 + Math.min(1, trip.away / 45) * 255 : 40, deep = phase === 'fight' ? 58 + 16 * trip.pull : 80;
      ui.line.setAttribute('d', `M34 12Q${(34 + x) / 2} ${phase === 'fight' ? 22 : 40} ${x} ${phase === 'fight' ? deep : 34}`);
      ui.float.setAttribute('cx', x); ui.float.setAttribute('cy', phase === 'bite' ? 40 : 34);
      ui.float.setAttribute('visibility', out && phase !== 'fight' ? 'visible' : 'hidden');
      ui.fish.setAttribute('cx', x + 9); ui.fish.setAttribute('cy', deep);
      ui.fish.setAttribute('visibility', phase === 'fight' ? 'visible' : 'hidden');
      const tension = trip ? trip.tension : 0;
      ui.tension.firstChild.style.width = Math.min(1, tension / 1.3) * 100 + '%';
      ui.tension.classList.toggle('high', tension > LIMIT);
      ui.start.textContent = phase === 'idle' ? 'はじめる' : phase === 'over' ? 'もう一度' : 'やめる';
      ui.start.disabled = !on && s.mode === 3;
    },
    view: () => trip && phase === 'fight' ? { value: Math.max(0, trip.away).toFixed(1), unit: 'm 先に魚' } : null,
  });
}
