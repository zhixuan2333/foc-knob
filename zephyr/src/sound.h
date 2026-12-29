#pragma once
#include <stdint.h>

// The motor as a loudspeaker: recorded sound, pushed on top of the knob's force.
// Except for soundSample(), call these with the state locked.

// At 100 %. A 12 V supply gives no more than this; the clicks take theirs first.
constexpr float SOUND_VOLTS = 7.0f;

void addWave(const uint8_t *bytes, int count);  // 20000 samples a second, low byte first
void clearSound();                              // fades out
float nextSound();                              // volts of the loudest sample now, 0 = silent

int32_t soundSample();      // -32768..32767, for the 20 kHz interrupt
float soundLevel();         // the last of these, -1..1

constexpr int WAVE_ROOM = 1024;  // the haptic engine needs the rest
int waveWaiting();          // samples not played yet
uint32_t waveShortages();   // how often they ran out
