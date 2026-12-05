#pragma once
#include <stdint.h>
#include <math.h>

// 19 cubetas de 10 s: ventana aproximada de 180 s, ponderada por muestra.
class LocalAverage {
 public:
  bool hasSample() const { return valid_; }
  uint32_t sampleId() const { return lastValid_; }
  uint32_t sampleAge(uint32_t now) const { return uint32_t(now - lastValid_); }
  bool fresh(uint32_t now) const { return valid_ && sampleAge(now) <= 10000U; }
  void add(uint32_t now, float temperature, float humidity) {
    if (!isfinite(temperature) || !isfinite(humidity)) return;
    advance(now);
    Bucket &bucket = buckets_[index_];
    bucket.t += temperature;
    bucket.h += humidity;
    ++bucket.count;
    lastValid_ = now;
    valid_ = true;
  }

  bool get(uint32_t now, float &temperature, float &humidity) {
    advance(now);
    // Dos lecturas perdidas consecutivas como margen para bloqueos puntuales.
    if (!fresh(now)) return false;
    float t = 0, h = 0;
    uint32_t count = 0;
    for (const Bucket &bucket : buckets_) {
      t += bucket.t; h += bucket.h; count += bucket.count;
    }
    if (!count) return false;
    temperature = t / count; humidity = h / count;
    return true;
  }

 private:
  struct Bucket { float t = 0, h = 0; uint16_t count = 0; };
  Bucket buckets_[19];
  uint32_t start_ = 0, lastValid_ = 0;
  uint8_t index_ = 0;
  bool started_ = false, valid_ = false;

  void advance(uint32_t now) {
    if (!started_) { start_ = now; started_ = true; return; }
    uint32_t steps = uint32_t(now - start_) / 10000U;
    if (!steps) return;
    start_ += steps * 10000U;
    if (steps >= 19) {
      for (Bucket &bucket : buckets_) bucket = Bucket{};
      index_ = 0;
      return;
    }
    while (steps--) { index_ = (index_ + 1) % 19; buckets_[index_] = Bucket{}; }
  }
};
