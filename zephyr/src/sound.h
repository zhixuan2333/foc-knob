#pragma once
#include <stdint.h>

#include "foc_math.h"

// The motor as a loudspeaker: notes (T) or recorded sound (0xA5), pushed on top of the knob's force.
// Except for soundSample(), call these with the state locked.

// At 100 %. A 12 V supply gives no more than 7 V; the clicks take theirs first.
constexpr float SOUND_VOLTS = V_LIMIT > 5.0f ? 7.0f : V_LIMIT;

void addNote(float hz, float seconds, float volume);  // hz 0 = rest; ignored when 32 are waiting
void addWave(const uint8_t *bytes, int count);        // 20000 samples a second, low byte first
void clearSound();                                    // fades out
float nextSound(float dt);  // volts to push with for the next `dt` seconds, 0 = silent

int32_t soundSample();      // -32768..32767, for the 20 kHz interrupt
float soundLevel();         // the last of these, -1..1

#ifdef KNOB_DIAL
constexpr int WAVE_ROOM = 1024;  // the haptic engine needs the rest
#else
constexpr int WAVE_ROOM = 2048;
#endif

int waveWaiting();          // samples not played yet
uint32_t waveShortages();   // how often they ran out
