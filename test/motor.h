#pragma once
// A simulated MiToot 2804 on a computer, and how to calibrate it. Inductance is a guess, so this checks logic
// and stability margins, not how it will feel.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "foc_math.h"

struct Motor {
  // ke, friction and inertia measured on 2026-12-28 (docs/HARDWARE.md), R is the shop's value + the driver.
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

static char name[120];
static Motor base;  // calibrated, standing
static Calibration c;
static const auto letGo = [](double, double) { return 0.0; };

static void setUp(int dir) {
  float there;
  base = Motor();
  base.sensorDir = dir;
  calibrate(base, c, there);
  base.w = 0;
}
