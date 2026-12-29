'use strict';  // keeps the functions inside the braces to themselves
// Safe (feel 25): three numbers to find by touch. Only the number being looked for is told to the board (H).
{
  const FEEL = 25, STAGES = 3, HOLD = 1000;
  let game = null, wanted = false, best = load('safeBest', null), result = '';
  const ui = {};
  const place = s => modulo(s.index, 100);
  const seconds = ms => (ms / 1000).toFixed(1) + '秒';

  function secret(now, before) {
    for (;;) {
      const n = Math.floor(Math.random() * 100);
      if ([now, ...before].every(other => Math.min(modulo(n - other, 100), modulo(other - n, 100)) >= 12)) return n;
    }
  }
  function begin(s) {
    wanted = false;
    result = '';
    game = { opened: [], secret: secret(place(s), []), began: performance.now(), told: 0, still: 0, at: null };
  }
  function open(s) {
    game.opened.push(game.secret);
    stream('B80');
    if (game.opened.length < STAGES) {
      chime(660, 880);
      game.secret = secret(place(s), game.opened);
      game.told = 0;
      result = `${game.opened.length}つ目が開いた。`;
      return;
    }
    chime(523, 659, 784, 1047);
    const time = performance.now() - game.began, first = best === null || time < best;
    if (first) { best = time; save('safeBest', best); }
    result = `金庫が開いた！ ${seconds(time)}${first ? '。最高記録' : ''}`;
    game.over = time;
    send('H-1');
  }

  addPanel({
    feels: [FEEL], title: '金庫破り', drives: true, sounds: true,
    build(body) {
      ui.lamps = Array.from({ length: STAGES }, (_, i) => make('li', null, `${i + 1}`));
      ui.time = make('output');
      ui.best = make('output');
      ui.message = make('p', { aria: { live: 'polite' } });
      ui.start = make('button', { className: 'main', onclick() {
        sound();
        if (game && !game.over) { game = null; result = 'やめた。'; send('H-1'); return; }
        wanted = true;
        if (state && state.mode !== 3) pick(FEEL);
      } });
      body.append(make('p', null, '100目盛りのうち、1か所だけ手応えが違う。そこで1秒止めると開く。3つ見つけたら勝ち。'),
        make('ol', { className: 'lamps', aria: { label: '開いた数' } }, ...ui.lamps),
        make('p', { className: 'figures' }, '時間 ', ui.time, '　最高 ', ui.best), ui.message, row(ui.start));
    },
    stop() {
      if (game && !game.over) result = '途中で止まった。';
      game = null;
      wanted = false;
      send('H-1');
    },
    tick(s) {
      const now = performance.now();
      if (wanted) begin(s);
      if (!game || game.over) return;
      const moved = place(s) !== game.at;
      if (moved) { game.at = place(s); game.still = now; }
      // Again while it is turned, in case the board was reset. Not at rest: it would keep the board's 5 minute stop away.
      if (!game.told || moved && now - game.told > 2000) { game.told = now; stream('H' + game.secret); }
      if (game.at === game.secret && now - game.still > HOLD) open(s);
    },
    show(s, on) {
      const opened = game ? game.opened.length : 0;
      ui.lamps.forEach((lamp, i) => {
        lamp.className = i < opened ? 'open' : '';
        lamp.setAttribute('aria-label', `${i + 1}つ目 ${i < opened ? '開いた' : 'まだ'}`);
      });
      ui.time.textContent = game ? seconds(game.over || performance.now() - game.began) : '–';
      ui.best.textContent = best === null ? '–' : seconds(best);
      if (ui.message.textContent !== result) ui.message.textContent = result;
      ui.start.textContent = game && !game.over ? 'やめる' : game ? 'もう一度' : 'はじめる';
      ui.start.disabled = !on && s.mode === 3;
    },
    view: () => game && !game.over ? { unit: `${game.opened.length + 1}つ目を探す` } : null,
  });
}
