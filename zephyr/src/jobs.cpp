#include "jobs.h"

#include <math.h>

#include "board.h"
#include "calibration.h"
#include "control.h"
#include "driver.h"
#include "sensor.h"
#include "serial.h"
#include "timing.h"

static const float CAL_VOLTS = 0.6f * fminf(V_LIMIT, 3.0f);
static const float CAL_ELEC_HZ = 2.0f;
static const uint32_t ANGLE_LOST_US = 10000;

K_TIMER_DEFINE(stepTimer, nullptr, nullptr);  // 1 ms steps of the calibration

// Why a run that drives the motor has to stop, or nullptr.
static const char *runStop() {
  if (const char *why = jobStop()) return why;
  return problem();
}

static void setMech(float mech, float velocity = 0.0f) {  // for the web page
  Locked l;
  state.mech = mech;
  state.velocity = velocity;
}

// Reads flat out for 5 s with the PWM running but the output off, and reports how often the
// sensor drops out. Keep the shaft still.
void testSensor() {
  uint32_t reads = 0, lost = 0, run = 0, longestRun = 0, slowest = 0, jumps = 0;
  float last = -1.0f;
  if (state.mode != Mode::Off) turnOff("sensor test");
  expectedRate = 0.0f;
  sensorCounts = SensorCounts();
  runPwm(true);
  const uint32_t begin = millis();
  while (millis() - begin < 5000 && !jobStop()) {
    const uint32_t t0 = cycles();
    float deg;
    const bool ok = readAngle(deg);
    slowest = MAX(slowest, usSince(t0));
    run = ok ? 0 : run + 1;
    if (!ok) lost++;
    longestRun = MAX(longestRun, run);
    if (ok) {
      if (last >= 0.0f && angleGap(deg, last) > 2.0f) jumps++;
      last = deg;
      setMech(deg * DEG);
    }
    reads++;
  }
  runPwm(false);
  const SensorCounts &c = sensorCounts;
  say("sensor test: reads=%u  dropped=%u  lost after retries=%u  longest loss=%u reads  "
      "rejected=%u  jumps=%u  bus resets=%u (SDA low %u, SCL low %u)  slowest=%uus",
      reads, c.dropped, lost, longestRun, c.rejected, jumps, c.busResets, c.stuckSda, c.stuckScl, slowest);
}

// ---- calibration ----

// Turns the field by `turns` electrical turns. Adds up the shaft movement in `travel`.
static const char *dragField(float &field, float turns, float &lastMech, float &travel, CalibrationFit &fit) {
  const int ticks = (int)(fabsf(turns) / CAL_ELEC_HZ * 1000.0f);
  const float start = field;
  int missed = 0;
  for (int i = 1; i <= ticks; i++) {
    field = start + 2.0f * PI_F * turns * i / ticks;
    writeDuty(phaseDuties(CAL_VOLTS, wrapPi(field), vbus));
    float deg;
    if (readAngle(deg)) {
      missed = 0;
      const float mech = deg * DEG;
      travel += wrapPi(mech - lastMech);
      lastMech = mech;
      fit.add(field, mech);
      setMech(mech);
    } else if (++missed > 10) {
      return "angle sensor lost";
    }
    if (const char *why = runStop()) return why;
    k_timer_status_sync(&stepTimer);
  }
  return nullptr;
}

void calibrate() {
  if (state.mode != Mode::Off) turnOff(nullptr);
  expectedRate = 0.0f;
  float deg = 0.0f;
  const char *why = problem();
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  if (why) {
    turnOff(why);
    return;
  }
  say("Calibrating for 9 s: the motor turns by itself. Do not touch it.");

  float field = 0.0f, there = 0.0f, back = 0.0f;
  CalibrationFit fit;
  writeDuty(phaseDuties(0.0f, 0.0f, vbus));
  runPwm(true);
  allowOutputs();
  k_timer_start(&stepTimer, K_MSEC(1), K_MSEC(1));
  for (int i = 1; i <= 1000 && !why; i++) {  // pull the rotor in gently, then let it settle
    writeDuty(phaseDuties(CAL_VOLTS * fminf(i / 600.0f, 1.0f), 0.0f, vbus));
    k_timer_status_sync(&stepTimer);
    why = runStop();
  }
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  float lastMech = deg * DEG;
  if (!why) why = dragField(field, POLE_PAIRS, lastMech, there, fit);
  if (!why) why = dragField(field, -POLE_PAIRS, lastMech, back, fit);
  k_timer_stop(&stepTimer);
  turnOff(why);
  if (why) return;

  Calibration found;
  const float quality = fit.solve(there, found);
  say("shaft moved %s and %s deg (should be 360 each way), fit %s", num(there / DEG, 1).text,
      num(back / DEG, 1).text, num(quality, 3).text);
  if (fabsf(fabsf(there) - 2 * PI_F) > 15 * DEG || fabsf(fabsf(back) - 2 * PI_F) > 15 * DEG || there * back > 0.0f ||
      quality < 0.9f) {
    say("Calibration FAILED, nothing saved. Is the shaft free and the magnet fixed?");
    return;
  }
  {
    Locked l;
    state.calibration = found;
    state.calibrated = true;
  }
  flushSerial();
  if (!saveCalibration(found)) {
    say("Calibrated, but it could not be saved");
    return;
  }
  say("Calibrated and saved: direction %d, offset %s deg", found.dir, num(found.offset / DEG, 1).text);
}

// ---- full speed test ----

static const float RUN_DELAY_S = 250e-6f;  // from reading the angle to the middle of its use
// rad/s, 1385 rpm. Faster than this the motor alone would push the supply above 14 V when let go.
static const float RUN_SPEED_MAX = 145.0f;

struct Run {
  float volts = 0.0f;  // signed, sets the direction
  float lead = 0.0f;   // extra field angle, rad
  float speed = 0.0f;  // rad/s
  float mech = 0.0f;   // rad
  uint32_t lastCycles = 0, stalledMs = 0;
  uint32_t ticks = 0, lost = 0, slowest = 0;
  float travel = 0.0f;
};

// One pass of the fast loop. Returns why it has to stop, or nullptr.
static const char *runTick(Run &r, bool drive) {
  const uint32_t t0 = cycles();
  float deg;
  if (!readAngle(deg)) {
    r.lost++;
    return usSince(r.lastCycles) > ANGLE_LOST_US ? "angle sensor lost" : runStop();
  }
  const uint32_t now = cycles();
  const float dt = (now - r.lastCycles) / (float)CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC;
  r.lastCycles = now;
  const float mech = deg * DEG;
  const float delta = wrapPi(mech - r.mech);
  r.mech = mech;
  r.travel += delta;
  r.speed += (delta / dt - r.speed) * dt / (0.005f + dt);
  expectedRate = r.speed / DEG;
  if (drive) {
    const float dir = r.volts >= 0.0f ? 1.0f : -1.0f;
    const float at = mech + r.speed * RUN_DELAY_S;
    const Calibration &c = state.calibration;
    const float angle = wrapPi(pushAngle(c, at, r.volts) + c.dir * dir * r.lead);
    writeDuty(fullRangeDuties(fabsf(r.volts), angle, vbus));
    if (fabsf(r.volts) < 1.5f || r.speed * dir > 5.0f) r.stalledMs = millis();
    if (millis() - r.stalledMs > 1000) return "the shaft does not turn";
  }
  if (fabsf(r.speed) > RUN_SPEED_MAX) return "too fast";
  r.ticks++;
  setMech(mech, r.speed);
  r.slowest = MAX(r.slowest, usSince(t0));
  return runStop();
}

// Ramps to `volts`, waits for the speed to settle and prints the average over 0.6 s.
static const char *runStep(Run &r, float volts, float lead) {
  const float from = r.volts;
  r.lead = lead;
  const uint32_t begin = millis(), ramp = (uint32_t)(fabsf(volts - from) * 300.0f) + 1;
  while (millis() - begin < ramp + 500) {
    r.volts = from + (volts - from) * fminf((millis() - begin) / (float)ramp, 1.0f);
    if (const char *why = runTick(r, true)) return why;
  }
  r.ticks = r.lost = r.slowest = 0;
  r.travel = 0.0f;
  sensorCounts = SensorCounts();
  float low = 1e9f, high = -1e9f;
  const uint32_t t0 = cycles();
  while (usSince(t0) < 600000) {
    if (const char *why = runTick(r, true)) return why;
    low = fminf(low, r.speed);
    high = fmaxf(high, r.speed);
  }
  const float toRpm = 60.0f / (2.0f * PI_F);
  say("V=%s lead=%d rpm=%d (%d..%d) loops=%u slowest=%uus dropped=%u rejected=%u lost=%u vbus=%s temp=%d",
      num(volts, 2).text, (int)lroundf(lead / DEG), (int)lroundf(r.travel / (usSince(t0) * 1e-6f) * toRpm),
      (int)(low * toRpm), (int)(high * toRpm), r.ticks, r.slowest, sensorCounts.dropped, sensorCounts.rejected, r.lost,
      num(vbus, 1).text, (int)temperature);
  return nullptr;
}

// Lets go of the motor and prints the speed while it runs down.
static const char *runCoast(Run &r) {
  enableOutputs(false);
  const uint32_t begin = millis();
  uint32_t shown = begin - 25;
  while (millis() - begin < 6000) {
    if (const char *why = runTick(r, false)) return why;
    if (millis() - shown >= 25) {
      shown = millis();
      say("coast %u %s", shown - begin, num(r.speed, 1).text);
    }
    if (fabsf(r.speed) < 0.5f) break;
  }
  r.volts = 0.0f;
  r.stalledMs = millis();
  writeDuty({0.5f, 0.5f, 0.5f});
  return nullptr;
}

void runTest(bool show) {
  if (state.mode != Mode::Off) turnOff(nullptr);
  expectedRate = 0.0f;
  float deg = 0.0f;
  const char *why = problem();
  if (!why && !state.calibrated) why = "not calibrated";
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  if (why) {
    turnOff(why);
    return;
  }
  say(show ? "Full speed both ways, about 30 s. Any key or the blue button stops it."
           : "Full speed test, about 25 s. Any key or the blue button stops it.");

  Run r;
  r.mech = deg * DEG;
  r.lastCycles = cycles();
  r.stalledMs = millis();
  writeDuty({0.5f, 0.5f, 0.5f});
  runPwm(true);
  static const struct {
    float volts, lead;
  } STEPS[] = {{3, 0}, {5.8f, 0}, {7, 0}, {7, 15}, {7, 30}, {7, 45}, {7, 60}, {9, 30}, {12, 30}, {12, 45}, {5, 0}};
  allowOutputs();
  if (show) {
    static const float BOTH_WAYS[] = {12.0f, -12.0f};
    for (float volts : BOTH_WAYS) {
      allowOutputs();
      for (int i = 0; i < 7 && !why; i++) why = runStep(r, volts, 30 * DEG);
      if (!why) why = runCoast(r);
    }
  } else {
    for (const auto &step : STEPS) {
      if (!why) why = runStep(r, step.volts, step.lead * DEG);
    }
    if (!why) why = runCoast(r);
  }
  turnOff(why ? why : "test done");
}
