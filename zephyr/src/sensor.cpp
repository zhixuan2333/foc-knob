#include "sensor.h"

#include <math.h>
#include <stm32_ll_gpio.h>
#include <zephyr/drivers/i2c.h>

#include "board.h"
#include "foc_math.h"
#include "timing.h"

static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(i2c1));
static const uint16_t MT6701_ADDR = 0x06;
static const uint8_t REG_ANGLE = 0x03;
static const int ANGLE_TRIES = 5;

float expectedRate = 0.0f;
SensorCounts sensorCounts;

// Reads both angle registers in one burst (0x03 has to come before 0x04).
static bool readAngleOnce(float &deg) {
  uint8_t raw[2];
  if (i2c_write_read(bus, MT6701_ADDR, &REG_ANGLE, 1, raw, 2) != 0) {
    sensorCounts.dropped++;
    return false;
  }
  deg = angleFromRegisters(raw[0], raw[1]);
  return true;
}

// A read cut off halfway can leave the sensor holding SDA low. Clock it free and restart.
static void recoverBus() {
  if (!LL_GPIO_IsInputPinSet(GPIOB, LL_GPIO_PIN_9)) sensorCounts.stuckSda++;
  if (!LL_GPIO_IsInputPinSet(GPIOB, LL_GPIO_PIN_8)) sensorCounts.stuckScl++;
  i2c_recover_bus(bus);
  sensorCounts.busResets++;
}

// On this module the I2C stops answering while the OUT pin is near 0 V, which is when the sensor
// itself reports about 0 to 20 deg. So its zero is kept away from the shaft: before the reported
// angle gets there, the zero moves half a turn, and zeroShift is added back here.
// The register is lost at power off; nothing is written to the sensor's EEPROM.
static const uint8_t REG_ZERO_MSB = 0x32;
static float zeroShift = 0.0f;  // degrees

static bool writeZero(float shift) {
  const uint8_t message[2] = {REG_ZERO_MSB, (uint8_t)(shift > 90.0f ? 0x08 : 0x00)};
  return i2c_write(bus, message, sizeof message, MT6701_ADDR) == 0;
}

// Finds out where the zero is. If the shaft already stands in the dead spot, moving the zero
// either way gets it out; only a few percent of the messages get through there.
static bool findZero() {
  const uint32_t begin = millis();
  for (int i = 0; millis() - begin < 500; i++) {
    feedWatchdog();
    uint8_t value;
    if (i2c_write_read(bus, MT6701_ADDR, &REG_ZERO_MSB, 1, &value, 1) == 0) {
      const uint8_t nibble = value & 0x0F;
      if (nibble == 0x00 || nibble == 0x08) {
        zeroShift = nibble ? 180.0f : 0.0f;
        return true;
      }
    }
    if (i >= 10) writeZero((i / 20) % 2 ? 180.0f : 0.0f);
  }
  return false;
}

static float wrap360(float deg) { return deg >= 360.0f ? deg - 360.0f : deg < 0.0f ? deg + 360.0f : deg; }

float angleGap(float a, float b) {
  const float d = fabsf(a - b);
  return d > 180.0f ? 360.0f - d : d;
}

// PWM edges leak into the sensor wires: some reads are refused and some come back with wrong bits.
// Refused reads are repeated. An angle far from the last one counts only if a second read agrees.
bool readAngle(float &deg) {
  static float last = -1.0f;
  static uint32_t lastTime = 0;    // ms
  static uint32_t lastCycles = 0;
  if (last < 0.0f || millis() - lastTime > 50) {
    last = -1.0f;
    if (!findZero()) return false;
  }
  float candidate = -1.0f;
  for (int i = 0; i < ANGLE_TRIES; i++) {
    const uint32_t t0 = cycles();
    float now;
    if (!readAngleOnce(now)) {
      if (usSince(t0) > 1000) recoverBus();  // timed out, not just refused
      continue;
    }
    const float reported = now;
    float shift = zeroShift;
    now = wrap360(reported + shift);
    if (last >= 0.0f && angleGap(now, last) > 90.0f) {  // the zero has just moved, or not yet
      shift = 180.0f - shift;
      now = wrap360(reported + shift);
    }
    const bool nearLast =
        last >= 0.0f && angleGap(now, wrap360(last - expectedRate * usSince(lastCycles) * 1e-6f)) < 0.25f;
    const bool confirmed = candidate >= 0.0f && angleGap(now, candidate) < 1.0f;
    if (nearLast || confirmed) {
      last = now;
      deg = wrap360(360.0f - now);  // the sensor counts up anticlockwise, the knob clockwise
      lastTime = millis();
      lastCycles = cycles();
      zeroShift = shift;
      if (reported < 70.0f || reported > 330.0f) {
        for (int j = 0; j < 3 && !writeZero(180.0f - shift); j++) {}
      }
      return true;
    }
    if (candidate >= 0.0f) sensorCounts.rejected++;
    candidate = now;
  }
  return false;
}
