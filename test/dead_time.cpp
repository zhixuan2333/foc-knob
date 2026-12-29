// The making up for the dead time in the sound, against a motor phase that has one.
//   c++ -std=c++17 -O2 -Wall -fsanitize=undefined -Izephyr/src test/dead_time.cpp -o /tmp/dead_time && /tmp/dead_time
#include <math.h>
#include <stdio.h>

#include <initializer_list>

#include "dead_time.h"

// The harmonics of the current along `along` (electrical rad), with a real dead time and motor of these sizes.
static double distortion(double level, double angle, double hz, double R, double L, double lostUs, double blend, double w, int share) {
  const double vbus = 12.4, ke = 0.056, pi = M_PI, T = 50e-6;
  DeadTime d;
  double i[3] = {0, 0, 0}, sums[11][2] = {}, elec = angle;
  int32_t rest[3] = {0, 0, 0};
  const int from = 4000, n = 20000;
  for (int k = 0; k < from + n; k++) {
    int32_t want[3], emf[3], add[3];
    double full[3], v[3], mean = 0;
    elec += w * 7 * T;
    const double s = level * 7 * sin(2 * pi * hz * k * T);
    for (int p = 0; p < 3; p++) {
      const double a = elec - p * 2 * pi / 3;
      full[p] = 1800 + (2 * cos(a) - s * sin(a)) / vbus * 3600;
      want[p] = (int32_t)floor(full[p]);
      emf[p] = (int32_t)(-ke * w * sin(a) / vbus * 3600);
    }
    d.next(want, emf, share, add);
    for (int p = 0; p < 3; p++) {
      const int32_t exact = (int32_t)((full[p] - floor(full[p])) * 32768) + add[p] * 128 + rest[p];
      rest[p] = exact & 0x7fff;
      v[p] = (want[p] + (exact >> 15)) / 3600.0 * vbus - fmax(-1, fmin(1, i[p] / blend)) * lostUs / 50 * vbus;
      mean += v[p] / 3;
    }
    double q = 0;
    for (int p = 0; p < 3; p++) {
      const double a = elec - p * 2 * pi / 3;
      for (int m = 0; m < 10; m++) i[p] += (v[p] - mean + ke * w * sin(a) - R * i[p]) / L * T / 10;
      q -= i[p] * sin(a) * 2 / 3;
    }
    if (k >= from)
      for (int h = 1; h <= 10; h++) sums[h][0] += q * sin(2 * pi * hz * h * k * T), sums[h][1] += q * cos(2 * pi * hz * h * k * T);
  }
  double rest2 = 0;
  for (int h = 2; h <= 10; h++) rest2 += sums[h][0] * sums[h][0] + sums[h][1] * sums[h][1];
  return 100 * sqrt(rest2) / hypot(sums[1][0], sums[1][1]);
}

int main() {
  int bad = 0;
  printf("               without -> with, %% of harmonics\n");
  for (double level : {0.05, 0.3, 0.8})
    for (double angle : {0.0, 0.7, 1.4}) {
      const double a = distortion(level, angle, 440, 10.4, 2.8e-3, 1.1, 0.02, 0, 0), b = distortion(level, angle, 440, 10.4, 2.8e-3, 1.1, 0.02, 0, 256);
      const double c = distortion(level, angle, 440, 12, 2.3e-3, 0.9, 0.03, 0, 256);  // a motor that is not as measured
      printf("level %3.0f %% angle %.1f: %5.2f -> %5.2f   motor off by 15-50 %%: %5.2f\n", level * 100, angle, a, b, c);
      if (b > a + 0.3 || c > a + 0.3) bad++;
    }
  const double a = distortion(0.3, 0, 440, 10.4, 2.8e-3, 1.1, 0.02, 3.5, 0), b = distortion(0.3, 0, 440, 10.4, 2.8e-3, 1.1, 0.02, 3.5, 256);
  printf("turning at 33 rpm:         %5.2f -> %5.2f\n", a, b);
  if (b > a) bad++;
  printf(bad ? "FAILED %d\n" : "ok\n", bad);
  return bad != 0;
}
