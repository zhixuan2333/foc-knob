#pragma once
#include "knob.h"

// The calibration lives in the last page of the flash, in the format of the Arduino version.
bool loadCalibration(Calibration &out);
bool saveCalibration(const Calibration &c);
