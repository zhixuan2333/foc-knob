#pragma once
#include <stdint.h>

// MT6701 angle sensor on I2C1. Only the control thread may call these.
bool readAngle(float &deg);  // clockwise, 0..360

extern float expectedRate;  // deg/s, so that a fast turning shaft is not taken for a bad read
