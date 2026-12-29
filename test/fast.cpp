// Turning as fast as the motor can (fastVolts of foc_math.h) on the simulated motor.
//   c++ -std=c++17 -O2 -Izephyr/src test/fast.cpp -o /tmp/fast && /tmp/fast
#include "motor.h"

int main() {
  srand(1);
  for (int dir : {1, -1}) for (double R : {6.33, 11.1}) for (float rpm : {1000.0f, -1000.0f}) {
    setUp(dir);
    Motor m = base;
    m.R = R;
    const float vbus = 12.0f, dt = 0.5e-3f, target = rpm * 2 * PI_F / 60;
    float last = m.read(), vel = 0;
    double most = 0, current = 0, from = 0, held = 0;
    for (int i = 0; i < 8000; i++) {  // the last second a hand holds it
      if (i == 4000) from = m.th;
      if (i == 6000) from = (m.th - from) / 2 / PI_F * 60;
      if (i == 6000) m.hand = [](double, double w) { return -clampf(0.01 * w, -0.03, 0.03); };
      const float a = m.read();
      m.run(0.15e-3);
      vel += (wrapPi(a - last) / dt - vel) * dt / (0.002f + dt);
      last = a;
      // The sensor may count the other way: the target is in its terms, as on the board.
      const float volts = fastVolts(target, vel, vbus);
      const Phases p = fullRangeDuties(volts, pushAngle(c, a + vel * FAST_LATE_S, 1.0f), vbus);
      m.va = vbus * (2 * p.u - p.v - p.w) / 3;
      m.vb = vbus * (p.v - p.w) / sqrt(3.0);
      m.run(0.35e-3);
      most = fmax(most, fabs(m.w));
      current = fmax(current, hypot(m.ia, m.ib));
    }
    held = fabs(m.w);
    snprintf(name, 120, "sensor %+d, %.1f ohm, %+.0f rpm: speed", dir, R, rpm);
    check(fabs(from * dir / rpm - 1) < 0.05, name, from);
    check(most < 1.1 * fabs(target), "  fastest (rad/s)", most);
    check(current < 1.0, "  most current (A)", current);
    check(held < 5, "  held by a hand (rad/s)", held);
  }
  printf("%d checks, %d failures\n", checks, failures);
  return failures != 0;
}
