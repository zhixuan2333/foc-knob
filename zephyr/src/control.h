#pragma once
#include <zephyr/kernel.h>

#include "knob.h"

enum class Mode { Off, Hold, Spin, Knob };
enum class Busy { No, Calibrating, Running };
enum class Job { None, StartKnob, Calibrate, SpeedTest, ShowRun, SensorTest };

// What the threads share. Take a Locked before touching it, and never wait or print meanwhile:
// the 2 kHz loop needs the lock too.
struct State {
  Mode mode = Mode::Off;
  Busy busy = Busy::No;
  float target = V_START_VOLTS;  // requested volts
  float damping = 0.02f;         // volts per rad/s
  int profile = 0;
#ifndef KNOB_DIAL
  Profile custom = clicks("custom", 20, 0, 0.7f);  // the last feel, set with P
  float curve[CURVE_POINTS];     // of the custom feel
  Knob knob;
#endif
  Calibration calibration;
  bool calibrated = false;

  bool streaming = false;    // '@' lines
  bool turnStream = false;   // '#' lines
  bool showAngle = false;
  uint32_t lastCommand = 0;  // ms, also when the knob was last turned
  uint32_t driveTime = 0, goalTime = 0, tugTime = 0;

  uint32_t knockTime = 0;    // ms, last knock of the motor

  float mech = 0.0f;      // shaft angle, rad
  bool angleOk = false;
  float velocity = 0.0f;  // rad/s
  float softStart = 0.0f;
  float volts = 0.0f;     // push right now
  uint32_t slowestTickUs = 0, lateTicks = 0;
  float moved = 0.0f, movedLow = 0.0f, movedHigh = 0.0f;  // rad, since the last '?'
};
extern State state;
extern struct k_mutex stateLock;

struct Locked {
  Locked() { k_mutex_lock(&stateLock, K_FOREVER); }
  ~Locked() { k_mutex_unlock(&stateLock); }
  Locked(const Locked &) = delete;
};

const Profile &feel();

void controlInit();

// These three take the lock themselves.
void turnOff(const char *why);      // a reason is reported by the protocol thread
void startField(Mode mode);         // Hold or Spin; again = off
void selectProfile(int next);

// Work that needs the sensor runs in the control thread, one job at a time.
void startJob(Job job);
bool jobRunning();
void stopJob(const char *why);
const char *jobStop();              // why the running job has to end, or nullptr
void allowOutputs();                // outputs on, unless the job has to end

const char *nextNews();             // the next "Output off" reason, or nullptr
extern const char *const STARTED;   // instead of a reason: something was switched on
