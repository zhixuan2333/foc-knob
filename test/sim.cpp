// Runs the control code of include/knob.h against a simulated MiToot 2804 on a computer.
//   c++ -std=c++17 -O2 -DV_LIMIT_VOLTS=5.8f -Iinclude test/sim.cpp -o /tmp/knob_sim && /tmp/knob_sim
// With the name of a section (rest hands motion follow dials clocks wheels fishing limits knocks guard curves) it
// runs only that one, so that they can run side by side.
// Inductance is a guess, so this checks logic and stability margins,
// not how it will feel.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "knob.h"

struct Motor {
  // From data/spin-*.txt: ke, friction and inertia measured, R is the shop's value + the driver.
  double R = 6.33, L = 2e-3, ke = 0.056, J = 2e-5, viscous = 2e-6, friction = 6e-3;
  double cogging = 2.5e-3;  // guess, 84 steps in one turn
  int sensorDir = 1;
  double sensorOffset = 1.234, wobble = 1.5 * DEG, noise = 0.03 * DEG;
  double th = 0, w = 0, ia = 0, ib = 0, va = 0, vb = 0;
  double seenAt = NAN, s = 0, co = 0, cog = 0, cogCos = 0;
  int steps = 64;
  std::function<double(double, double)> hand = [](double, double) { return 0.0; };

  void field(float volts, float angle) {
    volts = clampf(volts, 0, V_LIMIT);
    va = volts * cos(angle);
    vb = volts * sin(angle);
  }
  void run(double seconds) {
    const double dt = 5e-6;
    for (int i = 0; i < (int)(seconds / dt + 0.5); i++) {
      if (th != seenAt && ++steps < 64) {  // a small turn of the last values is faster than sin and cos
        const double d = POLE_PAIRS * (th - seenAt), g = 84 * (th - seenAt), s0 = s, cog0 = cog;
        seenAt = th;
        s += co * d - s * d * d / 2;
        co -= s0 * d + co * d * d / 2;
        cog += cogCos * g - cog * g * g / 2;
        cogCos -= cog0 * g + cogCos * g * g / 2;
      } else if (th != seenAt) {
        seenAt = th;
        steps = 0;
        s = sin(POLE_PAIRS * th);
        co = cos(POLE_PAIRS * th);
        cog = cogging * sin(84 * th);
        cogCos = cogging * cos(84 * th);
      }
      ia += (va - R * ia + ke * w * s) / L * dt;
      ib += (vb - R * ib - ke * w * co) / L * dt;
      double t = 1.5 * ke * (-ia * s + ib * co) + hand(th, w) - viscous * w + cog;
      if (fabs(w) < 0.02 && fabs(t) < friction) { w = 0; continue; }
      t -= copysign(friction, fabs(w) < 0.02 ? t : w);
      w += t / J * dt;
      th += w * dt;
    }
  }
  float read() const {  // 14 bit, noisy, slightly off centre
    const double r = (rand() / (double)RAND_MAX - 0.5) * 2 * noise;
    double d = fmod((sensorDir * (th + wobble * sin(th)) + sensorOffset + r) / DEG, 360.0);
    if (d < 0) d += 360;
    return floor(d / 360 * 16384) * 360 / 16384 * DEG;
  }
};

static int checks = 0, failures = 0;
static void check(bool ok, const char *what, double value) {
  printf("%s  %-58s %8.3f\n", ok ? "ok  " : "FAIL", what, value);
  checks++;
  if (!ok) failures++;
}

static float calibrate(Motor &m, Calibration &out, float &there) {
  CalibrationFit fit;
  m.field(1.8f, 0);
  m.run(1.0);
  float last = m.read(), back = 0;
  there = 0;
  for (int leg = 0; leg < 2; leg++) {
    for (int i = 1; i <= 3500; i++) {
      const float part = i / 3500.0f, f = 2 * PI_F * POLE_PAIRS * (leg ? 1 - part : part);
      m.field(1.8f, wrapPi(f));
      const float a = m.read();
      (leg ? back : there) += wrapPi(a - last);
      last = a;
      fit.add(f, a);
      m.run(1e-3);
    }
  }
  m.field(0, 0);
  return fit.solve(there, out);
}

struct Control {
  Motor &m;
  Calibration c;
  Profile p;
  float strength, damping = 0.02f, vel = 0, last;
  Knob k;
  RunawayGuard guard;
  bool tripped = false;
  int clicks = 0;
  int late = 0;                  // ticks more until an output arrives, at most 7
  struct Field { float volts, angle; } sent[8] = {};
  unsigned tick = 0;
  double fastest = 0;            // of the shaft, rad/s
  std::function<void()> each;    // called every tick
  Control(Motor &m, Calibration c, int profile, float strength)
      : m(m), c(c), p(PROFILES[profile]), strength(strength), last(m.read()) { knobReset(k, p); }
  void run(double seconds) {
    for (int i = 0; i < seconds * 2000 && !tripped; i++) {
      if (each) each();
      const float a = m.read();
      const bool dropped = rand() % 700 == 0;
      m.run(0.15e-3);  // reading takes 0.15 ms
      if (!dropped) {
        const float d = wrapPi(a - last), dt = 0.5e-3f;
        last = a;
        vel += (d / dt - vel) * dt / (0.002f + dt);
        const int before = k.index;
        const float v = knobStep(k, p, d, vel, strength, damping);
        clicks += abs(k.index - before);
        tripped = guard.check(p, k, d, vel, dt);
        const float volts = tripped ? 0 : fabsf(v), angle = wrapPi(pushAngle(c, a, v));
        sent[++tick % 8] = {volts, angle};
        const Field &now = sent[(tick - late) % 8];
        m.field(now.volts, now.angle);
        if (tripped) m.field(0, 0);
      } else {
        k.missed++;
      }
      m.run(0.35e-3);
      fastest = fmax(fastest, fabs(m.w));
    }
  }
};

static char name[120];
static Motor base;  // calibrated, standing
static Calibration c;
static const auto letGo = [](double, double) { return 0.0; };

static int feel(const char *wanted) {
  for (int i = 0; i < PROFILE_COUNT; i++)
    if (!strcmp(PROFILES[i].name, wanted)) return i;
  printf("no feel is called %s\n", wanted);
  exit(1);
}

static void setUp(int dir) {
  float there;
  base = Motor();
  base.sensorDir = dir;
  calibrate(base, c, there);
  base.w = 0;
}

static void turnBy(Control &k, Motor &m, double angle, double seconds) {  // fingers: stiff and damped
  const double from = m.th;
  double goal = from;
  m.hand = [&](double th, double w) { return 0.5 * (goal - th) - 0.003 * w; };
  for (int i = 0; i < 1000; i++) {
    goal = from + angle * (i + 1) / 1000;
    k.run(seconds / 1000);
  }
  m.hand = [from, angle](double th, double w) { return 0.5 * (from + angle - th) - 0.003 * w; };
}

// How far the shaft moves within 0.2 s, in degrees, leaving out knocks and the 0.15 s after one.
static double restless(Control &k, Motor &m, double seconds = 0.2) {
  double lo = 1e9, hi = -1e9, most = 0;
  int quiet = 0;
  for (int j = 0; j < seconds * 2000; j++) {
    k.run(0.5e-3);
    quiet = k.k.knock > 0 ? 0 : quiet + 1;
    if (quiet < 300 && quiet <= j) {
      lo = 1e9;
      hi = -1e9;
      continue;
    }
    lo = fmin(lo, m.th);
    hi = fmax(hi, m.th);
    most = fmax(most, hi - lo);
  }
  return most / DEG;
}

static void sectionRest() {
  for (int dir : {1, -1}) {
    Motor m;
    m.sensorDir = dir;
    m.th = 0.7;
    Calibration c;
    float there;
    const float q = calibrate(m, c, there);
    const float err = wrapPi(c.offset - POLE_PAIRS * dir * m.sensorOffset) / DEG;
    snprintf(name, 120, "calibration, sensor %+d: electrical error (deg)", dir);
    check(c.dir == dir && fabsf(err) < 12, name, err);
    check(q > 0.9f, "  fit quality", q);
    check(fabsf(fabsf(there) / DEG - 360) < 15, "  shaft travel (deg)", fabsf(there) / DEG);

    for (float strength : {3.0f, 5.0f, 5.8f}) {
      for (int i = 0; i < PROFILE_COUNT; i++) {
        const Profile &p = PROFILES[i];
        if ((p.step == 0 && p.spring == 0) || p.fromStart || p.magnets) continue;
        Motor n = m;
        n.w = 0;
        Control k(n, c, i, strength);
        const double start = n.th;
        n.th += p.step > 0 ? 0.4 * p.step : 50 * DEG;
        if (p.detent == 0 && p.spring == 0) n.th = start;
        k.run(1.5);
        const double moves = restless(k, n);
        snprintf(name, 120, "  %.1f V, %s: let go, still moving (deg)", strength, p.name);
        check(moves < 0.3, name, moves);
        const double rest = fabs(n.th - start) / DEG;
        // friction stops a spring short of the middle
        const double slack = p.spring > 0 ? n.friction / (1.5 * n.ke) * n.R / (p.spring * strength) * 60 + (p.step > 0 ? 10 : 0) : 0;
        if (rest > 3 + slack || k.tripped) check(false, "    did not return, off by (deg)", rest);
      }
    }
  }

}

static void sectionHands() {
  for (int i : {0, 1}) {
    Motor m = base;
    Control k(m, c, i, 5.0f);
    turnBy(k, m, 2 * PI_F, 2.0);
    const int want = i ? 60 : 24;
    snprintf(name, 120, "one turn by hand, %s: position", PROFILES[i].name);
    check(abs(k.k.index - want) <= 1 && !k.tripped && k.clicks <= want + 1, name, k.k.index);
  }
  for (int i : {2, 3, 5}) {
    Motor m = base;
    Control k(m, c, i, 5.0f);
    turnBy(k, m, 300 * DEG, 2.0);
    snprintf(name, 120, "forced past the wall, %s: beyond it (deg)", PROFILES[i].name);
    const float beyond = (k.k.x - PROFILES[i].range) / DEG;
    check(!k.tripped && beyond > 0 && beyond < 46, name, beyond);
    m.hand = letGo;
    k.run(2.0);
    snprintf(name, 120, "  let go: comes back out of the wall, beyond it (deg)");
    check(!k.tripped && k.k.x - PROFILES[i].range < 3 * DEG, name, (k.k.x - PROFILES[i].range) / DEG);
  }
  {
    Motor m = base;
    Control k(m, c, 4, 5.0f);
    turnBy(k, m, 700 * DEG, 3.0);
    m.hand = letGo;
    k.run(3.0);
    check(!k.tripped && fabs(k.k.x) < 10 * DEG, "spring after two forced turns: off the middle (deg)", k.k.x / DEG);
  }
  for (int i = 0; i < PROFILE_COUNT; i++) {  // turn there and back, let go: it has to come to rest
    const Profile &p = PROFILES[i];
    if (p.extra == Extra::WindUp) continue;  // has its own checks
    Motor m = base;
    Control k(m, c, i, 5.0f);
    turnBy(k, m, 100 * DEG, 0.6);
    if (!p.ratchet) turnBy(k, m, -70 * DEG, 0.4);
    m.hand = letGo;
    k.run(2.0);
    const double moves = restless(k, m, p.extra == Extra::Heartbeat || p.extra == Extra::Metronome ? 2 : 0.2);
    snprintf(name, 120, "turned and let go, %s: still moving (deg)", p.name);
    check(!k.tripped && (moves < 0.3 || p.flywheel > 0), name, moves);
    if (p.fromStart && p.extra != Extra::Timer) check(k.k.index == 0 && fabs(k.k.x) < 35 * DEG, "  came back to the start, off by (deg)", k.k.x / DEG);
    if (p.ratchet) {
      const int before = k.k.index;
      turnBy(k, m, -30 * DEG, 0.5);
      check(k.k.index == before, "  ratchet does not go back: position", k.k.index);
    }
  }
}

static void sectionMotion() {
  for (int i : {6, 15})
    for (double fr : {4.5e-3, 6e-3, 7e-3}) {  // brought to speed by fingers, then let go
      Motor m = base;
      m.friction = fr;
      Control k(m, c, i, 5.0f);
      m.hand = [](double, double w) { return 0.01 * (20 - w); };
      k.run(0.25);
      m.hand = letGo;
      printf("      friction %.1f mNm, %s, rad/s every 0.5 s:", fr * 1e3, PROFILES[i].name);
      double t = 0, rough = 0;
      for (; t < 20 && (fabs(m.w) > 0.05 || t < 0.1); t += 0.05) {
        if ((int)(t * 20 + 0.5) % 10 == 0) printf(" %.1f", m.w);
        const double before = m.w;
        k.run(0.05);
        if (t > 0.1) rough = fmax(rough, m.w - before);
      }
      printf(", stands after %.1f s, sped up by at most %.2f\n", t, rough);
      check(t < 20 && !k.tripped, "  stops by itself (s)", t);
    }
  for (int i : {22, feel("scratch")}) {  // the turntable turns at its speed, can be held, and picks up again
    Motor m = base;
    Control k(m, c, i, 5.0f);
    for (double speed : {200.0, 36.0}) {
      k.k.drive = speed * DEG;
      k.run(1.0);
      double from = m.th;
      k.run(3.0);
      check(!k.tripped && fabs((m.th - from) / DEG / 3 - speed) < 0.05 * speed, "turntable speed (deg/s)", (m.th - from) / DEG / 3);
      const double at = m.th;
      m.hand = [&](double th, double w) { return 0.5 * (at - th) - 0.003 * w; };
      k.run(1.0);
      check(fabs(m.th - at) / DEG < 6, "  held by hand, moved (deg)", (m.th - at) / DEG);
      m.hand = letGo;
      from = m.th;
      k.run(1.0);
      check(fabs((m.th - from) / DEG - speed) < 0.15 * speed + 8, "  let go, after 1 s (deg)", (m.th - from) / DEG);
    }
  }
  {  // fast scrolling: 20 twists of 150 deg with 0.15 s to grip again
    Motor m = base;
    Control k(m, c, 0, 5.0f);
    for (int i = 0; i < 20; i++) {
      turnBy(k, m, 150 * DEG, 0.25);
      m.hand = letGo;
      k.run(0.15);
    }
    check(!k.tripped && k.k.index >= 180, "20 quick twists are not taken for a runaway: position", k.k.index);
  }
}

static void sectionFollow() {
  for (int dir : {1, -1}) {
    setUp(dir);
    for (float strength : {3.0f, 5.0f, 5.8f}) {
      Motor m = base;
      Control k(m, c, FEEL_FOLLOW, strength);
      k.k.following = true;
      double worst = 0, moves = 0, past = 0, late = 0;
      for (double goal : {0.5, 6.0, 0.0, 90.0, -270.0, 1500.0, 1494.0, 0.0}) {
        const double way = goal * DEG - k.k.turned;
        k.k.goal = goal * DEG;
        double t = 0, reached = 0;
        for (; t < fabs(way) / MOVE_SPEED + 0.8; t += 0.5e-3) {
          k.run(0.5e-3);
          const double off = k.k.goal - k.k.turned;
          past = fmax(past, -off * (way > 0 ? 1 : -1) / DEG);
          if (fabs(off) > 2 * DEG) reached = t;
        }
        late = fmax(late, reached - fabs(way) / MOVE_SPEED);
        moves = fmax(moves, restless(k, m));
        worst = fmax(worst, fabs(k.k.goal - k.k.turned) / DEG);
      }
      snprintf(name, 120, "follow, sensor %+d, %.1f V: worst distance to 8 goals (deg)", dir, strength);
      check(!k.tripped && worst < 1.5, name, worst);
      check(moves < 0.1, "  at the goal, still moving (deg)", moves);
      check(past < 1.5, "  ran past the goal by (deg)", past);
      check(late < 0.45, "  time on top of way / speed limit (s)", late);
      check(k.fastest < 1.2 * MOVE_SPEED, "  top speed (rad/s)", k.fastest);
    }
  }
  setUp(1);
  {  // a hand turns it away against at most half of the strength, and it comes back
    Motor m = base;
    Control k(m, c, FEEL_FOLLOW, 5.0f);
    k.k.following = true;
    k.run(0.5);
    double most = 0;
    k.each = [&] { most = fmax(most, fabs(k.k.seen.volts)); };
    turnBy(k, m, 90 * DEG, 0.6);
    check(k.k.turned > 80 * DEG && !k.tripped, "follow, turned away by hand to (deg)", k.k.turned / DEG);
    check(most <= 2.5001 && most > 2.0, "  it resists with (V)", most);
    m.hand = letGo;
    k.fastest = 0;
    k.run(1.2);
    check(fabs(k.k.turned) < 1.5 * DEG, "  let go, comes back, off by (deg)", k.k.turned / DEG);
    check(k.fastest < 1.2 * MOVE_SPEED, "  at a top speed of (rad/s)", k.fastest);
    k.k.following = false;
    k.k.goal = 5;
    m.hand = [](double, double) { return 8e-3 + 1.5e-3; };  // a little more than friction and cogging
    k.run(1.0);
    check(k.k.turned > 90 * DEG, "  limp: a light finger turns it by (deg)", k.k.turned / DEG);
    m.hand = letGo;
    k.run(0.5);
    k.k.following = true;
    k.k.goal = k.k.turned;
    const double from = m.th;
    k.fastest = 0;
    k.run(0.5);
    check(fabs(m.th - from) < 1.5 * DEG && k.fastest < 3, "  on again: no jump (deg)", (m.th - from) / DEG);
  }
  {  // the Mac plays a movement back, with a new goal 30 times a second
    Motor m = base;
    Control k(m, c, FEEL_FOLLOW, 5.0f);
    k.k.following = true;
    double worst = 0;
    for (int i = 0; i < 300; i++) {
      k.k.goal = 60 * DEG * sin(i / 30.0 * 2);
      k.run(1 / 30.0);
      if (i > 30) worst = fmax(worst, fabs(k.k.goal - k.k.turned) / DEG);
    }
    check(!k.tripped && worst < 12, "follow, swinging 60 deg at 2 rad/s: behind by (deg)", worst);
    for (int i = 0; i < 600; i++) {  // minute hand
      k.k.goal += 0.01 * DEG;
      k.run(0.1);
    }
    check(fabs(k.k.goal - k.k.turned) < 1.2 * DEG, "  creeping goal, off by (deg)", (k.k.goal - k.k.turned) / DEG);
  }
}

// The hardest the feel pushes back while a hand turns slowly from the current position to the next one.
static double clickForce(int secret, int index, float strength) {
  Motor m = base;
  Control k(m, c, feel("safe"), strength);
  k.k.secret = secret;
  k.k.index = index;
  k.run(0.1);
  double most = 0;
  k.each = [&] { if (k.k.index == index) most = fmax(most, -k.k.seen.volts); };
  turnBy(k, m, 6.5 * DEG, 0.8);
  check(k.k.index == index + 1 && !k.tripped, "safe: one click on, position", k.k.index);
  return most;
}

static void sectionDials() {
  for (const char *which : {"safe", "scroll"}) {
    Motor m = base;
    Control k(m, c, feel(which), 5.0f);
    for (int turn : {1, -1, -1}) {
      const int before = k.k.index, want = turn * (int)lroundf(2 * PI_F / k.p.step);
      turnBy(k, m, turn * 2 * PI_F, 2.0);
      snprintf(name, 120, "%s: one turn by hand, positions", which);
      check(abs(k.k.index - before - want) <= 1 && !k.tripped, name, k.k.index - before);
    }
  }
  for (float strength : {3.0f, 5.0f}) {
    const double plain = clickForce(37, 36, strength);
    for (int index : {37, 137, -63, -163}) {
      const double ratio = clickForce(37, index, strength) / plain;
      snprintf(name, 120, "safe, %.0f V, position %d with secret 37: times the usual force", strength, index);
      check(ratio > 1.35 && ratio < 2, name, ratio);
    }
    for (int index : {-37, 38, 0}) {
      const double ratio = clickForce(37, index, strength) / plain;
      snprintf(name, 120, "  position %d: like the others", index);
      check(fabs(ratio - 1) < 0.15, name, ratio);
    }
    const double none = clickForce(-1, 99, strength) / plain;
    check(fabs(none - 1) < 0.15, "  no secret, position 99: like the others", none);
  }
  for (int dir : {1, -1}) {  // resting on the secret, which is the stiffest click
    setUp(dir);
    for (float strength : {3.0f, 5.0f, 5.8f}) {
      Motor m = base;
      Control k(m, c, feel("safe"), strength);
      k.k.secret = 0;
      m.th += 1.4 * DEG;
      k.run(1.0);
      const double moves = restless(k, m);
      snprintf(name, 120, "safe, sensor %+d, %.1f V, on the secret: still moving (deg)", dir, strength);
      check(moves < 0.1, name, moves);
    }
  }
  setUp(1);
}

static void sectionClocks() {
  {  // metronome: count the beats, by hand from one tempo to the next
    Motor m = base;
    Control k(m, c, feel("metronome"), 5.0f);
    check(k.k.index == 80, "metronome starts at position", k.k.index);
    double t = 0, last = -1, lo = 1e9, hi = 0;
    int beats = 0, was = 0;
    k.each = [&] {
      if (k.k.knock > was) {
        beats++;
        if (last >= 0) { lo = fmin(lo, t - last); hi = fmax(hi, t - last); }
        last = t;
      }
      was = k.k.knock;
      t += 0.5e-3;
    };
    k.run(60);
    check(abs(beats - 120) <= 1 && k.k.index == 80, "  beats in a minute at 120", beats);
    check(hi - lo < 1.6e-3, "  longest minus shortest beat (ms)", (hi - lo) * 1e3);
    double due = beats;
    k.each = [&, count = k.each] {
      count();
      due += (k.k.index + 40) / 120000.0;
    };
    for (int i = 0; i < 6; i++) {  // the beats have to be the sum of the tempo over time
      turnBy(k, m, (i % 2 ? 97 : -61) * DEG, 0.7);
      m.hand = letGo;
      k.run(5);
    }
    check(fabs(beats - due) <= 1.5, "  after 6 changes of tempo, beats too many", beats - due);
    k.k.index = 168;
    beats = 0;
    k.run(60);
    check(abs(beats - 208) <= 1 && k.k.index == 168, "  beats in a minute at 208", beats);
    k.k.index = 0;
    beats = 0;
    k.run(60);
    check(abs(beats - 40) <= 1 && k.k.index == 0, "  beats in a minute at 40", beats);
  }
  for (float strength : {3.0f, 5.8f}) {  // real timer: wind, let go, wait
    Motor m = base;
    Control k(m, c, feel("real timer"), strength);
    k.run(3);
    check(k.k.index == 0 && k.k.alarm == 0 && k.k.left == 0, "real timer: does nothing before it is wound", k.k.index);
    const double zero = m.th;
    turnBy(k, m, (3 * 6 + 3) * DEG, 0.5);
    check(k.k.index == 3, "  wound to position", k.k.index);
    m.hand = letGo;
    double t = 0, rang = -1, quiet = -1, off = 0;
    double at[3] = {-1, -1, -1};
    int knocks = 0;
    for (; t < 190; t += 0.05) {
      k.run(0.05);
      if (k.k.index < 3 && at[k.k.index] < 0) at[k.k.index] = t;
      if (k.k.alarm > 0 && rang < 0) rang = t;
      if (rang >= 0 && k.k.alarm == 0 && quiet < 0) quiet = t;
      if (rang >= 0) knocks += k.k.knock > 0;
      if (t > 2 && t < 180) off = fmax(off, fabs((m.th - zero) / DEG - (18 - (t - 0.5) / 10)));
    }
    snprintf(name, 120, "  %.1f V, 3 minutes: ends after (s)", strength);
    check(!k.tripped && fabs(rang - 180.5) < 0.6, name, rang);
    check(fabs(at[2] - at[1] + 60) < 0.11 && fabs(at[1] - rang + 60) < 0.11, "  position 2 to 1 takes (s)", at[1] - at[2]);
    check(off < 2.2, "  dial against real time, worst (deg)", off);
    check(fabs(quiet - rang - 3) < 0.11 && knocks > 15, "  then shakes for (s)", quiet - rang);
    check(k.k.index == 0 && fabs(m.th - zero) < 2 * DEG, "  and stands at 0, off by (deg)", (m.th - zero) / DEG);
    const double moves = restless(k, m);
    check(moves < 0.1, "  still moving (deg)", moves);
    turnBy(k, m, (10 * 6 + 3) * DEG, 0.6);  // wind again, change it while it runs
    m.hand = letGo;
    k.run(75);
    check(k.k.index == 9 && k.k.left > 0, "  wound to 10, after 75 s at", k.k.index);
    const int clicksBefore = k.clicks;
    turnBy(k, m, (5 * 6 + 3) * DEG, 0.8);
    check(k.k.index >= 13 && k.k.index <= 14 && k.clicks - clicksBefore >= 4 && k.k.left == 0,
          "  turned up while running, a clicked dial again, at", k.k.index);
    k.run(0.3);
    k.k.index = 1;  // set by the Mac
    m.hand = letGo;
    k.run(58);
    check(k.k.index == 1, "  set to 1 from outside, after 58 s at", k.k.index);
    k.run(4);
    check(k.k.index == 0 && k.k.alarm > 0, "  after 62 s it shakes, at", k.k.index);
    turnBy(k, m, (2 * 6 + 3) * DEG, 0.3);
    k.run(0.3);  // springy fingers take a moment to get over the last click
    check(k.k.alarm == 0 && k.k.index == 2, "  winding it stops the shaking, at", k.k.index);
    turnBy(k, m, -5 * 6 * DEG, 0.5);
    check(k.k.index == 0 && k.k.left == 0 && k.k.alarm == 0, "  turned back to 0 by hand: no alarm, at", k.k.index);
  }
  {  // a whole hour, without losing time
    Motor m = base;
    Control k(m, c, feel("real timer"), 5.0f);
    k.k.index = 60;
    double t = 0;
    for (; t < 3700 && k.k.alarm == 0 && !k.tripped; t += 0.1) k.run(0.1);
    check(fabs(t - 3600.5) < 0.6, "real timer: an hour takes (s)", t);
  }
  {
    Motor m = base;
    Control k(m, c, feel("heartbeat"), 5.0f);
    int lub = 0, dub = 0, was = 0;
    k.each = [&] {
      if (k.k.knock > was) (fabsf(k.k.knockForce) > 0.6f ? lub : dub)++;
      was = k.k.knock;
    };
    k.run(60);
    check(lub >= 58 && lub <= 63 && abs(lub - dub) <= 1, "heartbeat: beats in a minute at rest", lub);
    check(fabs(k.k.turned) < 3 * DEG, "  the knocks moved it by (deg)", k.k.turned / DEG);
    m.hand = [](double, double w) { return 0.01 * (20 - w); };
    k.run(6);
    lub = 0;
    k.run(10);
    check(lub >= 26 && lub <= 29, "  beats in 10 s of fast turning", lub);
    m.hand = letGo;
    const double peak = k.k.rate;
    k.run(4);
    const double middle = k.k.rate;
    k.run(6);
    check(peak < 172 && middle > 80 && k.k.rate < 75 && !k.tripped, "  10 s later the rate is", k.k.rate);
    double before = m.th;
    m.hand = [](double, double) { return 8e-3 + 1.5e-3; };
    k.run(1);
    check(m.th - before > 90 * DEG, "  a light finger turns it by (deg)", (m.th - before) / DEG);
  }
}

static void sectionWheels() {
  for (int dir : {1, -1}) {
    setUp(dir);
    for (double flick : {15.0, 30.0, -30.0})
      for (float strength : {3.0f, 5.0f, 5.8f})
        for (double fr : {4.5e-3, 6e-3, 7e-3}) {
          Motor m = base;
          m.friction = fr;
          m.R *= fr < 5e-3 ? 1.1 : fr > 6.5e-3 ? 0.9 : 1.0;  // the observer's motor is never quite right
          Control k(m, c, feel("wheel of fortune"), strength);
          m.hand = [flick](double, double w) { return 0.01 * (flick - w); };
          k.run(0.3);
          m.hand = letGo;
          const double from = m.th, start = fabs(m.w);
          const int first = k.k.index;
          double t = 0, faster = 0, stands = 0;
          double speeds[400];
          int n = 0;
          for (; t < 20; t += 0.05) {
            const double at = m.th;
            k.run(0.05);
            if (fabs(m.th - at) > 0.3 * DEG) stands = t;
            if (n < 400) speeds[n++] = fabs(m.th - at) / 0.05;
          }
          // speed over 0.5 s must not rise again: that would be a peg taken for a hand
          for (int i = 20; i + 10 < n; i++) {
            double a = 0, b = 0;
            for (int j = 0; j < 10; j++) { a += speeds[i - 10 + j] / 10; b += speeds[i + j] / 10; }
            faster = fmax(faster, b - a);
          }
          const double turns = fabs(m.th - from) / 2 / PI_F;
          snprintf(name, 120, "wheel %+d, %.1f V, friction %.1f, flicked to %.0f rad/s: stands after (s)", dir, strength, fr * 1e3, start);
          check(!k.tripped && stands > (fabs(flick) > 20 ? 2.5 : 1.2) && stands < 12, name, stands);
          check(turns > (fabs(flick) > 20 ? 4 : 1), "  turns", turns);
          check(faster < 0.8, "  sped up again by (rad/s)", faster);
          check(abs(k.k.index - first) > 20 && fabs(k.k.x) < 4.5 * DEG, "  rests between two pegs, off the middle (deg)", k.k.x / DEG);
          const double moves = restless(k, m);
          check(moves < 0.1, "  still moving (deg)", moves);
        }
  }
  setUp(1);
  {
    Motor m = base;
    Control k(m, c, feel("wheel of fortune"), 5.0f);
    turnBy(k, m, 8 * DEG, 0.3);
    k.run(3);
    check(!k.tripped && k.k.index == 0, "wheel: held against a peg for 3 s, not taken for a fault (deg)", k.k.x / DEG);
    turnBy(k, m, 90 * DEG, 3);
    check(!k.tripped && abs(k.k.index - 6) <= 1, "  turned on slowly, pegs", k.k.index);
  }
  for (int dir : {1, -1}) {
    setUp(dir);
    for (float strength : {3.0f, 5.0f, 5.8f})
      for (double turns : {0.5, 1.5, -2.8}) {
        Motor m = base;
        Control k(m, c, feel("wind-up"), strength);
        const double zero = m.th, sign = turns > 0 ? 1 : -1;
        turnBy(k, m, turns * 2 * PI_F, 0.5 + fabs(turns));
        k.run(0.3);
        const double held = fabs(k.k.seen.volts);
        m.hand = letGo;
        k.fastest = 0;
        double over = 0, t = 0, nearly = 0;
        for (; t < 6; t += 0.01) {
          const double at = m.th;
          k.run(0.01);
          over = fmax(over, -(m.th - zero) * sign / DEG);
          if (fabs(m.th - at) > 0.05 * DEG) nearly = t;
        }
        snprintf(name, 120, "wind-up %+d, %.1f V, %.1f turns: rests off the start by (deg)", dir, strength, turns);
        check(!k.tripped && fabs(m.th - zero) < 25 * DEG, name, (m.th - zero) / DEG);
        check(over > 20 && over < fabs(turns) * 360 * 0.7, "  overshoot (deg)", over);
        check(k.fastest > 8, "  top speed (rad/s)", k.fastest);
        check(nearly < 4, "  at rest after (s)", nearly);
        check(held > strength * 0.25, "  pull while wound (V)", held);
        const double moves = restless(k, m);
        check(moves < 0.1, "  still moving (deg)", moves);
      }
  }
  setUp(1);
  // The motor is never quite the one the code expects, and a wound-up knob must not swing for ever.
  int cases = 0, swinging = 0, most = 0;
  double longest = 0;
  for (int late : {0, 2, 6})
    for (double inertia : {0.7, 1.0, 1.3, 2.0})
      for (double ke : {0.75, 1.0, 1.25})
        for (double friction : {2e-3, 4e-3, 6e-3})
          for (double cogging : {0.0, 8e-3})
            for (float strength : {3.0f, 5.0f})
              for (bool wound : {false, true}) {
                Motor m = base;
                m.J *= inertia;
                m.ke *= ke;
                m.friction = friction;
                m.cogging = cogging;
                Control k(m, c, feel("wind-up"), strength);
                k.late = late;
                k.run(0.2);
                k.k.x += wound ? 1000 * DEG : 30 * DEG;
                if (!wound && cases % 4 == 0) k.k.wheel += 30;  // as x does
                double t = 0, stands = 0;
                for (double at = m.th; t < 8 && t - stands < 0.6; t += 0.05, at = m.th) {
                  k.run(0.05);
                  if (fabs(m.th - at) > 0.3 * DEG) stands = t;
                  most = k.k.swings > most ? k.k.swings : most;
                }
                cases++;
                longest = fmax(longest, stands);
                if (stands > 6 || k.tripped) {
                  swinging++;
                  printf("      swings on: late %d, inertia %.1f, ke %.2f, friction %.0f, cogging %.0f, %.0f V, wound %d%s\n", late,
                         inertia, ke, friction * 1e3, cogging * 1e3, strength, wound, k.tripped ? ", off" : "");
                }
              }
  snprintf(name, 120, "wind-up with %d wrong motors: still swinging after 6 s", cases);
  check(swinging == 0, name, swinging);
  check(longest < 6, "  the longest stands after (s)", longest);
  printf("      at most %d times through the middle\n", most);
  {
    Motor m = base;
    Control k(m, c, feel("wind-up"), 5.0f);
    for (int i = 0; i < 3; i++) {
      turnBy(k, m, 2 * PI_F, 0.8);
      k.run(0.2);
    }
    turnBy(k, m, 30 * DEG, 0.4);
    check(k.k.seen.volts < -4.9 && !k.tripped, "wind-up: 30 deg past the end pushes back with (V)", -k.k.seen.volts);
  }
}

static void sectionFishing() {
  auto torqueAt = [](float tug, double speed) {  // what a hand needs to turn at this speed
    Motor m = base;
    Control k(m, c, FEEL_FISHING, 5.0f);
    k.k.tug = tug;
    double sum = 0;
    int n = 0;
    double goal = m.th;
    m.hand = [&](double th, double w) {
      const double t = 0.5 * (goal - th) - 0.003 * (w - speed);
      if (n >= 0) { sum += t; n++; }
      return t;
    };
    k.each = [&] { goal += speed * 0.5e-3; };
    k.run(0.5);
    sum = n = 0;
    k.run(1.0);
    return sum / n * 1e3 * (speed < 0 ? -1 : 1);
  };
  const double loose = torqueAt(0, 6), against = torqueAt(0.5f, -6), held = torqueAt(0.5f, -0.01), plainBack = torqueAt(0, -6);
  check(loose > 7 && loose < 25, "fishing: turning at 6 rad/s without a fish takes (mNm)", loose);
  check(fabs(loose - plainBack) < 1.5, "  the other way takes (mNm)", plainBack);
  check(held > 25, "  holding against half a tug takes (mNm)", held);
  check(against > held, "  reeling in against it at 6 rad/s takes (mNm)", against);
  const double drag = loose - 6, dragAgainst = against - held;
  check(dragAgainst > 1.3 * drag, "  the drag is then this many times heavier", dragAgainst / drag);
  for (int dir : {1, -1}) {
    setUp(dir);
    for (float strength : {3.0f, 5.0f, 5.8f})
      for (float tug : {0.3f, 1.0f, -1.0f}) {
        Motor m = base;
        Control k(m, c, FEEL_FISHING, strength);
        k.k.tug = tug;
        k.run(20);
        snprintf(name, 120, "fishing %+d, %.1f V, tug %.1f, nobody holds: top speed (rad/s)", dir, strength, tug);
        check(!k.tripped && k.fastest < LINE_SPEED, name, k.fastest);
        if (fabsf(tug) == 1) check(k.k.turned * tug > 10, "  takes line, turns in 20 s", k.k.turned / 2 / PI_F);
        k.k.tug = 0;
        const double from = m.th;
        k.run(0.5);
        check(fabs(m.th - from) < 60 * DEG, "  after the tug it runs on by (deg)", (m.th - from) / DEG);
        const double moves = restless(k, m);
        check(moves < 0.1, "  still moving (deg)", moves);
      }
  }
  setUp(1);
  {  // holding against tugs that come and go
    Motor m = base;
    Control k(m, c, FEEL_FISHING, 5.8f);
    const double at = m.th;
    m.hand = [at](double th, double w) { return 0.5 * (at - th) - 0.003 * w; };
    double worst = 0;
    for (int i = 0; i < 40; i++) {
      k.k.tug = i % 2 ? 1 : -0.8f;
      k.run(0.1);
      worst = fmax(worst, fabs(m.th - at) / DEG);
    }
    check(!k.tripped && worst < 14, "fishing: a hand holds sudden tugs within (deg)", worst);
  }
}

static void sectionLimits() {
  // Any input: never more than the strength, never NaN.
  auto random = [](float lo, float hi) { return lo + (hi - lo) * (rand() / (float)RAND_MAX); };
  Profile mixed{"custom"};
  mixed.step = 5 * DEG;
  mixed.count = 256;
  mixed.detent = mixed.spring = mixed.pulse = 1;
  mixed.weight = 0.2f;
  int bad = 0, badPosition = 0;
  for (int i = 0; i <= PROFILE_COUNT; i++) {
    const Profile &p = i < PROFILE_COUNT ? PROFILES[i] : mixed;
    for (int run = 0; run < 40; run++) {
      Knob k;
      knobReset(k, p);
      const float wild = run % 4 == 0 ? PI_F : run % 4 == 1 ? 0.05f : run % 4 == 2 ? 0.001f : 0.0f;
      for (int j = 0; j < 20000; j++) {
        if (rand() % 200 == 0) k.goal = random(-1, 1) * (rand() % 2 ? 2.1e8f * DEG : 10.0f);
        if (rand() % 200 == 0) k.following = rand() % 2;
        if (rand() % 200 == 0) k.tug = random(-1, 1);
        if (rand() % 200 == 0) k.secret = rand() % 101 - 1;
        if (rand() % 200 == 0) k.drive = random(-400, 400) * DEG;
        if (rand() % 200 == 0) knobKnock(k, random(0, 1));
        if (rand() % 200 == 0) k.missed = rand() % 20;
        if (rand() % 2000 == 0 && p.count > 0) k.index = rand() % p.count;
        const float strength = j % 1000 == 0 ? 0.0f : random(0, V_LIMIT);
        const float d = random(-wild, wild);
        const float v = knobStep(k, p, d, d / TICK_S, strength, random(0, 0.05f));
        if (!(fabsf(v) <= strength)) bad++;
        if (!isfinite(k.x) || !isfinite(k.turned) || (p.count > 0 && (k.index < 0 || k.index >= p.count))) badPosition++;
      }
    }
  }
  check(bad == 0, "random input: results beyond the strength or NaN", bad);
  check(badPosition == 0, "  positions out of range", badPosition);
  {  // after 1000 turns a float has steps of 0.03 deg, but nothing may get lost
    Knob k;
    k.turned = 2000 * PI_F;
    const float from = k.turned;
    for (int i = 0; i < 1000000; i++) knobStep(k, PROFILES[6], 3.8e-4f, 0.77f, 5, 0.02f);
    check(fabsf(k.turned - from - 380) < 0.05f, "a million small steps far out add up to (rad)", k.turned - from);
  }
  for (int i = 0; i < PROFILE_COUNT; i++) {  // a knock in every feel: felt, and it does not turn the knob
    Motor m = base;
    Control k(m, c, i, 5.0f);
    k.k.following = true;
    k.run(0.6);
    if (PROFILES[i].extra == Extra::Heartbeat) while (k.k.knock > 0 || k.k.phase > 0.2f) k.run(0.5e-3);
    if (PROFILES[i].extra == Extra::Metronome) while (k.k.knock > 0 || k.k.beat > MINUTE / 4) k.run(0.5e-3);
    const double from = m.th;
    const int index = k.k.index;
    k.fastest = 0;
    knobKnock(k.k, 0.6f);
    k.run(0.2);
    snprintf(name, 120, "knock, %s: moves on by (deg)", PROFILES[i].name);
    check(k.fastest > 1 && fabs(m.th - from) < 2 * DEG && k.k.index == index, name, (m.th - from) / DEG);
  }
}

// Nobody touches it: a knock may shake the shaft, but it must not turn into another position.
static void sectionKnocks() {
  int cases = 0, moved = 0, buzzing = 0, newBuzz = 0;
  double farthest = 0, thrown = 0;
  auto stays = [&](Control &k, Motor &m, const char *what, int index, float strength) {
    cases++;
    if (k.p.detent > 0) farthest = fmax(farthest, fabs(k.k.x) / DEG);
    // Nothing holds the shaft in "fine 0-255", so hard knocks can really turn it by one of its 1 deg steps.
    const int slack = k.p.detent == 0 && k.p.step < 1.5f * DEG ? 1 : 0;
    if (abs(k.k.index - index) <= slack && !k.tripped) return;
    moved++;
    printf("      %s, %.1f V, friction %.1f, cogging %.1f, inertia %.0f: position %d instead of %d\n", what, strength,
           m.friction * 1e3, m.cogging * 1e3, m.J * 1e6, k.k.index, index);
    if (k.tripped) printf("      and switched off\n");
  };
  int n = 0;
  for (float strength : {3.0f, 5.0f, 5.8f})
    for (double friction : {1.5e-3, 3e-3, 6e-3})
      for (double cogging : {0.0, 2.5e-3, 10e-3, 15e-3})  // the strong ones show what the real motor did
        for (double load : {0.0, 1.5e-3}) {  // load: a cable or a knob that is not balanced
          Motor m = base;
          m.friction = friction;
          m.cogging = cogging;
          m.th += 0.37 * DEG * n++;  // another place on the cogs each time
          m.J *= n % 2 ? 1 : 0.7;    // light and a little late matches what the board did with stronger beats
          const int late = n / 2 % 2;
          m.hand = [load](double, double) { return load; };
          {
            Motor o = m;
            Control k(o, c, feel("metronome"), strength);
            k.late = late;
            k.k.index = n % 3 == 0 ? 168 : 80;
            k.run(0.4);  // it may slide to a cog before the first beat
            const int index = k.k.index;
            double lo = o.th, hi = o.th;
            k.each = [&] { lo = fmin(lo, o.th); hi = fmax(hi, o.th); };
            k.run(60);
            thrown = fmax(thrown, (hi - lo) / DEG);
            stays(k, o, "metronome for a minute", index, strength);
          }
          {
            Motor o = m;
            Control k(o, c, feel("real timer"), strength);
            k.late = late;
            k.k.alarm = ALARM_TICKS;
            k.run(4);
            stays(k, o, "real timer shaking", 0, strength);
          }
          for (int i = 0; i < PROFILE_COUNT; i++) {  // B, ten times
            const Profile &p = PROFILES[i];
            if (p.step == 0 || p.pull > 0 || p.magnets || p.extra == Extra::Metronome || (p.detent == 0 && load > 0)) continue;
            Motor o = m;
            Control k(o, c, i, strength);
            k.late = late;
            k.run(0.3);
            const int index = k.k.index;
            // Some strong clicks buzz on by themselves on a light motor, once they were touched.
            Motor alone = o;
            Control twin(alone, c, i, strength);
            twin.late = late;
            twin.k.x += 0.4f * p.step;
            twin.run(1.5);
            if (p.detent > 0 && restless(twin, alone) > 1) {
              buzzing++;
              newBuzz += i > 22;
              continue;
            }
            for (int j = 0; j < 10; j++) {
              knobKnock(k.k, 1);
              k.run(j < 5 ? 0.03 : 0.2);
            }
            stays(k, o, p.name, index, strength);
          }
          {
            Motor o = m;
            o.friction = 6e-3;  // measured; the flywheel relies on it
            Control k(o, c, feel("wheel of fortune"), strength);
            k.late = late;
            const auto side = o.hand;
            o.hand = [](double, double w) { return 0.01 * (20 - w); };
            k.run(0.3);
            o.hand = side;
            k.run(10);
            const int index = k.k.index;
            k.run(5);
            stays(k, o, "wheel of fortune, after it stopped", index, strength);
          }
        }
  snprintf(name, 120, "knocks: positions changed without a hand, of %d cases", cases);
  check(moved == 0, name, moved);
  check(newBuzz == 0, "  new feels that buzz on without a knock", newBuzz);
  printf("      left out: %d cases of old feels that buzz on a light motor without a knock\n", buzzing);
  check(farthest < 4.5, "  farthest off a position (deg)", farthest);
  check(thrown < 2, "  metronome: the beats throw the shaft about by (deg)", thrown);
  for (float strength : {3.0f, 5.8f})
    for (double speed : {5.0, 40.0, -5.0, -40.0}) {  // but a hand still turns it, between and during the beats
      Motor m = base;
      Control k(m, c, feel("metronome"), strength);
      k.k.index = 120;
      turnBy(k, m, copysign(41, speed) * DEG, 41 / fabs(speed));
      k.run(0.5);
      snprintf(name, 120, "metronome, %.1f V, turned 41 deg at %.0f deg/s: positions", strength, speed);
      check(fabs(k.k.index - 120 - k.k.turned / (2 * DEG)) <= 1 && abs(k.k.index - 120) > 15, name, k.k.index - 120);
    }
}

static void sectionGuard() {
  int cases = 0, trips = 0, spinning = 0;
  double longest = 0;
  // set: what the Mac or a hand did before. 0 is the old check: a push, and nothing else.
  for (int set = 0; set < 5; set++)
    for (int flip : {0, 1})
      for (int e = flip ? 0 : 60; e <= (flip ? 330 : 300); e += flip ? 60 : 30)  // flipped, an offset is only another start
        for (int i = 0; i < PROFILE_COUNT; i++) {
          const Profile &p = PROFILES[i];
          const bool moves = p.extra == Extra::Follow || p.extra == Extra::Fishing || p.extra == Extra::WindUp ||
                             p.extra == Extra::Pegs || p.extra == Extra::Timer || p.extra == Extra::Heartbeat;
          if (set > 0 && !moves) continue;
          Motor m = base;
          Calibration bad = c;
          bad.offset += e * DEG;
          if (flip) bad.dir = -bad.dir;
          Control k(m, bad, i, 5.0f);
          m.w = set % 2 ? -5 : 5;
          if (set > 0) {
            const float side = set % 2 ? 1 : -1;
            k.k.following = true;
            k.k.goal = side * (set < 3 ? 1.0f : 200.0f);
            k.k.tug = side * (set < 3 ? 1.0f : 0.4f);
            if (p.extra == Extra::Timer) k.k.index = 30;
            if (p.extra == Extra::WindUp) k.k.x = side * (set < 3 ? 6 : 18);
            if (p.extra == Extra::Pegs) { m.w = side * 30; k.k.wheel = side * 30; }
            if (p.extra == Extra::Heartbeat) m.w = side * 30;
            if (set > 2 && p.extra == Extra::Fishing)
              k.each = [&k, n = 0]() mutable { if (++n % 1500 == 0) k.k.tug = -k.k.tug; };
          }
          // Where a feel moves by itself, only the way against that is a fault.
          double t = 0, travelled = 0, away = 0, back = 0;
          for (double a = m.th; t < 20 && !k.tripped; t += 0.1, a = m.th) {
            k.run(0.1);
            const double d = m.th - a;
            travelled += fabs(d);
            away = fmax(0, away - (k.k.heading < 0 ? -d : d));
            if (k.k.heading * d > 0) back = fmax(back, fabs(d) / 0.1);
          }
          cases++;
          if (k.tripped) longest = fmax(longest, t);
          trips += k.tripped;
          const bool wrong = k.k.heading == 0 ? travelled > 10 * 2 * PI_F
                                              : away > 5 * 2 * PI_F || (p.extra != Extra::WindUp && back > 1.5 * MOVE_SPEED);
          if (!k.tripped && wrong) {  // less than that is rattling on the spot
            spinning++;
            printf("      still spinning: %s, set %d, calibration off by %d, direction %s, %.1f rad/s, %.1f turns in 20 s\n",
                   p.name, set, e, flip ? "wrong" : "right", m.w, travelled / 2 / PI_F);
          }
          if (p.extra == Extra::Follow && set > 0 && e == 180 && !flip) check(k.tripped, "guard: follow, field reversed, off after (s)", t);
          if (p.extra == Extra::Fishing && set > 0 && e == 180 && !flip) check(k.tripped, "guard: fishing, field reversed, off after (s)", t);
          if (p.extra == Extra::WindUp && set > 0 && e == 180 && !flip) check(k.tripped, "guard: wind-up, field reversed, off after (s)", t);
        }
  printf("      wrong calibration: %d of %d cases switched off, slowest after %.1f s\n", trips, cases, longest);
  check(spinning == 0, "wrong calibration: cases left spinning by themselves", spinning);
}

// Drawn curves: whatever is drawn, the knob rests, does not turn by itself, and stays within its limits.
static void sectionCurves() {
  const struct { const char *name; float (*force)(float); } SHAPES[] = {
      {"sine", [](float x) { return -sinf(2 * PI_F * x); }},
      {"narrow valley", [](float x) { x = x > 0.5f ? x - 1 : x; return fabsf(x) < 0.15f ? -sinf(x / 0.15f * PI_F) : 0.0f; }},
      {"sawtooth", [](float x) { return x < 0.8f ? -0.25f : 1.0f; }},
      {"two valleys", [](float x) { return -0.5f * sinf(2 * PI_F * x) - 0.7f * sinf(4 * PI_F * x); }},
      {"needles", [](float x) { return (int)(x * CURVE_POINTS + 0.5f) % 2 ? 1.0f : -1.0f; }},
      {"pushes one way", [](float) { return 1.0f; }},
      {"noise", [](float) { return rand() / (float)RAND_MAX * 2 - 1; }},
  };
  for (const auto &shape : SHAPES)
    for (float step : {3.0f, 15.0f, 45.0f, 180.0f}) {
      float curve[CURVE_POINTS], sum = 0, steepest = 0, highest = 0;
      for (int i = 0; i < CURVE_POINTS; i++) curve[i] = shape.force(i / (float)CURVE_POINTS);
      curveFit(curve, step * DEG, 1.0f);
      for (int i = 0; i < CURVE_POINTS; i++) {
        sum += curve[i];
        highest = fmaxf(highest, fabsf(curve[i]));
        steepest = fmaxf(steepest, (curve[i] - curve[(i + 1) % CURVE_POINTS]) * CURVE_POINTS / (step * DEG) * CURVE_WIDTH);
      }
      snprintf(name, 120, "curve %s, %.0f deg: all forces add up to", shape.name, step);
      check(fabsf(sum) < 0.001f, name, sum);
      check(steepest < 1.03f, "  steepest place, 1 = the limit", steepest);
      double moves = 0, drift = 0;
      bool tripped = false;
      for (float strength : {3.0f, 5.8f})
        for (double friction : {1.5e-3, 6e-3})
          for (double start : {0.0, 0.3, 0.45, 0.6}) {
            Motor m = base;
            m.friction = friction;
            if (friction < 6e-3) m.J *= 0.7;  // light and a little late, the hardest case
            Control k(m, c, 0, strength);
            k.late = friction < 6e-3;
            k.p = clicks("custom", step, 0, 1.0f);
            k.p.curve = curve;
            m.th += start * step * DEG;
            k.k.x = start * step * DEG;
            k.run(1.5);
            const double from = m.th;
            moves = fmax(moves, restless(k, m));
            k.run(1);
            drift = fmax(drift, fabs(m.th - from) / DEG);
            tripped |= k.tripped;
          }
      check(moves < 0.3 && !tripped, "  let go, still moving (deg)", moves);
      check(drift < 0.3, "  turned by itself in 1.2 s (deg)", drift);
      if (step != 15) continue;
      Motor m = base;
      Control k(m, c, 0, 5.0f);
      k.p.curve = curve;
      turnBy(k, m, 2 * PI_F, 2.0);
      check(abs(k.k.index - 24) <= 1 && !k.tripped, "  one turn by hand: position", k.k.index);
      check(highest > 0.1f || !strcmp(shape.name, "pushes one way") || !strcmp(shape.name, "needles"), "  strongest force left", highest);
    }
  {  // the ends stay walls
    float curve[CURVE_POINTS];
    for (int i = 0; i < CURVE_POINTS; i++) curve[i] = SHAPES[0].force(i / (float)CURVE_POINTS);
    curveFit(curve, 30 * DEG, 0.7f);
    Motor m = base;
    Control k(m, c, 2, 5.0f);
    k.p.curve = curve;
    turnBy(k, m, 300 * DEG, 2.0);
    check(k.k.index == 9 && !k.tripped, "curve with walls, turned too far: position", k.k.index);
    m.hand = letGo;
    k.run(2);
    check(fabs(k.k.x) < 3 * DEG, "  let go: off the last position (deg)", k.k.x / DEG);
  }
  auto random = [](float lo, float hi) { return lo + (hi - lo) * (rand() / (float)RAND_MAX); };
  int bad = 0;
  for (int run = 0; run < 200; run++) {
    float curve[CURVE_POINTS];
    for (float &point : curve) point = random(-1, 1);
    Profile p = clicks("custom", random(2, 180), run % 2 ? 0 : 256, random(0, 1));
    curveFit(curve, p.step, p.detent);
    p.curve = curve;
    Knob k;
    knobReset(k, p);
    for (int j = 0; j < 20000; j++) {
      const float d = random(-1, 1) * (run % 3 == 0 ? PI_F : run % 3 == 1 ? 0.05f : 0.001f), strength = random(0, V_LIMIT);
      if (!(fabsf(knobStep(k, p, d, d / TICK_S, strength, 0.02f)) <= strength)) bad++;
    }
  }
  check(bad == 0, "curves, random input: results beyond the strength or NaN", bad);
}

int main(int argc, char **argv) {
  const struct { const char *name; void (*run)(); } SECTIONS[] = {
      {"rest", sectionRest}, {"hands", sectionHands}, {"motion", sectionMotion}, {"follow", sectionFollow},
      {"dials", sectionDials}, {"clocks", sectionClocks}, {"wheels", sectionWheels}, {"fishing", sectionFishing},
      {"limits", sectionLimits}, {"knocks", sectionKnocks}, {"guard", sectionGuard}, {"curves", sectionCurves}};
  bool any = false;
  for (const auto &s : SECTIONS) {
    if (argc > 1 && strcmp(argv[1], s.name)) continue;
    any = true;
    srand(1);
    setUp(1);
    s.run();
  }
  if (!any) printf("no such section\n");
  printf("%d checks, %d failures\n", checks, failures);
  return !any || failures != 0;
}
