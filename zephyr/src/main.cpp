// The knob as a device of the Detent Dial page (dial-ui/): the engine of third_party/detent-dial decides
// the force, everything below it is this project's.
//
// Three threads, most urgent first:
//   controlLoop()  reads the shaft angle 2000 times a second and pushes the motor
//   supervise()    supply, temperature, driver fault and idle time; turns the output off
//   main()         the serial line and the blue button, which is the "press" of the knob
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#include "board.h"
#include "calibration.h"
#include "driver.h"
#include "link.h"
#include "sensor.h"
#include "serial.h"
#include "sound.h"
#include "state.h"
#include "timing.h"

static const uint32_t TICK_US = 500;
static const uint32_t ANGLE_LOST_US = 10000;
static const uint32_t IDLE_OFF_MS = 5UL * 60UL * 1000UL;
static const float VELOCITY_FILTER_S = 0.002f;
static const float VOLTS_NONSTOP = 3.5f;  // what the motor may get for minutes
static const float HEAT_S = 60.0f;
static const float SOUND_REACH = 0.57f;
static const double WAKE = 3.0f * DEG;    // turned this far, a sleeping knob wakes up
static const float SPEED_MAX = 80.0f;     // rad/s for half a second: no hand and no feel is that fast

State state;
K_MUTEX_DEFINE(stateLock);
K_TIMER_DEFINE(tickTimer, nullptr, nullptr);
K_MSGQ_DEFINE(news, sizeof(const char *), 4, 4);
K_SEM_DEFINE(profileTaken, 0, 1);
K_THREAD_STACK_DEFINE(controlStack, 2048);
K_THREAD_STACK_DEFINE(supervisorStack, 768);
static struct k_thread controlThread, supervisorThread;

static dd::Engine engine;
static double raw = 0.0;               // everything the shaft has turned, rad
static float torque = 0.0f;            // of the engine, -1..1
static uint16_t loopHz = 0;
static uint32_t lastGood = 0;          // cycles, last good angle
static float heat = 0.0f;
// While there is sound, a steady pull along the magnet, which does not turn the shaft. It keeps the currents away
// from zero, where the driver's dead time bends and swallows quiet sound: measured, a tone at 5 % came out 12
// to 17 dB too soft and with harmonics at about -12 dB; with 2 V it is right and they are at about -30 dB.
static const float SOUND_BIAS = 2.0f;    // volts
static const float BIAS_S = 0.03f;       // comes and goes slowly, against clicks
static float bias = 0.0f;
static bool fast = false;              // the page wants more than the engine can do: fastVolts()
static double asleepAt = 0.0;
static bool asleep = false;            // nobody was there for a while; turning wakes it
static const char *fault = nullptr;    // stays off until somebody uses the page or the button
static const dd::Profile *volatile nextProfile = nullptr;
static volatile bool profileOk = false;
static volatile bool wantCalibration = false;
static volatile bool calibrating = false;
static const char *volatile stopReason = nullptr;

static void tell(const char *text) { k_msgq_put(&news, &text, K_NO_WAIT); }

// ---- what calibration.cpp needs of state.h ----

static void outputsOff() {
  enableOutputs(false);
  runPwm(false);
  clearSound();
  state.on = false;
  torque = bias = 0.0f;
}

void turnOff(const char *why) {
  Locked l;
  outputsOff();
  if (why) tell(why);
}

const char *jobStop() {
  feedWatchdog();
  return stopReason;
}

void allowOutputs() {
  Locked l;
  if (!stopReason) enableOutputs(true);
}

// ---- the knob ----

static void fail(const char *why) {  // with the lock held
  outputsOff();
  fault = why;
  tell(why);
}

// The motor drives itself round when the calibration is wrong. Fingers have to let go and grip again.
static bool runsAway(float delta, float velocity, float dt) {
  static float travel = 0.0f, pause = 0.0f, over = 0.0f;
  const dd::ProfileHeader &h = engine.profile().h;
  over = fabsf(velocity) > (fast ? 1.4f * FAST_SPEED_MAX : SPEED_MAX) ? over + dt : 0.0f;
  pause = fabsf(velocity) < 1.0f ? pause + dt : 0.0f;
  const bool meantTo = h.drive_speed != 0.0f || h.fly_engage > 0.0f || h.inertia > 0.0f || h.assist > 0.0f ||
                       fabsf(torque) < 0.02f;
  travel = pause > 0.03f || meantTo ? 0.0f : travel + delta;
  if (over < 0.5f && fabsf(travel) < 4 * 2 * PI_F) return false;
  travel = over = 0.0f;
  return true;
}

static void tick(uint32_t t0) {
  float deg;
  const bool ok = readAngle(deg);
  Locked l;
  const bool on = state.on;
  if (!ok) {
    if (usSince(lastGood) > ANGLE_LOST_US && on) fail("angle sensor lost");
    return;
  }
  float dt = (t0 - lastGood) / (float)CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC;
  lastGood = t0;
  const float mech = deg * DEG;
  const float delta = wrapPi(mech - state.mech);
  state.mech = mech;
  if (dt <= 0.0f || dt > 0.02f) {  // the first time, or after a calibration
    state.velocity = 0.0f;
    return;
  }
  raw += (double)delta;
  state.velocity += (delta / dt - state.velocity) * dt / (VELOCITY_FILTER_S + dt);
  const float velocity = state.velocity;
  expectedRate = velocity / DEG;

  const float wanted = engine.update((float)raw, velocity, dt);
  if (asleep && fabs(raw - asleepAt) > WAKE) {
    asleep = false;
    state.lastCommand = millis();
  }
  if (!on) {
    // Without the supply it waits for it. After a fault it waits for a person.
    if (asleep || fault || !state.calibrated || problem()) return;
    state.softStart = 0.0f;
    writeDuty({0.5f, 0.5f, 0.5f});
    runPwm(true);
    enableOutputs(true);
    state.on = true;
    tell("Motor on");
  }
  // A hand on the knob keeps it awake, a turntable does not.
  static double restedAt = 0.0;
  if (engine.profile().h.drive_speed == 0.0f && fabs(raw - restedAt) > WAKE) {
    restedAt = raw;
    state.lastCommand = millis();
  }

  torque = wanted;
  state.softStart = fminf(state.softStart + 2.0f * dt, 1.0f);
  const float ease = heat > VOLTS_NONSTOP * VOLTS_NONSTOP ? VOLTS_NONSTOP / sqrtf(heat) : 1.0f;
  const float target = engine.profile().h.drive_speed;
  fast = fabsf(target) > FAST_SPEED;
  const float volts = (fast ? fastVolts(target, velocity, vbus) : clampf(wanted * VOLTS_FULL, -V_LIMIT, V_LIMIT)) *
                      state.softStart * ease;
  if (fast) torque = clampf((volts - MOTOR_KE * velocity) / VOLTS_FULL, -1.0f, 1.0f);
  const float room = fminf(SOUND_VOLTS * state.softStart * ease, fmaxf(V_LIMIT, SOUND_VOLTS) - fabsf(volts));
  const float sound = clampf(nextSound(), 0.0f, fminf(room, SOUND_REACH * vbus - fabsf(volts)));
  const float soundNow = sound * soundLevel();
  bias += ((sound > 0.0f ? SOUND_BIAS * state.softStart : 0.0f) - bias) * dt / (BIAS_S + dt);
  if (sound <= 0.0f && bias < 0.01f) bias = 0.0f;
  // What heats the coils is what is left after the voltage the turning motor makes itself.
  const float push = volts - MOTOR_KE * velocity;
  heat += (push * push + soundNow * soundNow + bias * bias - heat) * dt / HEAT_S;
  if (runsAway(delta, velocity, dt)) {
    fail("the motor keeps driving itself round, calibrate again");
    return;
  }
  const float ahead = fast ? mech + velocity * FAST_LATE_S : mech;
  const Phases one = fullRangeDuties(1.0f, wrapPi(pushAngle(state.calibration, ahead, 1.0f)), vbus);
  const auto duties = [&one](float v) {
    return Phases{0.5f + v * (one.u - 0.5f), 0.5f + v * (one.v - 0.5f), 0.5f + v * (one.w - 0.5f)};
  };
  if (bias > 0.0f) {
    const Phases still = fullRangeDuties(1.0f, electricalAngle(state.calibration, mech), vbus);
    const auto with = [&](float v) {
      const Phases d = duties(v);
      return Phases{d.u + bias * (still.u - 0.5f), d.v + bias * (still.v - 0.5f), d.w + bias * (still.w - 0.5f)};
    };
    // Until the bias is gone, so that the dead time is let go of slowly too.
    const float made = MOTOR_KE * velocity;
    const Phases emf = {made * (one.u - 0.5f), made * (one.v - 0.5f), made * (one.w - 0.5f)};
    writeSound(with(volts), with(volts + sound), emf, bias / SOUND_BIAS);
  }
  else writeDuty(duties(volts));
}

static void controlLoop(void *, void *, void *) {
  k_timer_start(&tickTimer, K_USEC(TICK_US), K_USEC(TICK_US));
  uint32_t ticks = 0, since = millis();
  for (;;) {
    k_timer_status_sync(&tickTimer);
    feedWatchdog();
    if (wantCalibration) {
      stopReason = nullptr;
      calibrating = true;
      calibrate();
      {
        Locked l;
        calibrating = false;
        fault = nullptr;
      }
      wantCalibration = false;
      continue;
    }
    if (nextProfile) {
      {
        Locked l;
        profileOk = engine.setProfile(*nextProfile, (float)raw);
      }
      nextProfile = nullptr;
      k_sem_give(&profileTaken);
      lastGood = lastGood ? lastGood : cycles();
    }
    tick(cycles());
    ticks++;
    const uint32_t took = millis() - since;
    if (took >= 1000) {
      loopHz = ticks * 1000 / took;
      ticks = 0;
      since += took;
    }
  }
}

static void supervise(void *, void *, void *) {
  for (;;) {
    readSupply();
    supervisorAlive();
    {
      Locked l;
      const char *why = problem();
      if (calibrating) {
        if (why) {
          enableOutputs(false);
          stopReason = why;
        }
      } else if (state.on) {
        if (why && vbus < 8.0f) {
          outputsOff();
          tell(why);
        } else if (why) {
          fail(why);
        } else if (millis() - state.lastCommand > IDLE_OFF_MS) {
          outputsOff();
          asleep = true;
          asleepAt = raw;
          tell("Asleep after 5 minutes. Turn the knob to wake it");
        }
      }
    }
    k_sleep(K_MSEC(5));
  }
}

extern "C" void k_sys_fatal_error_handler(unsigned int, const struct arch_esf *) {
  enableOutputs(false);
  sys_reboot(SYS_REBOOT_COLD);
}

// ---- the page ----

struct Board : LinkBoard {
  void send(uint8_t type, const void *payload, size_t size) override {
    sendFrame(type, payload, size, type != dd::MSG_STATE && type != MSG_SOUND_STATE);
  }
  void lock() override { k_mutex_lock(&stateLock, K_FOREVER); }
  void unlock() override { k_mutex_unlock(&stateLock); }
  bool setProfile(const dd::Profile &p) override {
    if (wantCalibration) return false;
    nextProfile = &p;  // the control thread is more urgent: it is done before this buffer is used again
    k_sem_take(&profileTaken, K_FOREVER);
    return profileOk;
  }
  void calibrate() override { wantCalibration = true; }
  void touched() override {
    Locked l;
    state.lastCommand = millis();
    asleep = false;
    if (!wantCalibration) fault = nullptr;
  }
  void sound(const uint8_t *samples, int count) override {
    Locked l;
    if (count == 0) clearSound();
    else if (state.on) addWave(samples, count);
    soundTime = millis();
  }
  uint32_t now() override { return millis(); }
  float velocity() override { return state.velocity; }
  float torque() override { return ::torque; }
  bool calibrated() override { return state.calibrated; }
  uint16_t loopHz() override { return ::loopHz; }
  bool pressed() override {  // 20 ms to stop bouncing
    static bool steady = false;
    static uint32_t since = 0;
    const bool now = buttonPressed();
    if (now == steady) since = millis();
    else if (millis() - since > 20) steady = now;
    return steady;
  }
  uint32_t soundTime = 0;
};
static Board board;
static Link link(engine, board);

int main() {
  driverInit();
  serialInit();
  boardInit();
  setMotor(engine);
  state.calibrated = loadCalibration(state.calibration);
  k_thread_create(&controlThread, controlStack, K_THREAD_STACK_SIZEOF(controlStack), controlLoop, nullptr, nullptr,
                  nullptr, K_PRIO_PREEMPT(1), K_FP_REGS, K_NO_WAIT);
  k_thread_create(&supervisorThread, supervisorStack, K_THREAD_STACK_SIZEOF(supervisorStack), supervise, nullptr,
                  nullptr, nullptr, K_PRIO_PREEMPT(3), K_FP_REGS, K_NO_WAIT);
  k_thread_priority_set(k_current_get(), K_PRIO_PREEMPT(5));
  say(state.calibrated ? "foc-knob started" : "foc-knob started. Not calibrated yet: Device, Calibrate motor");

  uint32_t soundSent = 0;
  for (;;) {
    char c;
    if (readByte(c, K_MSEC(1))) {
      do link.feed((uint8_t)c);
      while (readByte(c, K_NO_WAIT));
    }
    lostSome();  // a frame with a hole fails its checksum
    link.poll();
    const char *text;
    while (k_msgq_get(&news, &text, K_NO_WAIT) == 0) say("%s", text);
    if ((millis() - board.soundTime < 200 || waveWaiting() > 0) && millis() - soundSent >= 20) {
      soundSent = millis();
      const uint16_t s[3] = {(uint16_t)waveWaiting(), (uint16_t)waveShortages(), WAVE_ROOM};
      board.send(MSG_SOUND_STATE, s, sizeof s);
    }
  }
}
