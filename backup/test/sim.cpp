// Runs the control code of include/knob.h against a simulated MiToot 2804 on a computer.
//   c++ -std=c++17 -O2 -DV_LIMIT_VOLTS=5.8f -Iinclude test/sim.cpp -o /tmp/knob_sim && /tmp/knob_sim
// Inductance is a guess, so this checks logic and stability margins,
// not how it will feel.
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "knob.h"

struct Motor {
  // From data/spin-*.txt: ke, friction and inertia measured, R is the shop's value + the driver.
  double R = 6.33, L = 2e-3, ke = 0.056, J = 2e-5, viscous = 2e-6, friction = 6e-3;
  double cogging = 2.5e-3;  // guess, 84 steps in one turn
  int sensorDir = 1;
  double sensorOffset = 1.234, wobble = 1.5 * DEG, noise = 0.03 * DEG;
  double th = 0, w = 0, ia = 0, ib = 0, va = 0, vb = 0;
  std::function<double(double, double)> hand = [](double, double) { return 0.0; };

  void field(float volts, float angle) {
    volts = clampf(volts, 0, V_LIMIT);
    va = volts * cos(angle);
    vb = volts * sin(angle);
  }
  void run(double seconds) {
    const double dt = 5e-6;
    for (int i = 0; i < (int)(seconds / dt + 0.5); i++) {
      const double e = POLE_PAIRS * th;
      ia += (va - R * ia + ke * w * sin(e)) / L * dt;
      ib += (vb - R * ib - ke * w * cos(e)) / L * dt;
      double t = 1.5 * ke * (-ia * sin(e) + ib * cos(e)) + hand(th, w) - viscous * w + cogging * sin(84 * th);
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

static int failures = 0;
static void check(bool ok, const char *what, double value) {
  printf("%s  %-58s %8.3f\n", ok ? "ok  " : "FAIL", what, value);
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
  Control(Motor &m, Calibration c, int profile, float strength)
      : m(m), c(c), p(PROFILES[profile]), strength(strength), last(m.read()) { knobReset(k, p); }
  void run(double seconds) {
    for (int i = 0; i < seconds * 2000 && !tripped; i++) {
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
        m.field(tripped ? 0 : fabsf(v), wrapPi(pushAngle(c, a, v)));
      }
      m.run(0.35e-3);
    }
  }
};

int main() {
  char name[120];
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
        double lo = 1e9, hi = -1e9;
        for (int j = 0; j < 400; j++) {
          k.run(0.5e-3);
          lo = fmin(lo, n.th);
          hi = fmax(hi, n.th);
        }
        snprintf(name, 120, "  %.0f V, %s: let go, still moving (deg)", strength, p.name);
        check(hi - lo < 0.3, name, (hi - lo) / DEG);
        const double rest = fabs(n.th - start) / DEG;
        // friction stops a spring short of the middle
        const double slack = p.spring > 0 ? n.friction / (1.5 * n.ke) * n.R / (p.spring * strength) * 60 + (p.step > 0 ? 10 : 0) : 0;
        if (rest > 3 + slack || k.tripped) check(false, "    did not return, off by (deg)", rest);
      }
    }
  }

  Motor base;
  Calibration c;
  float there;
  calibrate(base, c, there);
  base.w = 0;
  auto turnBy = [&](Control &k, Motor &m, double angle, double seconds) {  // fingers: stiff and damped
    const double from = m.th;
    double goal = from;
    m.hand = [&](double th, double w) { return 0.5 * (goal - th) - 0.003 * w; };
    for (int i = 0; i < 1000; i++) {
      goal = from + angle * (i + 1) / 1000;
      k.run(seconds / 1000);
    }
  };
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
    m.hand = [](double, double) { return 0.0; };
    k.run(2.0);
    snprintf(name, 120, "  let go: comes back out of the wall, beyond it (deg)");
    check(!k.tripped && k.k.x - PROFILES[i].range < 3 * DEG, name, (k.k.x - PROFILES[i].range) / DEG);
  }
  {
    Motor m = base;
    Control k(m, c, 4, 5.0f);
    turnBy(k, m, 700 * DEG, 3.0);
    m.hand = [](double, double) { return 0.0; };
    k.run(3.0);
    check(!k.tripped && fabs(k.k.x) < 10 * DEG, "spring after two forced turns: off the middle (deg)", k.k.x / DEG);
  }
  for (int i = 0; i < PROFILE_COUNT; i++) {  // turn there and back, let go: it has to come to rest
    const Profile &p = PROFILES[i];
    Motor m = base;
    Control k(m, c, i, 5.0f);
    turnBy(k, m, 100 * DEG, 0.6);
    if (!p.ratchet) turnBy(k, m, -70 * DEG, 0.4);
    m.hand = [](double, double) { return 0.0; };
    k.run(2.0);
    double lo = 1e9, hi = -1e9;
    for (int j = 0; j < 400; j++) {
      k.run(0.5e-3);
      lo = fmin(lo, m.th);
      hi = fmax(hi, m.th);
    }
    snprintf(name, 120, "turned and let go, %s: still moving (deg)", p.name);
    check(!k.tripped && ((hi - lo) / DEG < 0.3 || p.flywheel > 0), name, (hi - lo) / DEG);
    if (p.fromStart) check(k.k.index == 0 && fabs(k.k.x) < 35 * DEG, "  came back to the start, off by (deg)", k.k.x / DEG);
    if (p.ratchet) {
      const int before = k.k.index;
      turnBy(k, m, -30 * DEG, 0.5);
      check(k.k.index == before, "  ratchet does not go back: position", k.k.index);
    }
  }
  for (int i : {6, 15})
    for (double fr : {4.5e-3, 6e-3, 7e-3}) {  // brought to speed by fingers, then let go
      Motor m = base;
      m.friction = fr;
      Control k(m, c, i, 5.0f);
      m.hand = [](double, double w) { return 0.01 * (20 - w); };
      k.run(0.25);
      m.hand = [](double, double) { return 0.0; };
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
  {  // the turntable turns at its speed, can be held, and picks up again
    Motor m = base;
    Control k(m, c, 22, 5.0f);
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
      m.hand = [](double, double) { return 0.0; };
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
      m.hand = [](double, double) { return 0.0; };
      k.run(0.15);
    }
    check(!k.tripped && k.k.index >= 180, "20 quick twists are not taken for a runaway: position", k.k.index);
  }
  {
    int trips = 0, spinning = 0;
    double longest = 0;
    for (int e = 60; e <= 300; e += 30)
      for (int i = 0; i < PROFILE_COUNT; i++) {
        Motor m = base;
        Calibration bad = c;
        bad.offset += e * DEG;
        Control k(m, bad, i, 5.0f);
        m.w = 5;
        double t = 0, travelled = 0;
        for (double a = m.th; t < 20 && !k.tripped; t += 0.1, a = m.th) {
          k.run(0.1);
          travelled += fabs(m.th - a);
        }
        if (k.tripped) longest = fmax(longest, t);
        trips += k.tripped;
        if (!k.tripped && travelled > 10 * 2 * PI_F) {  // less than that is rattling on the spot
          spinning++;
          printf("      still spinning: %s, calibration off by %d, %.1f rad/s, %.1f turns in 20 s\n", PROFILES[i].name,
                 e, m.w, travelled / 2 / PI_F);
        }
      }
    printf("      wrong calibration: %d of %d cases switched off, slowest after %.1f s\n", trips,
           9 * PROFILE_COUNT, longest);
    check(spinning == 0, "wrong calibration: cases left spinning by themselves", spinning);
  }
  printf("%d failures\n", failures);
  return failures != 0;
}
