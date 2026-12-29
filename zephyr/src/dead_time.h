#pragma once
#include <stdint.h>

// The L6230 keeps both of its switches off for a moment at every edge. Until the other one takes over, the
// current decides where the output goes, so a phase loses voltage where its current flows out and gains some where
// it flows in. Near zero current the two cases blend. That bends sound, so it is added back here, with a current
// worked out from the voltage: there is no current sensor in use.
// Measured with a scope on 2026-12-29 (experiments/scope/deadtime.py): 1.1 us, turning over within 0.02 A, 10.4 ohm
// and 2.8 mH a phase. The worked out current was within 2 mA of the measured one.
// No hardware access here, integers only: this runs 20000 times a second.
struct DeadTime {
  static constexpr int32_t FULL = 80;     // compare counts of 1/72 us, lost or gained at most
  static constexpr int32_t SLOPE = 307;   // /256, counts for each count of voltage across the resistance
  static constexpr int32_t SETTLE = 43;   // /256, 50 us / (2.8 mH / 10.4 ohm), less the curve of the exponential
  int32_t flow[3] = {0, 0, 0};            // current x resistance, in 1/256 counts

  // `want`: compare values asked for. `emf`: what the turning motor makes itself, in counts. `share`: 0..256.
  // `add`: what to add, in 1/256 counts.
  void next(const int32_t *want, const int32_t *emf, int32_t share, int32_t *add) {
    const int32_t middle = ((want[0] - emf[0] + want[1] - emf[1] + want[2] - emf[2]) * 21845) >> 8;  // the mean, in 1/256 counts
    for (int i = 0; i < 3; i++) {
      const int32_t push = (want[i] - emf[i]) * 256 - middle;
      const int32_t step = ((push - flow[i]) >> 4) * SETTLE >> 4;
      const int32_t now = flow[i] + step / 2;  // halfway through the period
      flow[i] += step;
      int32_t c = (now >> 4) * SLOPE >> 4;
      if (c > FULL * 256) c = FULL * 256;
      if (c < -FULL * 256) c = -FULL * 256;
      add[i] = c * share >> 8;
    }
  }
};
