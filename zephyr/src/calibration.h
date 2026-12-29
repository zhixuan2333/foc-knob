#pragma once
#include "knob.h"

// The calibration lives in the last page of the flash.
bool loadCalibration(Calibration &out);
bool saveCalibration(const Calibration &c);
