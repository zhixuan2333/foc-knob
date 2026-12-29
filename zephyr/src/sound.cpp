#include "sound.h"

#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "timing.h"

// One sample for every PWM period: nothing has to be calculated in between.
static const uint32_t WAVE_SIZE = WAVE_ROOM;       // samples, 51 ms
static const uint32_t WAVE_START = WAVE_SIZE / 2;  // 26 ms
static const uint32_t STALE_MS = 1000;

static int16_t wave[WAVE_SIZE];
static volatile uint32_t written = 0, taken = 0;  // counted on and on
static volatile bool playing = false;
static volatile int gain = 0;  // 0..256, moves by one a sample: fades of 13 ms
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

void clearSound() {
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

static volatile int32_t lastSample = 0;

int32_t soundSample() {
  nextWaveSample();
  return lastSample = current * gain >> 8;
}

float soundLevel() { return lastSample / 32768.0f; }

float nextSound() {
  // what is left of an old piece must not start the next one
  if (!playing && waveWaiting() > 0 && millis() - lastAdded > STALE_MS) clearSound();
  return playing || gain > 0 || waveWaiting() >= (int)WAVE_START ? SOUND_VOLTS : 0.0f;
}
