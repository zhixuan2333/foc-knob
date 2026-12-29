#include "sound.h"

#include <math.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "driver.h"
#include "timing.h"

// ---- notes: a square wave ----

#ifdef KNOB_DIAL
static const int NOTES = 1;  // not used there
#else
static const int NOTES = 32;
#endif
static const float FADE_S = 0.004f;  // against clicks at both ends of a note; low notes take a whole period

// Low sounds would shake the shaft from click to click instead of being heard, so they get weaker.
static const float LOW_HZ = 280.0f;

struct Note {
  float hz, seconds, volts;
};
static Note notes[NOTES];
static int first = 0, waiting = 0;
static float played = 0.0f;  // seconds of the first note
static uint32_t phase = 0;
static volatile uint32_t phaseStep = 0;

void addNote(float hz, float seconds, float volume) {
  if (waiting == NOTES) return;
  notes[(first + waiting++) % NOTES] = {hz, seconds, hz > 0.0f ? volume * SOUND_VOLTS : 0.0f};
}

static float nextNote(float dt) {
  while (waiting > 0 && played >= notes[first].seconds) {
    played -= notes[first].seconds;
    first = (first + 1) % NOTES;
    waiting--;
  }
  if (waiting == 0) {
    played = 0.0f;
    return 0.0f;
  }
  const Note &n = notes[first];
  const float edge = fminf(played + dt, n.seconds - played);
  played += dt;
  if (n.volts <= 0.0f) return 0.0f;
  const float low = fminf(n.hz / LOW_HZ, 1.0f);
  const float volts = n.volts * low * low;  // the same movement at every low tone
  phaseStep = (uint32_t)(n.hz * (4294967296.0f / PWM_HZ));
  return volts * fminf(edge / fmaxf(FADE_S, 1.0f / n.hz), 1.0f);
}

// ---- recorded sound ----

// One sample for every PWM period: nothing has to be calculated in between.
static const uint32_t WAVE_SIZE = WAVE_ROOM;       // samples, 102 ms
static const uint32_t WAVE_START = WAVE_SIZE / 2;  // 51 ms
static const uint32_t STALE_MS = 1000;

static int16_t wave[WAVE_SIZE];
static volatile uint32_t written = 0, taken = 0;  // counted on and on
static volatile bool playing = false;
static volatile int gain = 0;  // 0..256, moves by one a sample: fades of 13 ms
static volatile bool useWave = false;
static volatile uint32_t shortages = 0;
static int32_t current = 0;            // the sample
static int32_t slow = 0;               // running mean, taken away: no bass and no steady push
static uint32_t lastAdded = 0;         // ms

void addWave(const uint8_t *bytes, int count) {
  lastAdded = millis();
  uint32_t at = written;
  for (int i = 0; i < count && at - taken < WAVE_SIZE; i++) {
    wave[at++ % WAVE_SIZE] = (int16_t)(bytes[2 * i] | bytes[2 * i + 1] << 8);
  }
  compiler_barrier();  // the interrupt may read them from here on
  written = at;
}

static void clearWave() {
  const unsigned int key = irq_lock();
  taken = written;
  playing = false;
  irq_unlock(key);
}

int waveWaiting() { return written - taken; }
uint32_t waveShortages() { return shortages; }

static inline void nextWaveSample() {
  if (playing && written == taken) {
    playing = false;
    shortages = shortages + 1;
  }
  if (!playing && gain == 0 && written - taken >= WAVE_START) playing = true;
  if (playing) {
    const int32_t s = wave[taken % WAVE_SIZE];
    slow += (s - slow) >> 4;  // 200 Hz
    current = CLAMP(s - slow, -32768, 32767);
    taken = taken + 1;
    if (gain < 256) gain = gain + 1;
  } else if (gain > 0) {
    gain = gain - 1;  // the last sample dies away
  }
}

static inline int32_t waveSample() {
  nextWaveSample();
  return current * gain >> 8;
}

// ---- both ----

static volatile int32_t lastSample = 0;

int32_t soundSample() {
  int32_t s;
  if (useWave) {
    s = waveSample();
  } else {
    phase += phaseStep;
    s = phase >> 31 ? -32768 : 32767;
  }
  lastSample = s;
  return s;
}

float soundLevel() { return lastSample / 32768.0f; }

void clearSound() {
  waiting = 0;
  played = 0.0f;
  clearWave();
}

float nextSound(float dt) {
  static bool silent = true;
  // what is left of an old piece must not start the next one
  if (!playing && waveWaiting() > 0 && millis() - lastAdded > STALE_MS) clearWave();
  useWave = playing || gain > 0 || waveWaiting() >= (int)WAVE_START;
  float volts = SOUND_VOLTS;
  if (!useWave) {
    // Starting in the middle of a push leaves the shaft where it was.
    if (silent) phase = 1u << 30;
    volts = nextNote(dt);
  }
  silent = volts == 0.0f;
  return volts;
}
