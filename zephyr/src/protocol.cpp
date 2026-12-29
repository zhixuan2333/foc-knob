#include "protocol.h"

#include <math.h>
#include <string.h>

#include "board.h"
#include "control.h"
#include "driver.h"
#include "serial.h"
#include "sound.h"
#include "timing.h"

static const uint32_t SILENCE_MS = 50;
static const uint8_t WAVE_MARK = 0xA5;

static int tenthsOfDeg(float rad) { return (int)lroundf(rad / DEG * 10); }

// ---- messages ----

static void printStatus() {
  static const char *const NAMES[] = {"OFF", "HOLD", "SPIN", "KNOB"};
  Mode mode;
  int profile;
  const char *name;
  float target, damping;
  {
    Locked l;
    mode = state.mode;
    profile = state.profile;
    name = feel().name;
    target = state.target;
    damping = state.damping;
  }
  say("%s  strength=%sV  VBUS=%sV  temp~%sC  DIAG=%s", NAMES[(int)mode], num(target, 2).text, num(vbus, 1).text,
      num(temperature, 0).text, driverOk() ? "ok" : "FAULT");
  say("feel %d: %s  damping=%s%s", profile + 1, name, num(damping, 3).text,
      state.calibrated ? "  calibrated" : "  NOT CALIBRATED (press c)");
}

static void printLoopTiming() {
  uint32_t slowest, late;
  float moved, range, volts;
  {
    Locked l;
    slowest = state.slowestTickUs;
    late = state.lateTicks;
    moved = state.moved;
    range = state.movedHigh - state.movedLow;
    volts = state.volts;
    state.slowestTickUs = state.lateTicks = 0;
    state.moved = state.movedLow = state.movedHigh = 0.0f;
  }
  say("slowest loop=%uus  late=%u  shaft moved %s deg, range %s  push=%sV", slowest, late, num(moved / DEG, 2).text,
      num(range / DEG, 2).text, num(volts, 2).text);
  const InterruptTime t = soundInterruptTime();
  say("sound interrupt=%sus, longest %sus  serial overruns=%u", num(t.average, 2).text, num(t.longest, 2).text,
      serialOverruns());
}

static void help() {
  say("k: knob on/off   1-9, m0-m%d: choose the feel   n: next feel   0: off", PROFILE_COUNT);
  say("c: calibrate (once, motor turns by itself)   [ / ]: damping");
  say("without the sensor -> h: 7 clicks on/off   r: slow spin on/off");
  say("+ / -: strength     p: strength from the trimmer on/off   ?: status");
  say("f: full speed test, 25 s, prints the data   v: full speed both ways (hands off)");
  say("web/start.command opens the control page");
  say("x: nudge the knob, then ? shows how far it moved");
  say("a: show the MT6701 angle on/off   t: 5 s sensor test (output off)");
  say("G U B H T E w i P Z s d J j: for the Mac, see docs/PROTOCOL.md");
}

static void printNews() {
  while (const char *text = nextNews()) {
    if (text == STARTED) printStatus();
    else say("Output off: %s", text);
  }
}

// ---- commands ----

static bool usePot = false;

// Z<n>,<n>,... CURVE_POINTS forces, -100..100. They wait here for the next P.
static int8_t drawn[CURVE_POINTS];

// P<step, 0.1 deg>,<count>,<range, deg>,<detent %>,<spring %>,<weight, mV per rad/s>,<pulse %>,<ratchet>,<curve>
static void setCustom(const int *v) {
  Profile p{"custom"};
  p.step = v[0] <= 0 ? 0.0f : clampf(v[0] / 10.0f, 2.0f, 180.0f) * DEG;
  p.count = (int)clampf(v[1], 0, 256);
  p.range = clampf(v[2], 0, 720) * DEG;
  p.detent = clampf(v[3] / 100.0f, 0.0f, 1.0f);
  p.spring = clampf(v[4] / 100.0f, 0.0f, 1.0f);
  p.weight = clampf(v[5] / 1000.0f, 0.0f, 0.2f);
  p.pulse = clampf(v[6] / 100.0f, 0.0f, 1.0f);
  p.ratchet = v[7] == 1;
  static float curve[CURVE_POINTS];  // the stack is small
  if (v[8] == 1 && p.step > 0.0f) {
    for (int i = 0; i < CURVE_POINTS; i++) curve[i] = drawn[i] / 100.0f;
    curveFit(curve, p.step, p.detent);
    p.curve = state.curve;
  }
  {
    Locked l;
    if (p.curve) memcpy(state.curve, curve, sizeof curve);
    state.custom = p;
  }
  selectProfile(PROFILE_COUNT);
  printStatus();
}

static int numbersAfter(char c) { return c == 'Z' ? CURVE_POINTS : c == 'P' ? 9 : c == 'T' ? 3 : c && strchr("smiwdGUBHE", c) ? 1 : 0; }

// A command with its numbers, v[0]...
static void handleNumbers(char c, const int *v, int count) {
  if (c == 'Z') {
    if (count == CURVE_POINTS) for (int i = 0; i < count; i++) drawn[i] = clampf(v[i], -100, 100);
    return;
  }
  if (c == 'P') return setCustom(v);
  if (c == 'm') {  // m12 = feel 12, counted from 0
    selectProfile((int)clampf(v[0], 0, PROFILE_COUNT));
    printStatus();
    return;
  }
  Locked l;
  Knob &knob = state.knob;
  const uint32_t now = millis();
  switch (c) {
    case 's':  // s350 = 3.50 V
      usePot = false;
      state.target = clampf(v[0] / 100.0f, 0.0f, V_LIMIT);
      break;
    case 'd':  // d20 = 0.020
      state.damping = clampf(v[0] / 1000.0f, 0.0f, 0.05f);
      break;
    case 'i':  // i20 = call this place position 20, without moving
      if (feel().count > 0 && v[0] >= 0 && v[0] < feel().count) knob.index = v[0];
      break;
    case 'w':  // w200 = turntable at 200 deg/s; repeat it at least every 2 s
      knob.drive = clampf(v[0], -400, 400) * DEG;
      state.driveTime = now;
      break;
    case 'G':  // G900 = go to 90.0 deg, counted like the '#' lines; repeat it at least every second
      knob.goal = v[0] / 10.0f * DEG;
      knob.following = true;
      state.goalTime = now;
      break;
    case 'U':  // U-50 = the fish pulls back with half the strength; repeat it every 300 ms
      knob.tug = clampf(v[0] / 100.0f, -1.0f, 1.0f);
      state.tugTime = now;
      break;
    case 'B':  // B80 = one knock
      if (state.mode == Mode::Knob) knobKnock(knob, clampf(v[0] / 100.0f, 0.0f, 1.0f));
      break;
    case 'H':  // H42 = the safe's number, -1 = none
      knob.secret = v[0] >= 0 && v[0] <= 99 ? v[0] : -1;
      break;
    case 'T':  // T440,200,50 = 440 Hz for 200 ms at half volume
      if (v[0] == 0 && v[1] == 0) clearSound();
      else if (state.mode == Mode::Knob) {
        addNote(v[0] <= 0 ? 0.0f : clampf(v[0], 60, 2000), clampf(v[1], 10, 2000) / 1000.0f,
                clampf(v[2] / 100.0f, 0.0f, 1.0f));
      }
      break;
    case 'E': state.turnStream = v[0] == 1; break;
  }
  // These come from the Mac by themselves, so they do not show that somebody is there.
  const bool automatic = c == 'U' || c == 'T' || (c == 'G' && state.profile != FEEL_FOLLOW);
  if (!automatic) state.lastCommand = now;
}

static void handleKey(char c) {
  switch (c) {
    case 'k':
      if (state.mode == Mode::Knob) turnOff("stopped");
      else if (state.calibrated) startJob(Job::StartKnob);
      else say("Not calibrated yet: press c with the 12 V supply on");
      break;
    case 'n':
      selectProfile((state.profile + 1) % (PROFILE_COUNT + 1));
      printStatus();
      break;
    case 'c': startJob(Job::Calibrate); break;
    case 'f': startJob(Job::SpeedTest); break;
    case 'v': startJob(Job::ShowRun); break;
    case 't': startJob(Job::SensorTest); break;
    case '[':
    case ']': {
      {
        Locked l;
        state.damping = clampf(state.damping + (c == ']' ? 0.005f : -0.005f), 0.0f, 0.05f);
      }
      printStatus();
      break;
    }
    case 'x': {  // nudge: pretend the shaft was turned a little, to see how it settles
      Locked l;
      if (feel().flywheel > 0.0f) state.knob.wheel += 30.0f;  // as if flicked
      state.knob.x += feel().step > 0.0f ? 0.4f * feel().step : 30 * DEG;
      break;
    }
    case 'J': state.streaming = true; break;
    case 'j': state.streaming = false; break;
    case 'h': startField(Mode::Hold); break;
    case 'r': startField(Mode::Spin); break;
    case '0': turnOff("stopped"); break;
    case '+':
    case '-':
      usePot = false;
      {
        Locked l;
        state.target = clampf(state.target + (c == '+' ? 0.1f : -0.1f), 0.0f, V_LIMIT);
      }
      printStatus();
      break;
    case 'p':
      usePot = !usePot;
      say(usePot ? "strength: trimmer" : "strength: keys");
      break;
    case 'a': state.showAngle = !state.showAngle; break;
    case '?':
      printStatus();
      printLoopTiming();
      help();
      break;
    default:
      if (c < '1' || c > '9') return;  // line endings and unknown keys
      selectProfile(c - '1');
      printStatus();
  }
  Locked l;
  state.lastCommand = millis();
}

// Puts together a command letter and its numbers. The end of a number is a newline, another
// character that does not belong to it, or 50 ms of silence.
struct Parser {
  char command = 0;  // waiting for its numbers
  int values[CURVE_POINTS];
  int wanted = 0, count = 0;
  bool digits = false, negative = false;
  bool skipping = false;  // the rest of a line that stopped a job
  uint32_t lastByte = 0;

  enum class Wave { No, Length, Check, Samples, Lost } inWave = Wave::No;
  uint8_t samples[2 * 64], sum = 0;
  int length = 0, got = 0;  // bytes
  uint32_t lastWave = 0;  // ms

  void finish() {
    const char c = command;
    command = 0;
    if (count == 0 && !digits) return;  // a letter without its number does nothing
    handleNumbers(c, values, count + (digits ? 1 : 0));
    printNews();
  }

  // Bytes are missing: what comes now may be sound, and must not be taken for commands ("c" would turn the
  // motor). The next true beginning of a frame, or 50 ms of silence, ends this.
  uint8_t earlier[2] = {};
  void lose() {
    inWave = Wave::Lost;
    command = 0;
    earlier[0] = earlier[1] = 0;
  }
  bool begins(uint8_t mark, uint8_t n, uint8_t check) {
    if (mark != WAVE_MARK || n < 1 || 2 * n > (int)sizeof samples || check != (n ^ 0xFF)) return false;
    length = 2 * n;
    got = 0;
    sum = 0;
    inWave = Wave::Samples;
    return true;
  }

  // 0xA5, n, n ^ 0xFF, n samples of two bytes, their sum: recorded sound, between any two commands.
  void feedWave(uint8_t c) {
    if (inWave == Wave::Length) {
      earlier[1] = c;
      inWave = Wave::Check;
      return;
    }
    if (inWave == Wave::Check) {
      if (!begins(WAVE_MARK, earlier[1], c)) lose();
      return;
    }
    if (inWave == Wave::Lost) {
      if (begins(earlier[0], earlier[1], c)) return;
      earlier[0] = earlier[1];
      earlier[1] = c;
      return;
    }
    if (got < length) {
      samples[got++] = c;
      sum += c;
      return;
    }
    if (c != sum) return lose();
    inWave = Wave::No;
    lastWave = lastByte;
    Locked l;
    if (state.mode != Mode::Knob) return;
    addWave(samples, length / 2);
    state.lastCommand = lastWave;  // a song may be longer than the idle time
  }

  void feed(char c) {
    lastByte = millis();
    if (inWave != Wave::No) return feedWave((uint8_t)c);
    if ((uint8_t)c == WAVE_MARK) {
      if (command) finish();
      inWave = Wave::Length;
      return;
    }
    if ((c < ' ' || c > '~') && c != '\r' && c != '\n') return lose();  // no command has these
    if (skipping) {
      if (c == '\n' || c == '\r') skipping = false;
      return;
    }
    if (jobRunning()) {
      if (c == '\r' || c == '\n') return;
      stopJob("stopped");
      skipping = true;
      return;
    }
    if (command) {
      int &value = values[count];
      if (c >= '0' && c <= '9') {
        value = CLAMP(value * 10 + (negative ? '0' - c : c - '0'), -10000000, 10000000);
        digits = true;
        return;
      }
      if (c == '-' && !digits && !negative) {
        negative = true;
        return;
      }
      if (c == ' ' && !digits) return;
      if (c == ',' && count + 1 < wanted) {
        count++;
        digits = negative = false;
        return;
      }
      finish();
      if (c == '\r' || c == '\n' || c == ',' || c == ' ') return;
    }
    wanted = numbersAfter(c);
    if (wanted == 0) {
      handleKey(c);
      printNews();
      return;
    }
    command = c;
    count = 0;
    digits = negative = false;
    memset(values, 0, sizeof values);
  }

  void checkSilence() {
    if (millis() - lastByte <= SILENCE_MS) return;
    skipping = false;
    inWave = Wave::No;
    if (command) finish();
  }
};

static Parser parser;

// short press: knob on/off, long press: next feel
static void checkButton() {
  static uint32_t changed = 0;
  static bool wasPressed = false, done = false;
  const uint32_t now = millis();
  const bool pressed = buttonPressed();
  if (pressed && jobRunning()) {
    stopJob("stopped");
    done = true;  // and this press must not start the knob
  }
  if (pressed != wasPressed && now - changed > 50) {
    if (!pressed && !done) handleKey(state.mode == Mode::Off ? 'k' : '0');
    changed = now;
    wasPressed = pressed;
    if (!pressed) done = false;
  } else if (pressed && wasPressed && !done && now - changed > 600) {
    done = true;
    handleKey('n');
  }
}

// ---- streams ----

static bool due(uint32_t &last, uint32_t interval) {
  const uint32_t now = millis();
  if (now - last < interval) return false;
  last = now - last < 2 * interval ? last + interval : now;
  return true;
}

// One line for the web page every 40 ms: '@' and whole numbers. The 1 at the end: this firmware knows Z.
static void streamState() {
  Mode mode;
  Busy busy;
  int profile, index;
  bool calibrated;
  float target, damping, x, mech, velocity, volts;
  {
    Locked l;
    mode = state.mode;
    busy = state.busy;
    profile = state.profile;
    index = state.knob.index;
    calibrated = state.calibrated;
    target = state.target;
    damping = state.damping;
    x = state.knob.x;
    mech = state.mech;
    velocity = mode == Mode::Knob || busy == Busy::Running ? state.velocity : 0.0f;
    volts = state.volts;
  }
  trySay("@%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,1", (int)mode, (int)busy, profile, (int)lroundf(target * 100),
         (int)lroundf(damping * 1000), index, tenthsOfDeg(x), tenthsOfDeg(mech),
         (int)lroundf(velocity * 60.0f / (2.0f * PI_F)), (int)lroundf(volts * 100), (int)lroundf(vbus * 10),
         (int)lroundf(temperature), driverOk() ? 1 : 0, calibrated ? 1 : 0);
}

// '#' and how far the knob has turned, every 10 ms.
static void streamTurn() {
  float turned, velocity;
  int index;
  {
    Locked l;
    if (state.mode != Mode::Knob) return;
    turned = state.knob.turned;
    velocity = state.velocity;
    index = state.knob.index;
  }
  trySay("#%d,%d,%d", tenthsOfDeg(turned), tenthsOfDeg(velocity), index);
}

// Prints the position when it changed, and keeps the idle timer from running out in use.
static void reportPosition() {
  static int shownIndex = 0;
  static float shownX = 0.0f;
  int index;
  float x;
  bool clicks;
  {
    Locked l;
    if (state.mode != Mode::Knob) return;
    index = state.knob.index;
    x = state.knob.x;
    clicks = feel().step > 0.0f;
    if (clicks ? index == shownIndex : fabsf(x - shownX) < 2 * DEG) return;
    // a shaft knocked by the motor, pulled along by the fish or sent somewhere by the Mac is not a hand
    const bool byItself = state.profile == FEEL_FOLLOW || state.knob.tug * (x - shownX) > 0.0f ||
                          millis() - state.knockTime < 200;
    if (!byItself) state.lastCommand = millis();
    shownIndex = index;
    shownX = x;
  }
  if (state.streaming) return;
  say("pos %s", clicks ? num(index, 0).text : num(x / DEG, 0).text);
}

static void showAngle() {
  bool ok;
  float mech;
  {
    Locked l;
    if (state.mode == Mode::Knob) return;
    ok = state.angleOk;
    mech = state.mech;
  }
  if (ok) say("%s", num(mech / DEG, 2).text);
  else say("MT6701: no answer");
}

void protocolLoop() {
  say("\nfoc-knob stage 2");
  printStatus();
  help();

  uint32_t waveSent = 0, stateSent = 0, turnSent = 0, positionSent = 0, angleSent = 0;
  for (;;) {
    char c;
    if (readByte(c, K_MSEC(2))) {
      do {
        if (lostSome()) parser.lose();
        parser.feed(c);
      } while (readByte(c, K_NO_WAIT));
    }
    parser.checkSilence();
    checkButton();
    printNews();
    if (usePot) {
      Locked l;
      state.target = potVolts();
    }
    if ((millis() - parser.lastWave < 200 || waveWaiting() > 0) && due(waveSent, 40)) {
      trySay("~%d,%u", waveWaiting(), waveShortages());
    }
    if (state.streaming && due(stateSent, 40)) streamState();
    if (state.turnStream && due(turnSent, 10)) streamTurn();
    if (due(positionSent, 50)) reportPosition();
    if (state.showAngle && !jobRunning() && due(angleSent, 100)) showAngle();
  }
}
