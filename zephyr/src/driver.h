#pragma once
#include "foc_math.h"

#include <stdint.h>

// The L6230 on the IHM07M1: three PWM inputs (TIM1, 20 kHz) and three enable pins.
constexpr uint32_t PWM_HZ = 20000;

void driverInit();
void enableOutputs(bool on);  // safe from any thread or interrupt
void runPwm(bool on);         // stopped while the output is off, its edges disturb the sensor
void writeDuty(const Phases &d);
// Swings around `middle`, with soundSample() 20000 times a second. Full scale is `peak`.
void writeSound(const Phases &middle, const Phases &peak);
struct InterruptTime {
  float average, longest;  // us, since the last call
};
InterruptTime soundInterruptTime();
