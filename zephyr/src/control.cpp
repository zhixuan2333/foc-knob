// The 2 kHz loop. It is the only thread that talks to the sensor, and nothing in it waits for the
// serial line.
#include "control.h"

#include <math.h>

#include "board.h"
#include "calibration.h"
#include "driver.h"
#include "jobs.h"
#include "sensor.h"
#include "sound.h"
#include "timing.h"

static const uint32_t TICK_US = 500;
static const uint32_t ANGLE_LOST_US = 10000;
static const float RAMP_V_PER_S = 1.0f;
static const float SPIN_ELEC_HZ = 2.0f;
static const float VELOCITY_FILTER_S = 0.002f;
// The motor has no temperature sensor. Pushing against a wall for long is eased off to this many
// volts (about 3 W); clicks are too short to reach it.
static const float VOLTS_NONSTOP = 3.5f;
static const float HEAT_S = 60.0f;
static const float SOUND_REACH = 0.57f;  // of the supply: up to there a sine keeps its shape

State state;
K_MUTEX_DEFINE(stateLock);
K_TIMER_DEFINE(tickTimer, nullptr, nullptr);
K_MSGQ_DEFINE(news, sizeof(const char *), 4, 4);
K_SEM_DEFINE(knobStarted, 0, 1);
K_THREAD_STACK_DEFINE(controlStack, 2048);
static struct k_thread controlThread;

const char *const STARTED = "started";
static volatile Job job = Job::None;
static const char *volatile stopReason = nullptr;

static RunawayGuard guard;
static float heat = 0.0f;     // volts squared, averaged over HEAT_S
static float applied = 0.0f;  // ramped volts, Hold and Spin
static float theta = 0.0f;
static uint32_t lastGood = 0;  // cycles, last good angle

const Profile &feel() { return state.profile < PROFILE_COUNT ? PROFILES[state.profile] : state.custom; }

static void tell(const char *text) { k_msgq_put(&news, &text, K_NO_WAIT); }

const char *nextNews() {
  const char *text;
  return k_msgq_get(&news, &text, K_NO_WAIT) == 0 ? text : nullptr;
}

void turnOff(const char *why) {
  Locked l;
  enableOutputs(false);
  runPwm(false);
  clearSound();
  applied = 0.0f;
  state.volts = 0.0f;
  state.mode = Mode::Off;
  if (why) tell(why);
}

static void start(Mode next) {
  Locked l;
  if (state.mode == next) {
    turnOff("stopped");
    return;
  }
  if (const char *why = problem()) {
    turnOff(why);
    return;
  }
  applied = 0.0f;
  writeDuty(phaseDuties(0.0f, theta, vbus));
  state.mode = next;
  runPwm(true);
  enableOutputs(true);
  tell(STARTED);
}

void startField(Mode mode) { start(mode); }

void selectProfile(int next) {
  Locked l;
  state.profile = next;
  knobReset(state.knob, feel());
  state.knob.following = false;
  state.knob.tug = 0.0f;
  state.softStart = 0.0f;
  guard = RunawayGuard();
}

static void startKnob() {
  float deg;
  if (!readAngle(deg)) {
    turnOff("angle sensor lost");
    return;
  }
  Locked l;
  state.mech = deg * DEG;
  state.velocity = state.softStart = 0.0f;
  expectedRate = 0.0f;
  knobReset(state.knob, feel());
  state.knob.missed = 0;
  state.knob.turned = state.knob.turnedRest = state.knob.goal = 0.0f;
  state.knob.following = false;
  guard = RunawayGuard();
  start(Mode::Knob);
  state.slowestTickUs = state.lateTicks = 0;
  lastGood = cycles();
}

static void knobTick(uint32_t t0, uint32_t missed) {
  float deg;
  const bool ok = readAngle(deg);
  Locked l;
  if (state.mode != Mode::Knob) return;  // switched off meanwhile
  state.lateTicks += missed;
  state.knob.missed += missed;
  if (!ok) {
    state.knob.missed++;
    if (usSince(lastGood) > ANGLE_LOST_US) turnOff("angle sensor lost");
    return;
  }
  Knob &knob = state.knob;
  const float dt = (t0 - lastGood) / (float)CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC;
  lastGood = t0;
  const float mech = deg * DEG;
  const float delta = wrapPi(mech - state.mech);
  state.mech = mech;
  if (dt > 0.0f) state.velocity += (delta / dt - state.velocity) * dt / (VELOCITY_FILTER_S + dt);
  const float velocity = state.velocity;
  expectedRate = velocity / DEG;
  state.softStart = fminf(state.softStart + 2.0f * dt, 1.0f);
  state.moved += delta;
  state.movedLow = fminf(state.movedLow, state.moved);
  state.movedHigh = fmaxf(state.movedHigh, state.moved);

  // the Mac has gone, or has nothing more to say
  const uint32_t now = millis();
  if (now - state.driveTime > 2000) knob.drive = 0.0f;
  if (now - state.goalTime > 1000) knob.following = false;
  if (now - state.tugTime > 300) knob.tug = 0.0f;

  const float ease = heat > VOLTS_NONSTOP * VOLTS_NONSTOP ? VOLTS_NONSTOP / sqrtf(heat) : 1.0f;
  const float strength = state.target * state.softStart * ease;
  const float volts = knobStep(knob, feel(), delta, velocity, strength, state.damping);
  state.volts = volts;
  if (knob.knock > 0) state.knockTime = now;
  // the clicks come first, the sound gets what is left of the supply
  const float room = fminf(SOUND_VOLTS * state.softStart * ease, fmaxf(V_LIMIT, SOUND_VOLTS) - fabsf(volts));
  const float sound = clampf(nextSound(dt), 0.0f, fminf(room, SOUND_REACH * vbus - fabsf(volts)));
  const float soundNow = sound * soundLevel();
  heat += (volts * volts + soundNow * soundNow - heat) * dt / HEAT_S;
  if (guard.check(feel(), knob, delta, velocity, dt)) {
    turnOff("the motor keeps driving itself round, calibrate again (c)");
    return;
  }

  // 1 V forward; everything else is a multiple of it
  const Phases one = fullRangeDuties(1.0f, wrapPi(pushAngle(state.calibration, mech, 1.0f)), vbus);
  const auto duties = [&one](float v) {
    return Phases{0.5f + v * (one.u - 0.5f), 0.5f + v * (one.v - 0.5f), 0.5f + v * (one.w - 0.5f)};
  };
  if (sound > 0.0f) writeSound(duties(volts), duties(volts + sound));
  else writeDuty(duties(volts));

  state.slowestTickUs = MAX(state.slowestTickUs, usSince(t0));
}

// Hold and Spin need no sensor: a fixed or slowly turning field pulls the rotor along.
static void fieldTick(float dt) {
  Locked l;
  if (state.mode != Mode::Hold && state.mode != Mode::Spin) return;
  if (state.mode == Mode::Spin) theta = fmodf(theta + 2.0f * PI_F * SPIN_ELEC_HZ * dt, 2.0f * PI_F);
  const float step = RAMP_V_PER_S * dt;
  applied = clampf(state.target, applied - step, applied + step);
  writeDuty(phaseDuties(applied, theta, vbus));
}

// With the output off, the page still shows the shaft turned by hand.
static void idleRead() {
  static uint32_t last = 0;
  if ((!state.streaming && !state.showAngle) || millis() - last < 20) return;
  last = millis();
  expectedRate = 0.0f;
  float deg;
  const bool ok = readAngle(deg);
  Locked l;
  state.angleOk = ok;
  if (ok) state.mech = deg * DEG;
}

static void runJob(Job which) {
  switch (which) {
    case Job::StartKnob:
      startKnob();
      k_sem_give(&knobStarted);
      break;
    case Job::Calibrate: calibrate(); break;
    case Job::SpeedTest: runTest(false); break;
    case Job::ShowRun: runTest(true); break;
    case Job::SensorTest: testSensor(); break;
    case Job::None: break;
  }
  Locked l;
  state.busy = Busy::No;
  state.lastCommand = millis();
}

static void controlLoop(void *, void *, void *) {
  k_timer_start(&tickTimer, K_USEC(TICK_US), K_USEC(TICK_US));
  uint32_t last = cycles();
  for (;;) {
    const uint32_t expired = k_timer_status_sync(&tickTimer);
    const uint32_t t0 = cycles();
    feedWatchdog();
    if (job != Job::None) {
      runJob(job);
      job = Job::None;
      k_timer_status_get(&tickTimer);  // the ticks missed meanwhile do not count
      last = cycles();
      continue;
    }
    if (state.mode == Mode::Knob) {
      knobTick(t0, expired > 1 ? expired - 1 : 0);
    } else {
      if (state.mode != Mode::Off) fieldTick((t0 - last) / (float)CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC);
      idleRead();
    }
    last = t0;
  }
}

void startJob(Job which) {
  stopReason = nullptr;
  {
    Locked l;
    if (which == Job::Calibrate) state.busy = Busy::Calibrating;
    if (which == Job::SpeedTest || which == Job::ShowRun) state.busy = Busy::Running;
  }
  k_sem_reset(&knobStarted);
  job = which;
  if (which == Job::StartKnob) k_sem_take(&knobStarted, K_FOREVER);
}

bool jobRunning() { return job != Job::None && job != Job::StartKnob; }

void stopJob(const char *why) {
  Locked l;
  if (!stopReason) stopReason = why;
}

const char *jobStop() {
  feedWatchdog();
  return stopReason;
}

void allowOutputs() {
  Locked l;
  if (!stopReason) enableOutputs(true);
}

void controlInit() {
  state.calibrated = loadCalibration(state.calibration);
  knobReset(state.knob, feel());
  k_thread_create(&controlThread, controlStack, K_THREAD_STACK_SIZEOF(controlStack), controlLoop, nullptr, nullptr,
                  nullptr, K_PRIO_PREEMPT(1), K_FP_REGS, K_NO_WAIT);
}
