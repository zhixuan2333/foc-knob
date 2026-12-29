// The panel that changes with the chosen feel. Each feature calls addPanel once:
//   feels / tool   when it is shown
//   build(body)    makes its controls, once
//   start(s, fresh) stop()  it may drive the motor from now on / no longer. fresh: the board began just now,
//                  and not before this page was opened
//   tick(s)        every "@" line (25 a second) in between. Features take their time from here and not from
//                  timers, so nothing is sent to a board that is silent, and it goes on in a hidden page.
//   turn(t)        every "#" line (100 a second) in between
//   view(s)        what the dial on the page shows, see draw()
//   drives         moves the motor: stops when the page is hidden for long, one page at a time
//   anyFeel        goes on when the feel changes
const panels = [];
const HIDDEN_LIMIT = 120000;  // ms
let panel = null, tool = '', active = '', hiddenSince = 0, asleep = false;
let shaft = null;  // the last "#" line: { turned, speed (degrees), index, ms (server's clock), at (page's clock) }
let songFile = null;         // the audio file the person chose; the record and the motor share it
let waveReport = () => { };  // set by sing.js
let macShow = () => { };     // set by mac.js
let macReport;
let motorSound = { on: false, mute: true, clean: false, volume: 100, knob: false, error: '' };  // "mac" events
let scrolling = null, seen = false, restart = false;

function addPanel(p) { panels.push(p); }

// make('button', { onclick }, 'text', child…)
function make(tag, properties, ...children) {
  const { aria, ...rest } = properties || {}, element = Object.assign(document.createElement(tag), rest);
  for (const [name, value] of Object.entries(aria || {})) element.setAttribute('aria-' + name, value);
  element.append(...children);
  return element;
}
const row = (...children) => make('div', { className: 'row' }, ...children);
function slider(text, properties, show) {
  const out = make('output'), input = make('input', { type: 'range', aria: { label: text }, ...properties });
  // An output inside a label takes the label for itself, so the input has its own name.
  // The order matters: a value outside the standard 0..100 is cut off before min and max are set
  if (properties.value !== undefined) input.value = properties.value;
  const label = make('label', { className: 'slide' }, text + ' ', out, input);
  input.addEventListener('input', label.show = () => { out.textContent = show(+input.value); });
  label.show();
  label.input = input;
  return label;
}
function choices(name, title, options, chosen, changed) {
  const set = make('fieldset', { className: 'choices' }, make('legend', null, title));
  for (const [value, text] of options) {
    const input = make('input', { type: 'radio', name, value, checked: value === chosen });
    input.onchange = () => changed(value);
    set.append(make('label', null, input, ' ' + text));
  }
  return set;
}
function check(text, checked, changed) {
  const input = make('input', { type: 'checkbox', checked });
  input.onchange = () => changed(input.checked);
  const label = make('label', { className: 'check' }, input, text);
  label.input = input;
  return label;
}
// How loud the motor plays; every panel that has it shows the same value. The dial can change it too.
const VOLUME_FEEL = 21, volumeRows = [];
function motorVolume() {
  const level = slider('音の大きさ', { min: 0, max: 100, step: 2, value: motorSound.volume }, v => v + '%');
  level.input.oninput = () => stream('V' + level.input.value);
  const dial = make('button', { onclick: async () => { if (!mine()) await send('O'); send('L'); } }, '🎛 ダイヤルで音量を変える');
  const line = make('div', null, level, row(dial), make('small', null, 'カチッと1回で 2%。止めている間、音はほとんど変わらない。'));
  line.update = () => {
    if (document.activeElement !== level.input || motorSound.knob) { level.input.value = motorSound.volume; level.show(); }
    dial.hidden = motorSound.knob && state?.mode === 3 && state.feel === VOLUME_FEEL;
    dial.disabled = !state || !!state.busy || !state.calibrated;
  };
  volumeRows.push(line);
  return line;
}
macReport = data => { motorSound = data; for (const line of volumeRows) line.update(); macShow(); };
function load(name, otherwise) {
  try { return JSON.parse(localStorage[name]) ?? otherwise; } catch { return otherwise; }
}
function save(name, value) { try { localStorage[name] = JSON.stringify(value); } catch { } }

// ---- small sounds from the page ----
let audio = null;
function sound() {
  audio ??= new AudioContext();
  if (audio.state === 'suspended') audio.resume();
  return audio;
}
function chime(...pitches) {
  const context = sound();
  pitches.forEach((hz, i) => {
    const at = context.currentTime + 0.02 + i * 0.13, tone = context.createOscillator(), level = context.createGain();
    tone.frequency.value = hz;
    tone.type = 'triangle';
    level.gain.setValueAtTime(0, at);
    level.gain.linearRampToValueAtTime(0.2, at + 0.008);
    level.gain.exponentialRampToValueAtTime(0.001, at + 0.5);
    tone.connect(level).connect(context.destination);
    tone.start(at);
    tone.stop(at + 0.55);
  });
}

// ---- which panel, and whether it may drive ----
function picked(feel) {  // a card was pressed here
  tool = '';
  restart = true;
  wake();
  if (panels.some(p => p.sounds && p.feels?.includes(feel))) sound();
  lookAt = feel;
}
let lookAt = null;  // the feel whose panel should be brought into view when it comes
function openTool(name) {
  tool = name;
  wake();
  if (state) draw();
  showPanel();
}
function showPanel() {
  const top = $('panel').getBoundingClientRect().top;
  if ($('panel').hidden || top >= 0 && top < innerHeight * 0.6) return;
  $('panel').scrollIntoView({ block: 'start', behavior: matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth' });
}
function wake() { asleep = false; hiddenSince = document.hidden ? performance.now() : 0; }
document.addEventListener('visibilitychange', () => { hiddenSince = document.hidden ? performance.now() : 0; });
$('takeOverYes').onclick = () => { wake(); if (!mine()) send('O'); };

function updatePanel(s) {  // s = null: the board has gone
  if (!s) {
    if (active) { active = ''; newest.clear(); panel.stop?.(); }
    shaft = null;
    seen = false;
    return;
  }
  const next = panels.find(p => tool ? p.tool === tool : p.feels?.includes(s.feel)) || null;
  if (hiddenSince && performance.now() - hiddenSince > HIDDEN_LIMIT) asleep = true;
  const live = s.mode === 3 && !s.busy;
  const may = next && live && (!next.drives || mine() && !asleep);
  const key = may ? `${panels.indexOf(next)} ${next.anyFeel ? '' : s.feel}` : '';
  if (active && (active !== key || restart)) { active = ''; newest.clear(); panel.stop?.(); }
  restart = false;
  if (next !== panel) {
    if (panel) panel.body.hidden = true;
    panel = next;
    $('panel').hidden = !next;
    if (next) {
      if (!next.body) {
        next.body = make('div', { className: 'panelBody' });
        next.build(next.body);
        $('panel').append(next.body);
      }
      next.body.hidden = false;
      $('panelTitle').textContent = next.title;
    }
  }
  if (lookAt === s.feel) { lookAt = null; showPanel(); }
  const stuck = !!next?.drives && live && !may;
  $('takeOver').hidden = !stuck;
  if (stuck) $('takeOverText').textContent = asleep ? '画面が長く隠れていたので、動かすのをやめた。'
    : owner ? '別の画面が動かしている。' : 'この画面からは、まだ動かしていない。';
  if (key && !active) { active = key; next.start?.(s, seen); }
  seen = true;
  if (active) next.tick?.(s);
  next?.show?.(s, !!active);
}
function turned([total, speed, index, ms]) {
  shaft = { turned: total / 10, speed: speed / 10, index, ms, at: performance.now() };
  if (active) panel.turn?.(shaft);
}

addPanel({ feels: [CUSTOM], title: '自分で作る', build(body) { body.append(maker); }, show: curveTick });
