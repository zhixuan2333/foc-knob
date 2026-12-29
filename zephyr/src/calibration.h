#pragma once
#include "foc_math.h"

// The calibration lives in the last page of the flash.
bool loadCalibration(Calibration &out);

// Turns the motor for 9 s and saves the result. Runs in the control thread instead of the knob, and
// ends early when jobStop() says so.
void calibrate();
