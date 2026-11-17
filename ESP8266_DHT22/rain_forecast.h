#pragma once

#include <stdint.h>

constexpr uint32_t FORECAST_HOUR_SECONDS = 3600;
constexpr uint32_t FORECAST_WINDOW_SECONDS = 3 * FORECAST_HOUR_SECONDS;
constexpr int FORECAST_RAIN_CHANCE = 75;
constexpr float FORECAST_RAIN_MM = 0.4f;

enum class RainForecastState { Unavailable, Dry, Rain };

// Cuatro horas pueden solaparse con la ventana. Una hora extra permite
// desplazarla entre consultas, incluso cuando cambia la hora.
struct RainForecast {
  uint32_t capturedAt = 0;
  uint32_t starts[5] = {};
  uint8_t rainMask = 0;

  void add(uint32_t start, bool rain) {
    if (!capturedAt || start == 0 || start > UINT32_MAX - FORECAST_HOUR_SECONDS ||
        start + FORECAST_HOUR_SECONDS <= capturedAt ||
        (start >= capturedAt &&
         start - capturedAt >= FORECAST_WINDOW_SECONDS + FORECAST_HOUR_SECONDS)) return;
    for (unsigned i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
      if (starts[i] == 0 || starts[i] == start) {
        starts[i] = start;
        if (rain) rainMask |= 1U << i;
        return;
      }
    }
  }

  RainForecastState stateAt(uint32_t now) const {
    if (!capturedAt || now < capturedAt || now > UINT32_MAX - FORECAST_WINDOW_SECONDS)
      return RainForecastState::Unavailable;
    const uint32_t end = now + FORECAST_WINDOW_SECONDS;
    for (unsigned i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
      if ((rainMask & (1U << i)) && starts[i] < end &&
          starts[i] + FORECAST_HOUR_SECONDS > now) return RainForecastState::Rain;
    }
    // Solo se confirma una ventana seca si las horas válidas la cubren entera.
    uint32_t coveredUntil = now;
    while (coveredUntil < end) {
      uint32_t next = coveredUntil;
      for (uint32_t start : starts) {
        if (start && start <= coveredUntil && start + FORECAST_HOUR_SECONDS > next)
          next = start + FORECAST_HOUR_SECONDS;
      }
      if (next == coveredUntil) return RainForecastState::Unavailable;
      coveredUntil = next;
    }
    return RainForecastState::Dry;
  }
};
