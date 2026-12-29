#pragma once
#include <zephyr/kernel.h>

#include "foc_math.h"

// What the threads share. Take a Locked before touching it, and never wait or print meanwhile:
// the 2 kHz loop needs the lock too.
struct State {
  bool on = false;           // the motor pushes
  Calibration calibration;
  bool calibrated = false;
  uint32_t lastCommand = 0;  // ms, also when the knob was last turned
  float mech = 0.0f;         // shaft angle, rad
  float velocity = 0.0f;     // rad/s
  float softStart = 0.0f;
};
extern State state;
extern struct k_mutex stateLock;

struct Locked {
  Locked() { k_mutex_lock(&stateLock, K_FOREVER); }
  ~Locked() { k_mutex_unlock(&stateLock); }
  Locked(const Locked &) = delete;
};

// These take the lock themselves.
void turnOff(const char *why);  // nullptr = nothing to report
const char *jobStop();          // why the calibration has to end, or nullptr
void allowOutputs();            // outputs on, unless it has to end
