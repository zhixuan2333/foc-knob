#pragma once
#include <stdint.h>
#include <stdlib.h>
// How the knob feels: turns shaft movement into a voltage. No hardware access, so test/sim.cpp
// can run the same code on a computer.
#include <math.h>

#include "foc_math.h"

constexpr float PI_F = 3.14159265f;
constexpr float DEG = PI_F / 180.0f;

inline float wrapPi(float a) {
  a = fmodf(a + PI_F, 2.0f * PI_F);
  return a < 0.0f ? a + PI_F : a - PI_F;
}

// One feel. Everything left at 0 is off, and the parts can be mixed.
// Forces are 0..1 of the set strength. web/index.html has the same list with its texts (FEELS).
struct Profile {
  const char *name;
  float step = 0;        // rad between positions
  int count = 0;         // number of positions with a wall at each end, 0 = endless
  float range = 0;       // rad between the walls when there are no positions, 0 = endless
  float detent = 0;      // click force
  float spring = 0;      // force back to the middle (or to the start), reached at springFull
  float springFull = 60 * DEG;
  float pull = 0;        // constant force back to the start
  float weight = 0;      // drag in volts per rad/s
  bool coast = false;    // cancel the motor's own braking, so that only friction is left
  float flywheel = 0;    // feels like a wheel this many times as heavy as the rotor, without friction
  float slipmat = 0;     // turn by itself at Knob::drive, as if held by friction of this force
  float pulse = 0;       // a short knock at every position
  float snap = 0.55f;    // past this part of a step the next position takes over; 0.5 would buzz
  uint32_t magnets = 0;  // bit n: only position n clicks
  bool ratchet = false;  // turns one way only
  bool fromStart = false;  // begins at the start instead of the middle, and springs back there
};

constexpr Profile clicks(const char *name, float deg, int count, float detent) {
  Profile p{name};
  p.step = deg * DEG;
  p.count = count;
  p.detent = detent;
  return p;
}
constexpr Profile with(Profile p, void (*change)(Profile &)) {
  change(p);
  return p;
}

constexpr Profile PROFILES[] = {
    clicks("24 clicks", 15, 0, 0.7f),
    clicks("60 fine clicks", 6, 0, 0.5f),
    clicks("10 positions with walls", 30, 10, 0.7f),
    with({"smooth with walls"}, [](Profile &p) { p.range = 270 * DEG; }),
    with({"springs back to the middle"}, [](Profile &p) { p.spring = 0.8f; }),
    clicks("on/off switch", 60, 2, 1.0f),
    with({"free"}, [](Profile &p) { p.coast = true; }),
    clicks("12 heavy clicks", 30, 0, 1.0f),
    clicks("24 light clicks", 15, 0, 0.35f),
    clicks("rough", 3, 0, 0.6f),
    with(clicks("knocks", 15, 0, 0), [](Profile &p) { p.pulse = 0.9f; }),
    clicks("32 positions, strong", 8.226f, 32, 0.8f),
    with(clicks("magnets here and there", 7, 32, 1.0f),
         [](Profile &p) { p.snap = 0.7f; p.magnets = 1u << 2 | 1u << 10 | 1u << 21 | 1u << 22; }),
    clicks("3-way switch", 45, 3, 1.0f),
    clicks("fine 0-255", 1, 256, 0),
    with({"flywheel"}, [](Profile &p) { p.flywheel = 5; }),
    with({"thick"}, [](Profile &p) { p.weight = 0.2f; }),
    with(clicks("back to the middle with clicks", 10, 13, 0.45f), [](Profile &p) { p.spring = 0.75f; }),
    with(clicks("kitchen timer", 6, 60, 0.15f),
         [](Profile &p) { p.pull = 0.45f; p.weight = 0.15f; p.fromStart = true; }),
    with({"heavier and heavier"},
         [](Profile &p) { p.range = 270 * DEG; p.spring = 1.0f; p.springFull = 270 * DEG; p.fromStart = true; }),
    with(clicks("ratchet", 15, 0, 0.5f), [](Profile &p) { p.ratchet = true; }),
    clicks("Mac volume", 5.4f, 51, 0.45f),
    with({"record"}, [](Profile &p) { p.slipmat = 0.35f; }),
};
constexpr int PROFILE_COUNT = sizeof(PROFILES) / sizeof(PROFILES[0]);

constexpr float DETENT_WIDTH_MIN = 2.5f * DEG;  // stiffer than this and it buzzes
constexpr float WALL_WIDTH = 5.0f * DEG;  // full force this far into a wall
constexpr int PULSE_TICKS = 6;            // each half of a knock, 3 ms
constexpr float TICK_S = 500e-6f;
constexpr float BRAKE = 0.054f;           // volts per rad/s the motor brakes itself with, a little less than measured
constexpr float FRICTION_VOLTS = 0.45f;   // measured
constexpr float ROTOR_ACCEL = 660.0f;     // rad/s2 per volt, measured
constexpr float OBSERVER = 100.0f;        // rad/s, how fast the acceleration estimate follows
constexpr float HAND_MIN = 110.0f;        // rad/s2, less than this is not a hand but wrong friction
constexpr float FOLLOW = 0.06f;           // volts per rad/s that hold the shaft to the wanted speed
constexpr float COAST_S = 4.0f;           // the wheel loses its speed in about this time
constexpr float MAT_STRETCH = 2.0f * DEG; // the slipmat slips when the record is this far off
constexpr float SLIP = 45.0f * DEG;       // pushed further than this, the wall moves along

// Estimates speed and acceleration. Differentiating the angle twice would give mostly noise, so the
// motor's own equation predicts the movement and the measured angle corrects it. What the equation
// cannot explain is `outside`: friction, cogging and the hand, as an acceleration of the rotor.
struct Observer {
  float error = 0.0f;    // measured minus predicted angle, rad
  float speed = 0.0f;    // rad/s
  float outside = 0.0f;  // rad/s2
  float volts = 0.0f;    // applied during the last step
  void step(float delta) {
    error += delta - speed * TICK_S;
    const float gain = OBSERVER * TICK_S;
    speed += (ROTOR_ACCEL * (volts - BRAKE * speed) + outside) * TICK_S + 3 * OBSERVER * gain * error;
    outside += OBSERVER * OBSERVER * gain * error;
    error -= 3 * gain * error;
  }
};

struct Knob {
  Observer seen;
  int index = 0;   // position
  float x = 0.0f;  // rad from the current position, or from the start / middle without positions
  float wheel = 0.0f;  // speed of the imagined flywheel, rad/s
  float lead = 0.0f;   // how far the turntable is ahead of the record, rad
  float drive = 0.0f;  // turntable speed, rad/s; set from outside
  int pulse = 0;   // ticks left of a knock, the sign is its direction
};

inline void knobReset(Knob &k, const Profile &p) {
  k.index = p.fromStart ? 0 : p.count / 2;
  k.x = p.fromStart || p.step > 0.0f ? 0.0f : p.range * 0.5f;
  k.pulse = 0;
  k.wheel = k.lead = 0.0f;
  k.seen = Observer();
}

// One control step. `delta` is how far the shaft turned since the last one (rad), `velocity` in
// rad/s, `strength` and the result in volts, `damping` in volts per rad/s.
inline float knobStep(Knob &k, const Profile &p, float delta, float velocity, float strength,
                      float damping) {
  k.x += delta;
  float push = 0.0f;
  float over = 0.0f;   // how far past a wall
  float at = k.x;      // rad from where the spring and the pull lead to
  if (p.step > 0.0f) {
    const int before = k.index;
    while (k.x > p.snap * p.step && (p.count == 0 || k.index < p.count - 1)) {
      k.index++;
      k.x -= p.step;
    }
    while (k.x < -p.snap * p.step && (p.count == 0 || k.index > 0) && !p.ratchet) {
      k.index--;
      k.x += p.step;
    }
    if (k.index != before && p.pulse > 0.0f) k.pulse = (k.index > before ? 2 : -2) * PULSE_TICKS;
    const bool holds = p.magnets == 0 || (k.index < 32 && (p.magnets >> k.index & 1));
    const float width = fmaxf(0.25f * p.step, DETENT_WIDTH_MIN);
    if (holds) push = -p.detent * clampf(k.x / width, -1.0f, 1.0f);
    if (p.count > 0 && ((k.index == p.count - 1 && k.x > 0.0f) || (k.index == 0 && k.x < 0.0f))) over = k.x;
    if (p.ratchet && k.x < 0.0f) over = k.x;
    at = (k.index - (p.fromStart || p.count == 0 ? 0.0f : (p.count - 1) * 0.5f)) * p.step + k.x;
  } else if (p.range > 0.0f) {
    if (k.x < 0.0f) over = k.x;
    if (k.x > p.range) over = k.x - p.range;
    if (!p.fromStart) at = k.x - p.range * 0.5f;
  } else if (p.spring > 0.0f) {
    const float limit = p.springFull + SLIP;
    at = k.x = clampf(k.x, -limit, limit);
  }

  push -= p.spring * clampf(at / p.springFull, -1.0f, 1.0f);
  push -= p.pull * clampf(at / DETENT_WIDTH_MIN, 0.0f, 1.0f);
  if (over != 0.0f) {
    push = -clampf(over / WALL_WIDTH, -1.0f, 1.0f);
    if (fabsf(over) > SLIP) k.x -= over - copysignf(SLIP, over);
  }
  if (k.pulse != 0) {
    const bool first = abs(k.pulse) > PULSE_TICKS;
    push += (k.pulse > 0) == first ? p.pulse : -p.pulse;
    k.pulse += k.pulse > 0 ? -1 : 1;
  }
  float volts = push * strength - p.weight * velocity;
  k.seen.step(delta);
  const float speed = k.seen.speed;
  if (p.flywheel > 0.0f) {
    // The hand is what is left after friction. It turns the wheel; the motor makes the shaft follow.
    const float friction = -FRICTION_VOLTS * ROTOR_ACCEL * clampf(speed, -1.0f, 1.0f);
    const float hand = k.seen.outside - friction;
    float gain = (hand - clampf(hand, -HAND_MIN, HAND_MIN)) / p.flywheel;
    k.wheel += 20.0f * (speed - k.wheel) * TICK_S;  // so that it does not run ahead of the fingers
    gain -= k.wheel / COAST_S + clampf(k.wheel / TICK_S, -1.0f, 1.0f);
    k.wheel = clampf(k.wheel + gain * TICK_S, -90.0f, 90.0f);
    const float moving = clampf(fabsf(k.wheel) - 0.2f, 0.0f, 1.0f);  // lets go when it stands
    volts += BRAKE * speed + moving * (gain - k.seen.outside) / ROTOR_ACCEL + FOLLOW * (k.wheel - speed);
  } else if (p.coast) {
    volts += BRAKE * velocity;
  } else {
    volts -= damping * velocity;
  }
  if (p.slipmat > 0.0f) {
    k.lead = clampf(k.lead + k.drive * TICK_S - delta, -MAT_STRETCH, MAT_STRETCH);
    const float limit = p.slipmat * strength;
    volts = clampf(BRAKE * speed - k.seen.outside / ROTOR_ACCEL + limit * k.lead / MAT_STRETCH +
                       FOLLOW * (k.drive - speed), -limit, limit);
  }
  k.seen.volts = clampf(volts, -strength, strength);
  return k.seen.volts;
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

// Notices a motor that drives itself round, which means the calibration is wrong. Fingers have
// to let go and grip again, so nobody turns a knob four times round without a pause.
struct RunawayGuard {
  float travel = 0.0f;
  float pause = 0.0f;   // seconds of standing nearly still
  float strain = 0.0f;  // seconds of a push that no hand keeps up on a free wheel
  bool check(const Profile &p, const Knob &k, float delta, float velocity, float dt) {
    if (p.flywheel > 0.0f) {
      strain = fabsf(k.seen.outside) > 420.0f ? strain + dt : fmaxf(strain - dt, 0.0f);
      return strain > 1.0f;
    }
    if (p.step == 0.0f && p.range == 0.0f && p.spring == 0.0f && p.weight == 0.0f && p.slipmat == 0.0f) return false;
    pause = fabsf(velocity) < 1.0f ? pause + dt : 0.0f;
    if (pause > 0.03f || (p.slipmat > 0.0f && k.drive != 0.0f)) travel = 0.0f;  // a record is meant to turn
    travel += delta;
    return fabsf(travel) > (p.slipmat > 0.0f ? 8 : 4) * 2 * PI_F;
  }
};
