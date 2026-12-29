// Haptic knob: NUCLEO-F302R8 + X-NUCLEO-IHM07M1 (L6230) + MT6701 angle sensor.
//
// Knob mode reads the shaft angle 2000 times a second and pushes the motor to make clicks,
// walls and springs (knob.h). It needs one calibration, which is kept in flash.
// Hold mode needs no sensor: a fixed field pulls the rotor to the nearest of 7 pole pairs.
#include <Arduino.h>
#include <EEPROM.h>
#include <Wire.h>

#include "foc_math.h"
#include "knob.h"

static const uint32_t PIN_PWM[3] = {PA8, PA9, PA10};
static const uint32_t PIN_EN[3] = {PC10, PC11, PC12};
static const uint32_t PIN_DIAG = PA11;  // low = overcurrent / overtemperature
static const uint32_t PIN_VBUS = PA1;
static const uint32_t PIN_TEMP = PC2;
static const uint32_t PIN_POT = PB1;
static const uint32_t PIN_BUTTON = PC13;  // blue button, low = pressed

// MT6701 angle sensor on I2C1 (Arduino D15 / D14)
static const uint32_t PIN_SCL = PB8;
static const uint32_t PIN_SDA = PB9;
static const uint8_t MT6701_ADDR = 0x06;
static const int ANGLE_TRIES = 5;
#ifndef I2C_HZ
#define I2C_HZ 400000
#endif

#ifndef PWM_HZ
#define PWM_HZ 20000
#endif
static const float VBUS_MIN = 8.0f;
static const float VBUS_MAX = 14.0f;
static const float TEMP_MAX = 70.0f;
static const float RAMP_V_PER_S = 1.0f;
static const float SPIN_ELEC_HZ = 2.0f;
static const uint32_t TICK_US = 500;
static const uint32_t ANGLE_LOST_US = 10000;
static const float VELOCITY_FILTER_S = 0.002f;
static const float CAL_VOLTS = 0.6f * fminf(V_LIMIT, 3.0f);
// The motor has no temperature sensor. Pushing against a wall for long is eased off to this many
// volts (about 3 W); clicks are too short to reach it.
static const float VOLTS_NONSTOP = 3.5f;
static const float HEAT_S = 60.0f;
static const uint32_t IDLE_OFF_MS = 5UL * 60UL * 1000UL;

enum class Mode { Off, Hold, Spin, Knob };

static HardwareTimer *pwm;
static Mode mode = Mode::Off;
static float target = V_START_VOLTS;  // requested volts
static float applied = 0.0f;  // ramped volts
static float theta = 0.0f;
static float vbus = 0.0f;
static float temperature = 0.0f;
static bool usePot = false;
static bool showAngle = false;
static uint32_t lastCommand = 0;

static Calibration calibration;
static bool calibrated = false;
static int profile = 0;
static Profile custom = clicks("custom", 20, 0, 0.7f);  // the last feel, set with P
static Knob knob;
static RunawayGuard guard;
static float damping = 0.02f;  // volts per rad/s
static float lastMech = 0.0f;
static float velocity = 0.0f;
static float softStart = 0.0f;
static float heat = 0.0f;  // volts squared, averaged over HEAT_S
static uint32_t lastTickUs = 0;
static uint32_t lastGoodUs = 0;
static uint32_t slowestTickUs = 0;
static uint32_t lateTicks = 0;
static float moved = 0.0f, movedLow = 0.0f, movedHigh = 0.0f;  // rad, since the last '?'
static float voltsNow = 0.0f;

static const Profile &feel() { return profile < PROFILE_COUNT ? PROFILES[profile] : custom; }

static float readPin(uint32_t pin) {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(pin);
  return sum / 8.0f * 3.3f / 4095.0f;
}

static void readSensors() {
  vbus = vbusFromPin(readPin(PIN_VBUS));
  temperature = tempFromPin(readPin(PIN_TEMP));
}

// One quick conversion per call, so the control loop is never held up for long.
static void readSensorsSlowly() {
  static int turn = 0;
  const float v = analogRead(turn == 0 ? PIN_VBUS : turn == 1 ? PIN_TEMP : PIN_POT) * 3.3f / 4095.0f;
  if (turn == 0) vbus += 0.3f * (vbusFromPin(v) - vbus);
  if (turn == 1) temperature += 0.3f * (tempFromPin(v) - temperature);
  if (turn == 2 && usePot) target += 0.3f * (V_LIMIT * v / 3.3f - target);
  turn = (turn + 1) % 3;
}

static void enableOutputs(bool on) {
  for (uint32_t pin : PIN_EN) digitalWrite(pin, on ? HIGH : LOW);
}

static void writeDuty(const Phases &d) {
  const float duty[3] = {d.u, d.v, d.w};
  for (int i = 0; i < 3; i++) {
    pwm->setCaptureCompare(i + 1, (uint32_t)(duty[i] * 65535.0f), RESOLUTION_16B_COMPARE_FORMAT);
  }
}

// Reads both angle registers in one burst (0x03 has to come before 0x04).
static uint32_t droppedReads = 0;

static bool readAngleOnce(float &deg) {
  Wire.beginTransmission(MT6701_ADDR);
  Wire.write(0x03);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(MT6701_ADDR, (uint8_t)2) != 2) {
    droppedReads++;
    return false;
  }
  const uint8_t hi = Wire.read();
  const uint8_t lo = Wire.read();
  deg = angleFromRegisters(hi, lo);
  return true;
}

static void startBus() {
  Wire.setSCL(PIN_SCL);
  Wire.setSDA(PIN_SDA);
  Wire.begin();
  Wire.setClock(I2C_HZ);
}

static uint32_t stuckSda = 0, stuckScl = 0, busResets = 0;

// A read cut off halfway can leave the sensor holding SDA low. Clock it free and restart.
static void recoverBus() {
  Wire.end();
  pinMode(PIN_SDA, INPUT_PULLUP);
  pinMode(PIN_SCL, INPUT_PULLUP);
  delayMicroseconds(5);
  if (!digitalRead(PIN_SDA)) stuckSda++;
  if (!digitalRead(PIN_SCL)) stuckScl++;
  digitalWrite(PIN_SCL, HIGH);
  pinMode(PIN_SCL, OUTPUT_OPEN_DRAIN);
  for (int i = 0; i < 9; i++) {
    digitalWrite(PIN_SCL, LOW);
    delayMicroseconds(3);
    digitalWrite(PIN_SCL, HIGH);
    delayMicroseconds(3);
  }
  startBus();
  busResets++;
}

// On this module the I2C stops answering while the OUT pin is near 0 V, which is when the sensor
// itself reports about 0 to 20 deg. So its zero is kept away from the shaft: before the reported
// angle gets there, the zero moves half a turn, and zeroShift is added back here.
// The register is lost at power off; nothing is written to the sensor's EEPROM.
static const uint8_t REG_ZERO_MSB = 0x32;
static float zeroShift = 0.0f;  // degrees
static uint32_t zeroMoves = 0;

static bool writeZero(float shift) {
  Wire.beginTransmission(MT6701_ADDR);
  Wire.write(REG_ZERO_MSB);
  Wire.write((uint8_t)(shift > 90.0f ? 0x08 : 0x00));
  return Wire.endTransmission() == 0;
}

// Finds out where the zero is. If the shaft already stands in the dead spot, moving the zero
// either way gets it out; only a few percent of the messages get through there.
static bool findZero() {
  const uint32_t begin = millis();
  for (int i = 0; millis() - begin < 500; i++) {
    Wire.beginTransmission(MT6701_ADDR);
    Wire.write(REG_ZERO_MSB);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(MT6701_ADDR, (uint8_t)1) == 1) {
      const uint8_t nibble = Wire.read() & 0x0F;
      if (nibble == 0x00 || nibble == 0x08) {
        zeroShift = nibble ? 180.0f : 0.0f;
        return true;
      }
    }
    if (i >= 10) writeZero((i / 20) % 2 ? 180.0f : 0.0f);
  }
  return false;
}

static uint32_t rejectedReads = 0;
static float expectedRate = 0.0f;  // deg/s, so that a fast turning shaft is not taken for a bad read

static float wrap360(float deg) { return deg >= 360.0f ? deg - 360.0f : deg < 0.0f ? deg + 360.0f : deg; }

static float angleGap(float a, float b) {
  const float d = fabsf(a - b);
  return d > 180.0f ? 360.0f - d : d;
}

// PWM edges leak into the sensor wires: some reads are refused and some come back with wrong bits.
// Refused reads are repeated. An angle far from the last one counts only if a second read agrees.
static bool readAngle(float &deg) {
  static float last = -1.0f;
  static uint32_t lastTime = 0;
  static uint32_t lastMicros = 0;
  if (last < 0.0f || millis() - lastTime > 50) {
    last = -1.0f;
    if (!findZero()) return false;
  }
  float candidate = -1.0f;
  for (int i = 0; i < ANGLE_TRIES; i++) {
    const uint32_t t0 = micros();
    float now;
    if (!readAngleOnce(now)) {
      if (micros() - t0 > 1000) recoverBus();  // timed out, not just refused
      continue;
    }
    const float reported = now;
    float shift = zeroShift;
    now = wrap360(reported + shift);
    if (last >= 0.0f && angleGap(now, last) > 90.0f) {  // the zero has just moved, or not yet
      shift = 180.0f - shift;
      now = wrap360(reported + shift);
    }
    const bool nearLast = last >= 0.0f && angleGap(now, wrap360(last - expectedRate * (micros() - lastMicros) * 1e-6f)) < 0.25f;
    const bool confirmed = candidate >= 0.0f && angleGap(now, candidate) < 1.0f;
    if (nearLast || confirmed) {
      last = now;
      deg = wrap360(360.0f - now);  // the sensor counts up anticlockwise, the knob clockwise
      lastTime = millis();
      lastMicros = micros();
      zeroShift = shift;
      if (reported < 70.0f || reported > 330.0f) {
        for (int j = 0; j < 3 && !writeZero(180.0f - shift); j++) {}
        zeroMoves++;
      }
      return true;
    }
    if (candidate >= 0.0f) rejectedReads++;
    candidate = now;
  }
  return false;
}

// Reads flat out for 5 s with the PWM running but the output off, and reports how often the
// sensor drops out. Keep the shaft still.
static void testSensor() {
  uint32_t reads = 0, lost = 0, run = 0, longestRun = 0, slowest = 0, jumps = 0;
  float last = -1.0f;
  stuckSda = stuckScl = busResets = 0;
  droppedReads = rejectedReads = 0;
  pwm->resume();
  const uint32_t begin = millis();
  while (millis() - begin < 5000) {
    const uint32_t t0 = micros();
    float deg;
    const bool ok = readAngle(deg);
    const uint32_t took = micros() - t0;
    if (took > slowest) slowest = took;
    run = ok ? 0 : run + 1;
    if (!ok) lost++;
    if (run > longestRun) longestRun = run;
    if (ok) {
      if (last >= 0.0f && angleGap(deg, last) > 2.0f) jumps++;
      last = deg;
    }
    reads++;
  }
  pwm->pause();
  char line[220];
  snprintf(line, sizeof line,
           "sensor test: reads=%lu  dropped=%lu  lost after retries=%lu  longest loss=%lu reads  "
           "rejected=%lu  jumps=%lu  bus resets=%lu (SDA low %lu, SCL low %lu)  slowest=%luus",
           reads, droppedReads, lost, longestRun, rejectedReads, jumps, busResets, stuckSda, stuckScl, slowest);
  Serial.println(line);
}

// One line for the web page every 40 ms: '@' and whole numbers, see web/server.py for the order.
enum class Busy { No, Calibrating, Running };
static Busy busy = Busy::No;
static bool streaming = false;

static void stream(float rpm) {
  static uint32_t last = 0;
  if (!streaming || millis() - last < 40 || Serial.availableForWrite() < 120) return;
  last = millis();
  char line[100];
  snprintf(line, sizeof line, "@%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", (int)mode, (int)busy, profile,
           (int)lroundf(target * 100), (int)lroundf(damping * 1000), knob.index, (int)lroundf(knob.x / DEG * 10),
           (int)lroundf(lastMech / DEG * 10), (int)lroundf(rpm), (int)lroundf(voltsNow * 100),
           (int)lroundf(vbus * 10), (int)lroundf(temperature), digitalRead(PIN_DIAG) ? 1 : 0, calibrated ? 1 : 0);
  Serial.println(line);
}

static void printStatus() {
  static const char *const NAMES[] = {"OFF", "HOLD", "SPIN", "KNOB"};
  Serial.print(NAMES[(int)mode]);
  Serial.print("  strength=");
  Serial.print(target, 2);
  Serial.print("V  VBUS=");
  Serial.print(vbus, 1);
  Serial.print("V  temp~");
  Serial.print(temperature, 0);
  Serial.print("C  DIAG=");
  Serial.println(digitalRead(PIN_DIAG) ? "ok" : "FAULT");
  Serial.print("feel ");
  Serial.print(profile + 1);
  Serial.print(": ");
  Serial.print(feel().name);
  Serial.print("  damping=");
  Serial.print(damping, 3);
  Serial.println(calibrated ? "  calibrated" : "  NOT CALIBRATED (press c)");
}

static void printLoopTiming() {
  Serial.print("slowest loop=");
  Serial.print(slowestTickUs);
  Serial.print("us  late=");
  Serial.print(lateTicks);
  Serial.print("  shaft moved ");
  Serial.print(moved / DEG, 2);
  Serial.print(" deg, range ");
  Serial.print((movedHigh - movedLow) / DEG, 2);
  Serial.print("  push=");
  Serial.print(voltsNow, 2);
  Serial.println("V");
  slowestTickUs = lateTicks = 0;
  moved = movedLow = movedHigh = 0.0f;
}

static void turnOff(const char *why) {
  enableOutputs(false);
  pwm->pause();
  applied = 0.0f;
  voltsNow = 0.0f;
  expectedRate = 0.0f;
  mode = Mode::Off;
  if (why) {
    Serial.print("Output off: ");
    Serial.println(why);
  }
}

// Returns why the output must stay off, or nullptr if everything is fine.
static const char *problem() {
  if (vbus < VBUS_MIN) return "motor supply missing or below 8 V";
  if (vbus > VBUS_MAX) return "motor supply above 14 V";
  if (temperature > TEMP_MAX) return "driver too hot";
  if (!digitalRead(PIN_DIAG)) return "driver fault (DIAG low)";
  return nullptr;
}

static void start(Mode next) {
  if (mode == next) {
    turnOff("stopped");
    return;
  }
  readSensors();
  if (const char *why = problem()) {
    turnOff(why);
    return;
  }
  applied = 0.0f;
  writeDuty(phaseDuties(0.0f, theta, vbus));
  mode = next;
  pwm->resume();
  enableOutputs(true);
  printStatus();
}

// ---- calibration ----

struct StoredCalibration {
  uint32_t magic;
  int32_t dir;
  float offset;
  uint32_t check;
};
static const uint32_t CAL_MAGIC = 0x464F4332;  // "FOC2"
static const uint32_t CAL_MAGIC_OLD = 0x464F4331;  // the same, but counted anticlockwise

static uint32_t checksum(const StoredCalibration &c) {
  uint32_t bits;
  memcpy(&bits, &c.offset, 4);
  return (c.magic * 31u + (uint32_t)c.dir) * 31u + bits;
}

static void loadCalibration() {
  StoredCalibration c;
  EEPROM.get(0, c);
  calibrated = (c.magic == CAL_MAGIC || c.magic == CAL_MAGIC_OLD) && c.check == checksum(c) && (c.dir == 1 || c.dir == -1);
  if (calibrated) calibration = {c.magic == CAL_MAGIC ? (int)c.dir : (int)-c.dir, c.offset};
}

static void saveCalibration() {
  StoredCalibration c = {CAL_MAGIC, calibration.dir, calibration.offset, 0};
  c.check = checksum(c);
  const uint8_t *bytes = (const uint8_t *)&c;
  eeprom_buffer_fill();
  for (size_t i = 0; i < sizeof c; i++) eeprom_buffered_write_byte(i, bytes[i]);
  eeprom_buffer_flush();
}

// Why a calibration run has to stop, or nullptr.
static const char *calibrationStop() {
  readSensorsSlowly();
  if (busy == Busy::Calibrating) stream(0.0f);
  if (const char *why = problem()) return why;
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c != '\r' && c != '\n') return "stopped";
  }
  if (!digitalRead(PIN_BUTTON)) return "stopped";
  return nullptr;
}

// Turns the field by `turns` electrical turns. Adds up the shaft movement in `travel`.
static const char *dragField(float &field, float turns, float &travel, CalibrationFit &fit) {
  const int ticks = (int)(fabsf(turns) / SPIN_ELEC_HZ * 1000.0f);
  const float start = field;
  int missed = 0;
  for (int i = 1; i <= ticks; i++) {
    const uint32_t t0 = micros();
    field = start + 2.0f * PI_F * turns * i / ticks;
    writeDuty(phaseDuties(CAL_VOLTS, wrapPi(field), vbus));
    float deg;
    if (readAngle(deg)) {
      missed = 0;
      const float mech = deg * DEG;
      travel += wrapPi(mech - lastMech);
      lastMech = mech;
      fit.add(field, mech);
    } else if (++missed > 10) {
      return "angle sensor lost";
    }
    if (const char *why = calibrationStop()) return why;
    while (micros() - t0 < 1000) {}
  }
  return nullptr;
}

static void calibrate() {
  if (mode != Mode::Off) turnOff(nullptr);
  readSensors();
  float deg;
  const char *why = problem();
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  if (why) {
    turnOff(why);
    return;
  }
  Serial.println("Calibrating for 9 s: the motor turns by itself. Do not touch it.");
  Serial.flush();
  while (!digitalRead(PIN_BUTTON)) {}

  float field = 0.0f, there = 0.0f, back = 0.0f;
  CalibrationFit fit;
  writeDuty(phaseDuties(0.0f, 0.0f, vbus));
  pwm->resume();
  enableOutputs(true);
  for (int i = 1; i <= 1000 && !why; i++) {  // pull the rotor in gently, then let it settle
    writeDuty(phaseDuties(CAL_VOLTS * fminf(i / 600.0f, 1.0f), 0.0f, vbus));
    delay(1);
    why = calibrationStop();
  }
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  lastMech = deg * DEG;
  if (!why) why = dragField(field, POLE_PAIRS, there, fit);
  if (!why) why = dragField(field, -POLE_PAIRS, back, fit);
  turnOff(why);
  while (!digitalRead(PIN_BUTTON)) {}  // a press that stopped the run must not start the knob
  delay(50);
  if (why) return;

  Calibration found;
  const float quality = fit.solve(there, found);
  Serial.print("shaft moved ");
  Serial.print(there / DEG, 1);
  Serial.print(" and ");
  Serial.print(back / DEG, 1);
  Serial.print(" deg (should be 360 each way), fit ");
  Serial.println(quality, 3);
  if (fabsf(fabsf(there) - 2 * PI_F) > 15 * DEG || fabsf(fabsf(back) - 2 * PI_F) > 15 * DEG ||
      there * back > 0.0f || quality < 0.9f) {
    Serial.println("Calibration FAILED, nothing saved. Is the shaft free and the magnet fixed?");
    return;
  }
  calibration = found;
  calibrated = true;
  saveCalibration();
  Serial.print("Calibrated and saved: direction ");
  Serial.print(found.dir);
  Serial.print(", offset ");
  Serial.print(found.offset / DEG, 1);
  Serial.println(" deg");
}

// ---- full speed test ----

static const float RUN_DELAY_S = 250e-6f;     // from reading the angle to the middle of its use
// rad/s, 1385 rpm. Faster than this the motor alone would push the supply above 14 V when let go.
static const float RUN_SPEED_MAX = 145.0f;

struct Run {
  float volts = 0.0f;      // signed, sets the direction
  float lead = 0.0f;       // extra field angle, rad
  float speed = 0.0f;      // rad/s
  uint32_t lastUs = 0, stalledMs = 0;
  uint32_t ticks = 0, lost = 0, slowest = 0;
  float travel = 0.0f;
};

// One pass of the fast loop. Returns why it has to stop, or nullptr.
static const char *runTick(Run &r, bool drive) {
  const uint32_t t0 = micros();
  float deg;
  if (!readAngle(deg)) {
    r.lost++;
    return micros() - r.lastUs > ANGLE_LOST_US ? "angle sensor lost" : calibrationStop();
  }
  const uint32_t now = micros();
  const float dt = (now - r.lastUs) * 1e-6f;
  r.lastUs = now;
  const float mech = deg * DEG;
  const float delta = wrapPi(mech - lastMech);
  lastMech = mech;
  r.travel += delta;
  r.speed += (delta / dt - r.speed) * dt / (0.005f + dt);
  expectedRate = r.speed / DEG;
  if (drive) {
    const float dir = r.volts >= 0.0f ? 1.0f : -1.0f;
    const float at = mech + r.speed * RUN_DELAY_S;
    const float angle = wrapPi(pushAngle(calibration, at, r.volts) + calibration.dir * dir * r.lead);
    writeDuty(fullRangeDuties(fabsf(r.volts), angle, vbus));
    if (fabsf(r.volts) < 1.5f || r.speed * dir > 5.0f) r.stalledMs = millis();
    if (millis() - r.stalledMs > 1000) return "the shaft does not turn";
  }
  if (fabsf(r.speed) > RUN_SPEED_MAX) return "too fast";
  r.ticks++;
  stream(r.speed * 60.0f / (2.0f * PI_F));
  const uint32_t took = micros() - t0;
  if (took > r.slowest) r.slowest = took;
  return calibrationStop();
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
  droppedReads = rejectedReads = 0;
  float low = 1e9f, high = -1e9f;
  const uint32_t t0 = micros();
  while (micros() - t0 < 600000) {
    if (const char *why = runTick(r, true)) return why;
    low = fminf(low, r.speed);
    high = fmaxf(high, r.speed);
  }
  const float toRpm = 60.0f / (2.0f * PI_F);
  char line[200];
  snprintf(line, sizeof line,
           "V=%d.%02d lead=%d rpm=%d (%d..%d) loops=%lu slowest=%luus dropped=%lu rejected=%lu lost=%lu vbus=%d.%d temp=%d",
           (int)volts, (int)(fabsf(volts) * 100.0f + 0.5f) % 100, (int)lroundf(lead / DEG),
           (int)lroundf(r.travel / ((micros() - t0) * 1e-6f) * toRpm), (int)(low * toRpm), (int)(high * toRpm),
           r.ticks, r.slowest, droppedReads, rejectedReads, r.lost, (int)vbus, (int)(vbus * 10) % 10,
           (int)temperature);
  Serial.println(line);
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
      Serial.print("coast ");
      Serial.print(shown - begin);
      Serial.print(" ");
      Serial.println(r.speed, 1);
    }
    if (fabsf(r.speed) < 0.5f) break;
  }
  r.volts = 0.0f;
  r.stalledMs = millis();
  writeDuty({0.5f, 0.5f, 0.5f});
  return nullptr;
}

static void runTest(bool show) {
  if (mode != Mode::Off) turnOff(nullptr);
  readSensors();
  float deg = 0.0f;
  const char *why = problem();
  if (!why && !calibrated) why = "not calibrated";
  if (!why && !readAngle(deg)) why = "angle sensor lost";
  if (why) {
    turnOff(why);
    return;
  }
  Serial.println(show ? "Full speed both ways, about 30 s. Any key or the blue button stops it."
                      : "Full speed test, about 25 s. Any key or the blue button stops it.");
  Serial.flush();
  while (!digitalRead(PIN_BUTTON)) {}

  Run r;
  lastMech = deg * DEG;
  r.lastUs = micros();
  r.stalledMs = millis();
  writeDuty({0.5f, 0.5f, 0.5f});
  pwm->resume();
  static const struct { float volts, lead; } STEPS[] = {
      {3, 0}, {5.8f, 0}, {7, 0}, {7, 15}, {7, 30}, {7, 45}, {7, 60}, {9, 30}, {12, 30}, {12, 45}, {5, 0}};
  enableOutputs(true);
  if (show) {
    for (float volts : {12.0f, -12.0f}) {
      enableOutputs(true);
      for (int i = 0; i < 7 && !why; i++) why = runStep(r, volts, 30 * DEG);
      if (!why) why = runCoast(r);
    }
  } else {
    for (const auto &step : STEPS) {
      if (!why) why = runStep(r, step.volts, step.lead * DEG);
    }
    if (!why) why = runCoast(r);
  }
  expectedRate = 0.0f;
  turnOff(why ? why : "test done");
  while (!digitalRead(PIN_BUTTON)) {}
  delay(50);
}

// ---- knob mode ----

static void selectProfile(int next) {
  profile = next;
  knobReset(knob, feel());
  softStart = 0.0f;
  guard = RunawayGuard();
  printStatus();
}

// P<step, 0.1 deg>,<count>,<range, deg>,<detent %>,<spring %>,<weight, mV per rad/s>,<pulse %>,<ratchet>
static void readCustom() {
  long v[8];
  for (long &x : v) x = Serial.parseInt();
  custom = Profile{"custom"};
  custom.step = v[0] <= 0 ? 0.0f : clampf(v[0] / 10.0f, 2.0f, 180.0f) * DEG;
  custom.count = (int)clampf(v[1], 0, 256);
  custom.range = clampf(v[2], 0, 720) * DEG;
  custom.detent = clampf(v[3] / 100.0f, 0.0f, 1.0f);
  custom.spring = clampf(v[4] / 100.0f, 0.0f, 1.0f);
  custom.weight = clampf(v[5] / 1000.0f, 0.0f, 0.2f);
  custom.pulse = clampf(v[6] / 100.0f, 0.0f, 1.0f);
  custom.ratchet = v[7] == 1;
  selectProfile(PROFILE_COUNT);
}

static void startKnob() {
  if (!calibrated) {
    Serial.println("Not calibrated yet: press c with the 12 V supply on");
    return;
  }
  float deg;
  if (!readAngle(deg)) {
    turnOff("angle sensor lost");
    return;
  }
  lastMech = deg * DEG;
  velocity = softStart = 0.0f;
  knobReset(knob, feel());
  guard = RunawayGuard();
  start(Mode::Knob);
  slowestTickUs = lateTicks = 0;
  lastTickUs = lastGoodUs = micros();
}

static uint32_t driveTime = 0;

static void knobTick() {
  const uint32_t t0 = micros();
  if (t0 - lastTickUs < TICK_US) return;
  if (t0 - lastTickUs > 2 * TICK_US) lateTicks++;
  lastTickUs = t0;

  float deg;
  if (!readAngle(deg)) {
    if (micros() - lastGoodUs > ANGLE_LOST_US) turnOff("angle sensor lost");
    return;
  }
  const float dt = (t0 - lastGoodUs) * 1e-6f;
  lastGoodUs = t0;
  const float mech = deg * DEG;
  const float delta = wrapPi(mech - lastMech);
  lastMech = mech;
  if (dt > 0.0f) velocity += (delta / dt - velocity) * dt / (VELOCITY_FILTER_S + dt);
  expectedRate = velocity / DEG;
  softStart = fminf(softStart + 2.0f * dt, 1.0f);
  moved += delta;
  movedLow = fminf(movedLow, moved);
  movedHigh = fmaxf(movedHigh, moved);

  const float ease = heat > VOLTS_NONSTOP * VOLTS_NONSTOP ? VOLTS_NONSTOP / sqrtf(heat) : 1.0f;
  const float strength = target * softStart * ease;
  if (millis() - driveTime > 2000) knob.drive = 0.0f;  // the web server has gone
  const float volts = knobStep(knob, feel(), delta, velocity, strength, damping);
  voltsNow = volts;
  heat += (volts * volts - heat) * dt / HEAT_S;
  if (guard.check(feel(), knob, delta, velocity, dt)) {
    turnOff("the motor keeps driving itself round, calibrate again (c)");
    return;
  }
  writeDuty(phaseDuties(fabsf(volts), wrapPi(pushAngle(calibration, mech, volts)), vbus));

  const uint32_t took = micros() - t0;
  if (took > slowestTickUs) slowestTickUs = took;
}

// Prints the position when it changed, and keeps the idle timer from running out in use.
static void reportPosition() {
  static int shownIndex = 0;
  static float shownX = 0.0f;
  const Profile &p = feel();
  const bool clicks = p.step > 0.0f;
  if (clicks ? knob.index == shownIndex : fabsf(knob.x - shownX) < 2 * DEG) return;
  shownIndex = knob.index;
  shownX = knob.x;
  lastCommand = millis();
  if (streaming) return;
  Serial.print("pos ");
  if (clicks) Serial.println(knob.index);
  else Serial.println(knob.x / DEG, 0);
}

static void help() {
  Serial.println("k: knob on/off   1-9, m0-m23: choose the feel   n: next feel   0: off");
  Serial.println("c: calibrate (once, motor turns by itself)   [ / ]: damping");
  Serial.println("without the sensor -> h: 7 clicks on/off   r: slow spin on/off");
  Serial.println("+ / -: strength     p: strength from the trimmer on/off   ?: status");
  Serial.println("f: full speed test, 25 s, prints the data   v: full speed both ways (hands off)");
  Serial.println("web/start.command opens the control page");
  Serial.println("x: nudge the knob, then ? shows how far it moved");
  Serial.println("a: show the MT6701 angle on/off   t: 5 s sensor test (output off)");
}

static void handle(char c) {
  switch (c) {
    case 'k':
      if (mode == Mode::Knob) turnOff("stopped");
      else startKnob();
      break;
    case 'n': selectProfile((profile + 1) % (PROFILE_COUNT + 1)); break;
    case 'c':
      busy = Busy::Calibrating;
      calibrate();
      busy = Busy::No;
      break;
    case '[':
    case ']':
      damping = clampf(damping + (c == ']' ? 0.005f : -0.005f), 0.0f, 0.05f);
      printStatus();
      break;
    case 'x':  // nudge: pretend the shaft was turned a little, to see how it settles
      if (feel().flywheel > 0.0f) knob.wheel += 30.0f;  // as if flicked
      knob.x += feel().step > 0.0f ? 0.4f * feel().step : 30 * DEG;
      break;
    case 'f':
    case 'v':
      busy = Busy::Running;
      runTest(c == 'v');
      busy = Busy::No;
      break;
    case 'J': streaming = true; break;
    case 'j': streaming = false; break;
    case 's':  // s350 = 3.50 V
      usePot = false;
      target = clampf(Serial.parseInt() / 100.0f, 0.0f, V_LIMIT);
      break;
    case 'm':  // m12 = feel 12, counted from 0
      selectProfile((int)clampf(Serial.parseInt(), 0, PROFILE_COUNT));
      break;
    case 'i': {  // i20 = call this place position 20, without moving
      const int index = Serial.parseInt();
      if (feel().count > 0 && index >= 0 && index < feel().count) knob.index = index;
      break;
    }
    case 'w':  // w200 = turntable at 200 deg/s; repeat it at least every 2 s
      knob.drive = clampf(Serial.parseInt(), -400, 400) * DEG;
      driveTime = millis();
      break;
    case 'P': readCustom(); break;
    case 'd':  // d20 = 0.020
      damping = clampf(Serial.parseInt() / 1000.0f, 0.0f, 0.05f);
      break;
    case 'h': start(Mode::Hold); break;
    case 'r': start(Mode::Spin); break;
    case '0': turnOff("stopped"); break;
    case '+':
    case '-':
      usePot = false;
      target = clampf(target + (c == '+' ? 0.1f : -0.1f), 0.0f, V_LIMIT);
      printStatus();
      break;
    case 'p':
      usePot = !usePot;
      Serial.println(usePot ? "strength: trimmer" : "strength: keys");
      break;
    case 'a':
      showAngle = !showAngle;
      break;
    case 't':
      if (mode != Mode::Off) turnOff("sensor test");
      testSensor();
      break;
    case '?':
      printStatus();
      printLoopTiming();
      help();
      break;
    default:
      if (c < '1' || c > '9') return;  // line endings and unknown keys
      selectProfile(c - '1');
  }
  lastCommand = millis();
}

void setup() {
  for (uint32_t pin : PIN_EN) {
    digitalWrite(pin, LOW);
    pinMode(pin, OUTPUT);
  }
  pinMode(PIN_DIAG, INPUT);
  pinMode(PIN_BUTTON, INPUT);
  analogReadResolution(12);
  Serial.begin(115200);
  Serial.setTimeout(50);

  startBus();

  pwm = new HardwareTimer(TIM1);
  for (int i = 0; i < 3; i++) pwm->setMode(i + 1, TIMER_OUTPUT_COMPARE_PWM1, PIN_PWM[i]);
  pwm->setOverflow(PWM_HZ, HERTZ_FORMAT);
  writeDuty({0.5f, 0.5f, 0.5f});
  pwm->resume();
  pwm->pause();  // runs only while the output is on
  // Slow edges on PA8-PA10: six times fewer sensor errors than the default fast setting.
  GPIOA->OSPEEDR &= ~(GPIO_OSPEEDER_OSPEEDR8 | GPIO_OSPEEDER_OSPEEDR9 | GPIO_OSPEEDER_OSPEEDR10);

  readSensors();
  loadCalibration();
  knobReset(knob, feel());
  Serial.println("\nfoc-knob stage 2");
  printStatus();
  help();
}

void loop() {
  static uint32_t lastUs = micros();
  static uint32_t lastCheck = 0;
  static uint32_t lastButton = 0;
  static bool wasPressed = false;

  const uint32_t nowUs = micros();
  const float dt = (nowUs - lastUs) * 1e-6f;
  lastUs = nowUs;
  const uint32_t now = millis();

  while (Serial.available()) handle((char)Serial.read());

  // short press: knob on/off, long press: next feel
  static bool longDone = false;
  const bool pressed = !digitalRead(PIN_BUTTON);
  if (pressed != wasPressed && now - lastButton > 50) {
    if (!pressed && !longDone) handle(mode == Mode::Off ? 'k' : '0');
    lastButton = now;
    wasPressed = pressed;
    longDone = false;
  } else if (pressed && wasPressed && !longDone && now - lastButton > 600) {
    longDone = true;
    handle('n');
  }

  if (now - lastCheck >= 5) {
    lastCheck = now;
    readSensorsSlowly();
    if (mode != Mode::Off) {
      if (const char *why = problem()) turnOff(why);
      else if (now - lastCommand > IDLE_OFF_MS) turnOff("idle for 5 minutes");
    }
  }

  // with the output off, the page still shows the shaft turned by hand
  static uint32_t lastIdleRead = 0;
  if (streaming && mode != Mode::Knob && now - lastIdleRead >= 20) {
    lastIdleRead = now;
    float deg;
    if (readAngle(deg)) lastMech = deg * DEG;
  }
  stream(mode == Mode::Knob ? velocity * 60.0f / (2.0f * PI_F) : 0.0f);

  static uint32_t lastAngle = 0;
  if (showAngle && mode != Mode::Knob && now - lastAngle >= 100) {
    lastAngle = now;
    float deg;
    if (readAngle(deg)) Serial.println(deg, 2);
    else Serial.println("MT6701: no answer");
  }

  if (mode == Mode::Off) return;

  if (mode == Mode::Knob) {
    knobTick();
    static uint32_t lastReport = 0;
    if (now - lastReport >= 50) {
      lastReport = now;
      reportPosition();
    }
    return;
  }

  if (mode == Mode::Spin) theta = fmodf(theta + TWO_PI * SPIN_ELEC_HZ * dt, TWO_PI);
  const float step = RAMP_V_PER_S * dt;
  applied = clampf(target, applied - step, applied + step);
  writeDuty(phaseDuties(applied, theta, vbus));
}
