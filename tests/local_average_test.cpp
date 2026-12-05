#include "local_average.h"
#include <cassert>
#include <cmath>
#include <iostream>

int main() {
  LocalAverage average;
  float t = 0, h = 0;
  assert(!average.get(0, t, h));
  assert(!average.hasSample() && !average.fresh(0));
  average.add(0, 20, 50);
  assert(average.get(0, t, h) && t == 20 && h == 50);
  average.add(2500, NAN, 90);
  average.add(5000, 24, 60);
  assert(average.hasSample() && average.sampleId() == 5000);
  assert(average.fresh(15000) && average.sampleAge(15000) == 10000);
  assert(!average.fresh(15001));
  assert(average.get(5000, t, h) && t == 22 && h == 55);
  assert(!average.get(15001, t, h));
  for (uint32_t now = 20000; now <= 180000; now += 2500) average.add(now, 20, 50);
  average.add(180001, 40, 90);
  assert(average.get(180001, t, h) && t < 21 && h < 52);
  for (uint32_t now = 182500; now <= 380000; now += 2500) average.add(now, 30, 70);
  assert(average.get(380000, t, h) && std::fabs(t - 30) < 0.01 && std::fabs(h - 70) < 0.01);
  LocalAverage wrap;
  wrap.add(UINT32_MAX - 5000, 11, 44);
  assert(wrap.get(1000, t, h) && t == 11 && h == 44);
  assert(!wrap.get(10000, t, h));
  std::cout << "PASS: promedio movil, arranque, NaN, antiguedad, perturbacion, cambio sostenido y rollover.\n";
}
