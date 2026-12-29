#pragma once
#include <stdint.h>

// MT6701 angle sensor on I2C1. Only the control thread may call these.
bool readAngle(float &deg);  // clockwise, 0..360
float angleGap(float a, float b);

extern float expectedRate;  // deg/s, so that a fast turning shaft is not taken for a bad read

struct SensorCounts {
  uint32_t dropped, rejected, busResets, stuckSda, stuckScl;
};
extern SensorCounts sensorCounts;
