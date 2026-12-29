#pragma once
#include <math.h>

// Set per motor in zephyr/CMakeLists.txt. The L6230 allows 1.4 A RMS.
#ifndef V_LIMIT_VOLTS
#define V_LIMIT_VOLTS 1.0f
#endif
#ifndef V_START_VOLTS
#define V_START_VOLTS 0.3f
#endif
constexpr float V_LIMIT = V_LIMIT_VOLTS;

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
