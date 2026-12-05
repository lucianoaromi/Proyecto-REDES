#pragma once

#include <stdint.h>
#include <time.h>

namespace WeatherObservation {
enum class State : uint8_t { Unverified, Current, Old };
constexpr uint32_t MAX_AGE_SECONDS = 30 * 60;
constexpr uint32_t FUTURE_TOLERANCE_SECONDS = 2 * 60;

inline State classify(uint32_t observed, time_t syncedNow, uint32_t minEpoch) {
  if (syncedNow <= 0 || static_cast<uint64_t>(syncedNow) > UINT32_MAX ||
      observed < minEpoch) return State::Unverified;
  const uint32_t now = static_cast<uint32_t>(syncedNow);
  if (now < minEpoch) return State::Unverified;
  if (observed > now) {
    // Dentro de la tolerancia, la observación tiene edad efectiva cero.
    return observed - now <= FUTURE_TOLERANCE_SECONDS ? State::Current : State::Unverified;
  }
  return now - observed <= MAX_AGE_SECONDS ? State::Current : State::Old;
}
}
