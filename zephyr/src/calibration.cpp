#include "calibration.h"

#include <math.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>

#include "board.h"
#include "driver.h"
#include "sensor.h"
#include "serial.h"
#include "state.h"

// ---- the flash ----

static const struct device *const flash = DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
static const off_t PLACE = PARTITION_OFFSET(calibration);

struct StoredCalibration {
  uint32_t magic;
  int32_t dir;
  float offset;
  uint32_t check;
};
static const uint32_t CAL_MAGIC = 0x464F4332;  // "FOC2"

static uint32_t checksum(const StoredCalibration &c) {
  uint32_t bits;
  memcpy(&bits, &c.offset, 4);
  return (c.magic * 31u + (uint32_t)c.dir) * 31u + bits;
}

bool loadCalibration(Calibration &out) {
  StoredCalibration c;
  if (flash_read(flash, PLACE, &c, sizeof c) != 0) return false;
  if (c.magic != CAL_MAGIC || c.check != checksum(c) || (c.dir != 1 && c.dir != -1)) {
    return false;
  }
  out.dir = c.dir;
  out.offset = c.offset;
  return true;
}

// Stops the processor for up to 40 ms, so only with the output off.
static bool saveCalibration(const Calibration &calibration) {
  StoredCalibration c = {CAL_MAGIC, calibration.dir, calibration.offset, 0};
  c.check = checksum(c);
  return flash_erase(flash, PLACE, PARTITION_SIZE(calibration)) == 0 && flash_write(flash, PLACE, &c, sizeof c) == 0;
}

// ---- the procedure ----

static const float CAL_VOLTS = 0.6f * fminf(V_LIMIT, 3.0f);
static const float CAL_ELEC_HZ = 2.0f;

K_TIMER_DEFINE(stepTimer, nullptr, nullptr);  // 1 ms steps

// Why it has to stop, or nullptr.
static const char *runStop() {
  if (const char *why = jobStop()) return why;
  return problem();
}

static void setMech(float mech) {  // for the page
  Locked l;
  state.mech = mech;
  state.velocity = 0.0f;
}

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
  if (state.on) turnOff(nullptr);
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
