#pragma once
#include <math.h>

// No hardware access here, so that test/ can run the same code on a computer.

// For the MiToot 2804 100T: 5.6 ohm per phase, 5.8 V / (5.6 + 0.73) ohm = 0.92 A. The L6230 allows 1.4 A RMS.
// Another motor needs other limits, here and for SOUND_VOLTS and SOUND_BIAS. The BR2804 of the kit has nearly 0 ohm.
constexpr float V_LIMIT = 5.8f;
constexpr float V_START = 5.0f;

constexpr float MOTOR_KE = 0.056f;  // volts per rad/s, measured (docs/HARDWARE.md)

constexpr float PI_F = 3.14159265f;
constexpr float DEG = PI_F / 180.0f;

inline float wrapPi(float a) {
  a = fmodf(a + PI_F, 2.0f * PI_F);
  return a < 0.0f ? a + PI_F : a - PI_F;
}

struct Phases {
  float u, v, w;  // duty, 0..1
};

inline float clampf(float x, float lo, float hi) {
  return x < lo ? lo : (x > hi ? hi : x);
}

// Voltage vector of `volts` at electrical angle `theta` (rad), centred on 50 % duty.
inline Phases phaseDuties(float volts, float theta, float vbus) {
  const float a = clampf(volts, 0.0f, V_LIMIT) / vbus;
  const float k = 2.0943951f;  // 120 deg
  return {0.5f + a * cosf(theta), 0.5f + a * cosf(theta - k), 0.5f + a * cosf(theta + k)};
}

// The same without the V_LIMIT cap, using the whole supply: a sine up to 0.58 x vbus, and above
// that the tops are cut off, up to plain six-step at 0.64 x vbus.
inline Phases fullRangeDuties(float volts, float theta, float vbus) {
  const float k = 2.0943951f;
  float d[3] = {volts / vbus * cosf(theta), volts / vbus * cosf(theta - k), volts / vbus * cosf(theta + k)};
  const float middle = 0.5f * (fmaxf(d[0], fmaxf(d[1], d[2])) + fminf(d[0], fminf(d[1], d[2])));
  for (float &x : d) x = clampf(0.5f + x - middle, 0.0f, 1.0f);
  return {d[0], d[1], d[2]};
}

// VBUS divider on the IHM07M1: 169k / 9.31k
inline float vbusFromPin(float pinVolts) {
  return pinVolts * (169.0f + 9.31f) / 9.31f;
}

// 3V3 -- NTC 10k -- pin -- 4.7k -- GND. B value is assumed, so this is approximate.
inline float tempFromPin(float pinVolts) {
  const float v = clampf(pinVolts, 0.01f, 3.29f);
  const float r = 4700.0f * (3.3f - v) / v;
  return 1.0f / (1.0f / 298.15f + logf(r / 10000.0f) / 3435.0f) - 273.15f;
}

// MT6701: 0x03 = angle[13:6], 0x04[7:2] = angle[5:0]
inline float angleFromRegisters(unsigned char hi, unsigned char lo) {
  return (((unsigned)hi << 6) | (lo >> 2)) * 360.0f / 16384.0f;
}

struct Calibration {
  int dir = 1;           // -1 if the sensor counts down when the field turns forward
  float offset = 0.0f;   // rad, electrical
};
constexpr int POLE_PAIRS = 7;

inline float electricalAngle(const Calibration &c, float mech) {
  return wrapPi(c.dir * POLE_PAIRS * mech - c.offset);
}

// The field angle that pushes hardest in the direction of `volts`.
inline float pushAngle(const Calibration &c, float mech, float volts) {
  return electricalAngle(c, mech) + (volts >= 0.0f ? c.dir : -c.dir) * 0.5f * PI_F;
}

// Turning as fast as the motor can (about 125 rad/s from 12 V). The engine is made for feels: it stops at 40 rad/s
// and its V_LIMIT leaves nothing over the voltage the turning motor makes itself. Here only what is left after that
// voltage is limited, because that is what drives the current: a hand can still hold it.
constexpr float FAST_SPEED = 40.0f;      // rad/s, a drive above this is ours
constexpr float FAST_SPEED_MAX = 105.0f;
constexpr float FAST_PUSH = 2.0f;        // volts
constexpr float FAST_LATE_S = 0.0007f;   // from reading the angle to the current: the field has to be ahead
inline float fastVolts(float target, float velocity, float vbus) {
  target = clampf(target, -FAST_SPEED_MAX, FAST_SPEED_MAX);
  const float volts = MOTOR_KE * velocity + (target > 0.0f ? 0.3f : -0.3f) + 0.15f * (target - velocity);
  const float made = MOTOR_KE * velocity;
  return clampf(clampf(volts, made - FAST_PUSH, made + FAST_PUSH), -0.56f * vbus, 0.56f * vbus);
}

// Collects (field angle, shaft angle) pairs while the field drags the rotor round.
struct CalibrationFit {
  float c[2] = {0, 0}, s[2] = {0, 0};
  int n = 0;
  void add(float field, float mech) {
    for (int i = 0; i < 2; i++) {
      const float e = wrapPi((i ? -1 : 1) * POLE_PAIRS * mech - field);
      c[i] += cosf(e);
      s[i] += sinf(e);
    }
    n++;
  }
  // `travel` is the shaft movement while the field turned forward. Returns the fit quality, 0..1.
  float solve(float travel, Calibration &out) const {
    const int i = travel < 0.0f;
    out.dir = i ? -1 : 1;
    out.offset = atan2f(s[i], c[i]);
    return n ? sqrtf(c[i] * c[i] + s[i] * s[i]) / n : 0.0f;
  }
};
