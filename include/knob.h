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

// What a feel does beyond the forces below. Each has its own few lines in knobStep.
enum class Extra : uint8_t { None, Pegs, Follow, Secret, Metronome, Timer, Heartbeat, WindUp, Fishing };

// One feel. Everything left at 0 is off, and the parts can be mixed.
// Forces are 0..1 of the set strength. web/index.html has the same list with its texts (FEELS).
struct Profile {
  const char *name;
  float step = 0;        // rad between positions
  int count = 0;         // number of positions with a wall at each end, 0 = endless
  float range = 0;       // rad between the walls when there are no positions, 0 = endless
  float detent = 0;      // click force
  const float *curve = nullptr;  // the force over one step instead of plain clicks, CURVE_POINTS values, see curveFit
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
  Extra extra = Extra::None;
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
    with(clicks("wheel of fortune", 15, 0, 0.3f),
         [](Profile &p) { p.flywheel = 8; p.pulse = 0.25f; p.extra = Extra::Pegs; }),
    with({"follow"}, [](Profile &p) { p.extra = Extra::Follow; }),
    with(clicks("safe", 3.6f, 0, 0.35f), [](Profile &p) { p.extra = Extra::Secret; }),
    clicks("scroll", 10, 0, 0.3f),
    with({"scratch"}, [](Profile &p) { p.slipmat = 0.35f; }),
    with(clicks("metronome", 2, 169, 0.45f), [](Profile &p) { p.snap = 0.8f; p.extra = Extra::Metronome; }),
    with(clicks("real timer", 6, 61, 0.45f), [](Profile &p) { p.fromStart = true; p.extra = Extra::Timer; }),
    with({"heartbeat"}, [](Profile &p) { p.coast = true; p.extra = Extra::Heartbeat; }),
    with({"wind-up"}, [](Profile &p) {
      p.flywheel = 8; p.pull = 0.25f; p.spring = 0.35f; p.springFull = 3 * 360 * DEG; p.fromStart = true; p.extra = Extra::WindUp;
    }),
    with({"fishing"}, [](Profile &p) { p.weight = 0.06f; p.extra = Extra::Fishing; }),
};
constexpr int PROFILE_COUNT = sizeof(PROFILES) / sizeof(PROFILES[0]);

// The feels the firmware has to know by number.
constexpr int FEEL_FOLLOW = 24, FEEL_FISHING = 32;
static_assert(PROFILE_COUNT == 33 && PROFILES[FEEL_FOLLOW].extra == Extra::Follow &&
              PROFILES[FEEL_FISHING].extra == Extra::Fishing, "the numbers in docs/PROTOCOL.md have moved");

constexpr float DETENT_WIDTH_MIN = 2.5f * DEG;  // stiffer than this and it buzzes
constexpr float DETENT_WIDTH_FULL = 5.0f * DEG; // the same for a click with the full strength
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
constexpr int KNOCK_TICKS = 84;           // a knock and the time the shaft gets to calm down, 42 ms
constexpr float KNOCK_BRAKE = 0.03f;       // volts per rad/s, meanwhile
constexpr float KNOCK_HAND = 2.0f * DEG;  // turned this far between knocks, it is a hand
constexpr int MINUTE = 120000;            // ticks
constexpr float PEG_DRAG = 20.0f;         // rad/s2 that a peg takes from the wheel at most
constexpr float PEG_COAST_S = 8.0f;
constexpr float UNWIND_S = 0.7f;          // the swinging of the wound-up wheel dies down in about this time
constexpr int MAX_SWINGS = 7;             // after so many only a spring and brakes are left
constexpr float UNWIND_SPEED = 40.0f;     // rad/s, no faster than this
constexpr float MOVE_SPEED = 20.0f;       // rad/s, fastest movement by itself
constexpr float MOVE_ACCEL = 200.0f;      // rad/s2
constexpr float MOVE_STRETCH = 2.5f * DEG;  // pushes with all it may when the shaft is this far off
constexpr float FOLLOW_FORCE = 0.5f;      // of the strength, so that a hand wins
constexpr float SECRET = 1.7f;            // how much stronger the click at the secret position is
constexpr int TIMER_STEPS = 6;            // the real timer goes back in this many small ticks a minute
constexpr float TIMER_HAND = 3.0f * DEG;  // pushed this far off, there is a hand on the timer
constexpr int ALARM_TICKS = 6000;
constexpr float LINE_SPEED = 20.0f;       // rad/s, no fish is faster

constexpr int CURVE_POINTS = 32;
constexpr float CURVE_WIDTH = 7.5f * DEG;  // like DETENT_WIDTH_FULL; with 5 a light motor buzzed in some curves

// Makes a drawn curve safe to use. The points are forces, -1..1, spread evenly over one step and
// beginning at the position; the last is followed by the first. A force that does not add up to nothing
// would turn the knob for ever, and one that falls too steeply buzzes like a click that is too stiff.
// Only the steep places are made gentler, so that the rest keeps its shape.
inline void curveFit(float *curve, float step, float detent) {
  float mean = 0.0f;
  for (int i = 0; i < CURVE_POINTS; i++) mean += curve[i] / CURVE_POINTS;
  for (int i = 0; i < CURVE_POINTS; i++) curve[i] -= mean;
  const float most = step / CURVE_POINTS / CURVE_WIDTH / fmaxf(detent, 0.01f);
  float worst = 0.0f;
  for (int pass = 0; pass < 300; pass++) {
    worst = 0.0f;
    for (int i = 0; i < CURVE_POINTS; i++) {
      float &here = curve[i], &next = curve[(i + 1) % CURVE_POINTS];
      const float excess = here - next - most;
      if (excess <= 0.0f) continue;
      here -= 0.5f * excess;
      next += 0.5f * excess;
      worst = fmaxf(worst, excess);
    }
    if (worst < 0.02f * most) return;
  }
  for (int i = 0; i < CURVE_POINTS; i++) worst = fmaxf(worst, curve[i] - curve[(i + 1) % CURVE_POINTS]);
  if (worst > most) for (int i = 0; i < CURVE_POINTS; i++) curve[i] *= most / worst;
}

// `part` of a step from the position.
inline float curveAt(const float *curve, float part) {
  const float at = (part - floorf(part)) * CURVE_POINTS;
  const int i = (int)at;
  const float here = curve[i % CURVE_POINTS];
  return here + (at - i) * (curve[(i + 1) % CURVE_POINTS] - here);
}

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

  // Set from outside, and kept by knobReset.
  float goal = 0.0f;       // follow: where to go, rad, counted like `turned`
  bool following = false;  // follow: false = limp
  float tug = 0.0f;        // fishing: pull of the fish, -1..1 of the strength
  int secret = -1;         // safe: the position with another click, 0..99, -1 = none
  int missed = 0;          // calls of knobStep left out since the last one, for the clocks; cleared by it

  float turned = 0.0f;     // everything the shaft has turned, rad; not reset
  float turnedRest = 0.0f; // what did not fit into `turned`, which gets coarse after many turns
  int knock = 0;           // ticks left of a knobKnock
  float knockForce = 0.0f; // 0..1, the sign is its first direction
  bool caught = false;     // wheel of fortune: stands between two pegs; wind-up: near its middle
  int swings = 0;          // wind-up: times through the middle since it last stood
  bool knocked = false;    // there was a knobKnock, so not every movement is a hand
  float moved = 0.0f;      // which way the shaft turned last without a knock, +-KNOCK_HAND
  float heading = 0.0f;    // the sign is where a feel that moves by itself wants to go, 0 = nowhere
  int left = 0;            // real timer: ticks to go, 0 = not running
  int still = 0;           // real timer: ticks without a movement
  int alarm = 0;           // real timer: ticks left of the shaking
  int beat = 0;            // metronome: 1/MINUTE of a beat
  float rate = 60.0f;      // heartbeat: beats per minute
  float phase = 0.0f;      // heartbeat: part of the beat, 0..1
};

// One knock with 0..1 of the strength: there, twice as long back, and there again, which leaves
// the shaft where it was.
inline void knobKnock(Knob &k, float force) {
  force = force > 0.0f ? fminf(force, 1.0f) : 0.0f;
  k.knockForce = k.knockForce > 0.0f ? -force : force;  // the other way round each time, friction leaves a rest
  k.knock = KNOCK_TICKS;
  k.knocked = true;
}

inline void knobReset(Knob &k, const Profile &p) {
  k.index = p.fromStart ? 0 : p.extra == Extra::Metronome ? 80 : p.count / 2;  // 80 = 120 BPM
  k.x = p.fromStart || p.step > 0.0f ? 0.0f : p.range * 0.5f;
  k.pulse = 0;
  k.wheel = k.lead = 0.0f;
  k.seen = Observer();
  k.knock = k.left = k.still = k.alarm = k.beat = 0;
  k.heading = k.phase = k.moved = 0.0f;
  k.knocked = p.extra == Extra::Metronome;
  k.swings = 0;
  k.rate = 60.0f;
  k.caught = p.extra == Extra::Pegs || p.extra == Extra::WindUp;
}

// Moves the shaft over `way` rad without a jerk and holds it there, with at most `limit` volts.
// `lead` is how far the planned position is ahead of the shaft, `wheel` its speed.
inline float moveBy(Knob &k, float way, float delta, float limit) {
  const float rest = way - k.lead;
  const float far = fabsf(rest);
  const float top = fminf(fminf(sqrtf(1.4f * MOVE_ACCEL * far), 15.0f * far), MOVE_SPEED);
  const float gain = clampf(copysignf(top, rest) - k.wheel, -MOVE_ACCEL * TICK_S, MOVE_ACCEL * TICK_S);
  k.wheel += gain;
  k.lead += k.wheel * TICK_S - delta;
  if (fabsf(k.lead) > MOVE_STRETCH) {  // a hand holds or turns it: start again from there
    k.lead = copysignf(MOVE_STRETCH, k.lead);
    k.wheel += 0.05f * (clampf(k.seen.speed, -MOVE_SPEED, MOVE_SPEED) - k.wheel);
  }
  const float moving = clampf(fabsf(k.wheel) - 0.2f, 0.0f, 1.0f);  // at rest friction helps to hold
  const float volts = BRAKE * k.wheel + moving * (gain / TICK_S - k.seen.outside) / ROTOR_ACCEL +
                      limit * k.lead / MOVE_STRETCH + FOLLOW * (k.wheel - k.seen.speed);
  return clampf(volts, -limit, limit);
}

// The clock of the real timer. Returns true while it runs; otherwise it is a dial with clicks.
inline bool timerRuns(Knob &k, const Profile &p, float delta, int ticks) {
  if (k.left > 0) {
    const int top = k.index * MINUTE;
    if (k.left > top || k.left <= top - MINUTE) k.left = top;  // the index was set from outside
    k.left -= ticks;
    if (k.left <= top - MINUTE) {
      k.index--;
      k.x += p.step;
    }
    if (k.left <= 0) {
      k.left = 0;
      k.alarm = ALARM_TICKS;
    }
  } else {
    k.alarm = k.index > 0 || k.alarm <= ticks ? 0 : k.alarm - ticks;
    if (k.alarm % 1200 > 500 && k.knock <= KNOCK_TICKS - 16) knobKnock(k, 0.8f);  // no rest between them
    if (k.alarm > 0 && k.x > p.step) {  // no shaking gets that far: wound again
      k.alarm = k.knock = 0;
      k.moved = KNOCK_HAND;
    }
    k.lead += delta;  // here: how far it moved since it was last taken for still
    k.still += ticks;
    if (fabsf(k.lead) > 1.0f * DEG || k.index == 0) k.still = 0;
    if (k.still == 0) k.lead = 0.0f;
    if (k.still < 1000) return false;
    k.left = k.index * MINUTE;
    k.lead = k.wheel = 0.0f;
  }
  k.still = 0;
  return k.left > 0;
}

// Where the dial of a running timer belongs, rad from the current position.
inline float timerPlace(const Knob &k, const Profile &p) {
  return (k.index * MINUTE - k.left) / (MINUTE / TIMER_STEPS) * (-p.step / TIMER_STEPS);
}

// One control step. `delta` is how far the shaft turned since the last one (rad), `velocity` in
// rad/s, `strength` and the result in volts, `damping` in volts per rad/s.
inline float knobStep(Knob &k, const Profile &p, float delta, float velocity, float strength,
                      float damping) {
  const int ticks = 1 + k.missed;
  k.missed = 0;
  k.x += delta;
  const float more = delta + k.turnedRest;
  const float sum = k.turned + more;
  k.turnedRest = more - (sum - k.turned);
  k.turned = sum;

  bool creeping = false;  // the real timer moves the dial
  float detent = p.detent;
  switch (p.extra) {
    case Extra::Pegs:  // too slow for the next peg it is caught between two, until it is turned again
      if (k.caught) {
        k.wheel += 8.0f * (k.seen.speed - k.wheel) * TICK_S;
        k.caught = fabsf(k.wheel) < 3.0f;
        if (!k.caught && fabsf(k.seen.speed) > fabsf(k.wheel)) k.wheel = k.seen.speed;
      } else {
        k.caught = fabsf(k.wheel) < 1.0f;
      }
      if (!k.caught) detent = 0.0f;
      break;
    case Extra::WindUp:  // the last small swings would go on for long
      if (k.heading * k.x > 0.0f && fabsf(k.seen.speed) > 1.0f && k.swings < MAX_SWINGS) k.swings++;
      k.still = fabsf(k.seen.speed) < 0.5f ? k.still + ticks : 0;
      if (k.still > 200) k.swings = 0;
      k.heading = -k.x;
      k.caught = k.swings == MAX_SWINGS ||
                 (fabsf(k.x) < (k.caught ? 45.0f : 25.0f) * DEG && (k.caught || fabsf(k.wheel) < 7.0f));
      if (k.caught) k.wheel = k.seen.speed;
      break;
    case Extra::Secret:
      if (k.secret >= 0 && (k.index % 100 + 100) % 100 == k.secret) detent *= SECRET;
      break;
    case Extra::Metronome:
      k.beat += (k.index + 40) * ticks;
      if (k.beat >= MINUTE) {
        k.beat -= MINUTE;
        knobKnock(k, 0.5f);
      }
      break;
    case Extra::Timer:
      creeping = timerRuns(k, p, delta, ticks);
      if (creeping && k.knock == 0 && fabsf(k.x - timerPlace(k, p)) > TIMER_HAND) {
        creeping = false;
        k.left = 0;
        k.lead = 0.0f;
      }
      break;
    case Extra::Heartbeat: {
      const float effort = k.knock != 0 ? 0.0f : 110.0f * fminf(fabsf(k.seen.speed) / 15.0f, 1.0f);
      const float change = 60.0f + effort - k.rate;
      k.rate += change * (change > 0.0f ? 0.7f : 0.25f) * TICK_S * ticks;
      const float before = k.phase;
      k.phase += k.rate / 60.0f * TICK_S * ticks;
      if (before < 0.32f && k.phase >= 0.32f) knobKnock(k, 0.45f);
      if (k.phase >= 1.0f) {
        k.phase -= 1.0f;
        knobKnock(k, 0.8f);
      }
      break;
    }
    default: break;
  }

  float push = 0.0f;
  float over = 0.0f;   // how far past a wall
  float at = k.x;      // rad from where the spring and the pull lead to
  if (creeping) {
    at = 0.0f;
  } else if (p.step > 0.0f) {
    const int before = k.index;
    // Knocks can shake the shaft over to the next position. That counts only when a hand turns it there.
    if (k.knock == 0) k.moved = clampf(k.moved + delta, -KNOCK_HAND, KNOCK_HAND);
    const float hand = p.detent > 0.0f ? 0.5f * KNOCK_HAND : KNOCK_HAND;  // clicks also pull it back
    const bool up = !k.knocked || (k.knock == 0 && k.moved >= hand);
    const bool down = !k.knocked || (k.knock == 0 && k.moved <= -hand);
    while (up && k.x > p.snap * p.step && (p.count == 0 || k.index < p.count - 1)) {
      k.index++;
      k.x -= p.step;
    }
    while (down && k.x < -p.snap * p.step && (p.count == 0 || k.index > 0) && !p.ratchet) {
      k.index--;
      k.x += p.step;
    }
    if (k.index != before && p.pulse > 0.0f) k.pulse = (k.index > before ? 2 : -2) * PULSE_TICKS;
    const bool holds = p.magnets == 0 || (k.index < 32 && (p.magnets >> k.index & 1));
    const float width = fmaxf(0.25f * p.step, fmaxf(DETENT_WIDTH_MIN, p.detent * DETENT_WIDTH_FULL));
    if (p.curve) push = detent * curveAt(p.curve, k.x / p.step);
    else if (holds) push = -detent * clampf(k.x / width, -1.0f, 1.0f);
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
  if (p.extra == Extra::WindUp) {  // to both sides, and the end adds to the spring
    push -= p.pull * clampf(at / (20.0f * DEG), -1.0f, 1.0f);
    push -= clampf((at - clampf(at, -p.springFull, p.springFull)) / WALL_WIDTH, -1.0f, 1.0f);
  } else {
    push -= p.pull * clampf(at / DETENT_WIDTH_MIN, 0.0f, 1.0f);
  }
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
  // Whatever keeps a wound-up knob swinging, the brakes get harder until it stands.
  if (k.swings > 3) volts -= 0.03f * (k.swings - 3) * velocity;
  k.seen.step(delta);
  const float speed = k.seen.speed;
  if (p.flywheel > 0.0f && !k.caught) {
    // The hand is what is left after friction. It turns the wheel; the motor makes the shaft follow.
    const float friction = -FRICTION_VOLTS * ROTOR_ACCEL * clampf(speed, -1.0f, 1.0f);
    const float hand = k.seen.outside - friction;
    float gain = (hand - clampf(hand, -HAND_MIN, HAND_MIN)) / p.flywheel;
    k.wheel += 20.0f * (speed - k.wheel) * TICK_S;  // so that it does not run ahead of the fingers
    if (p.extra == Extra::Pegs) {  // a peg is harder to push the closer it comes, and gives nothing back
      const float way = k.wheel > 0.0f ? k.x : -k.x;
      gain -= copysignf(PEG_DRAG * clampf((way - 3.0f * DEG) / (4.0f * DEG), 0.0f, 1.0f), k.wheel);
      gain += k.wheel / COAST_S - k.wheel / PEG_COAST_S;
    }
    gain -= k.wheel / COAST_S + clampf(k.wheel / TICK_S, -1.0f, 1.0f);
    float top = 90.0f;
    if (p.extra == Extra::WindUp) {  // the spring turns the wheel, not just the shaft
      gain += push * strength * ROTOR_ACCEL / p.flywheel - k.wheel / UNWIND_S;
      top = UNWIND_SPEED;
    }
    k.wheel = clampf(k.wheel + gain * TICK_S, -top, top);
    const float moving = clampf(fabsf(k.wheel) - 0.2f, 0.0f, 1.0f);  // lets go when it stands
    if (p.extra == Extra::WindUp) volts *= 1.0f - moving;  // it is in `gain` already
    volts += BRAKE * speed + moving * (gain - k.seen.outside) / ROTOR_ACCEL + FOLLOW * (k.wheel - speed);
  } else if (p.extra == Extra::Follow) {
    k.heading = k.following ? k.goal - k.turned : 0.0f;
    if (k.following) {
      volts = moveBy(k, k.heading, delta, FOLLOW_FORCE * strength);
    } else {
      k.lead = 0.0f;
      k.wheel = clampf(speed, -MOVE_SPEED, MOVE_SPEED);
      volts = BRAKE * velocity;
    }
  } else if (creeping) {
    volts = moveBy(k, timerPlace(k, p) - k.x, delta, strength);
  } else if (p.extra == Extra::Fishing) {
    const float tug = clampf(k.tug, -1.0f, 1.0f);
    const float with = tug >= 0.0f ? velocity : -velocity;  // speed towards the fish
    k.heading = tug;
    volts += tug * strength * clampf(1.0f - with / LINE_SPEED, 0.0f, 1.0f);
    if (with < 0.0f) volts -= 2.0f * fabsf(tug) * p.weight * velocity;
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
  if (k.knock > 0) {
    // The throw goes with the square of the length, so it is shorter where the shaft could leave its place.
    const int quarter = p.extra == Extra::Metronome ? 3 : p.detent > 0.0f ? 4 : 6;
    const int part = (KNOCK_TICKS - k.knock) / quarter;
    if (part < 4) volts += (part == 1 || part == 2 ? -k.knockForce : k.knockForce) * strength;
    else if (p.detent > 0.0f) volts -= KNOCK_BRAKE * velocity;  // or it swings on in the click
    k.knock--;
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
// Where a feel moves by itself, only the way against its own direction counts.
struct RunawayGuard {
  float travel = 0.0f;
  float pause = 0.0f;   // seconds of standing nearly still
  float strain = 0.0f;  // seconds of a push that no hand keeps up on a free wheel
  bool check(const Profile &p, const Knob &k, float delta, float velocity, float dt) {
    if (p.flywheel > 0.0f && !k.caught && p.extra != Extra::WindUp) {
      strain = fabsf(k.seen.outside) > 420.0f ? strain + dt : fmaxf(strain - dt, 0.0f);
      return strain > 1.0f;
    }
    if (p.extra == Extra::Follow && !k.following) return false;  // limp
    if (p.extra != Extra::Follow && p.step == 0.0f && p.range == 0.0f && p.spring == 0.0f && p.weight == 0.0f && p.slipmat == 0.0f) return false;
    pause = fabsf(velocity) < 1.0f ? pause + dt : 0.0f;
    if (pause > 0.03f || (p.slipmat > 0.0f && k.drive != 0.0f)) travel = 0.0f;  // a record is meant to turn
    if (k.heading != 0.0f) travel = fmaxf(fabsf(travel) - copysignf(1.0f, k.heading) * delta, 0.0f);
    else travel += delta;
    return fabsf(travel) > (p.slipmat > 0.0f ? 8 : 4) * 2 * PI_F;
  }
};
