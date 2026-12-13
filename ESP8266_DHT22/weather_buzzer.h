#pragma once

#include <stdint.h>

enum class WeatherSound { Unavailable, Dry, Forecast, Rain };

// Se atiende desde loop(). El core termina cada tono de forma independiente.
class WeatherBuzzer {
 public:
  constexpr WeatherBuzzer(bool enabled, uint8_t pin, unsigned int frequency,
                          uint16_t durationMs, uint16_t gapMs)
      : enabled_(enabled), pin_(pin), frequency_(frequency),
        durationMs_(durationMs), gapMs_(gapMs) {}

  void begin() {
    if (!enabled_) return;
    digitalWrite(pin_, LOW);
    pinMode(pin_, OUTPUT);
  }

  void tick(uint32_t now, WeatherSound weather, bool manual, bool manualOn) {
    if (!enabled_) return;
    if (sounding_ && now - startedAt_ > durationMs_) sounding_ = false;

    const bool weatherChanged = weather != WeatherSound::Unavailable && weather != lastWeather_;
    // Una consulta fallida o un corte no convierten lluvia en un estado seco.
    if (weather != WeatherSound::Unavailable) lastWeather_ = weather;

    const Mode mode = manual ? (manualOn ? Mode::ManualOn : Mode::ManualOff) : Mode::Automatic;
    if (mode != mode_) {
      mode_ = mode;
      cancel();
      if (mode == Mode::ManualOn) start(now, false);
      return; // El retorno a automático toma el clima vigente como referencia.
    }
    if (mode != Mode::Automatic) return;

    if (weather == WeatherSound::Unavailable || weather == WeatherSound::Dry) {
      cancel();
    } else if (weatherChanged) {
      cancel();
      start(now, weather == WeatherSound::Forecast);
    } else if (secondPending_ && now - startedAt_ >= uint32_t{durationMs_} + gapMs_) {
      start(now, false);
    }
  }

 private:
  enum class Mode { Automatic, ManualOff, ManualOn };

  void start(uint32_t now, bool secondPending) {
    tone(pin_, frequency_, durationMs_);
    startedAt_ = now;
    sounding_ = true;
    secondPending_ = secondPending;
  }

  void cancel() {
    if (sounding_) noTone(pin_);
    sounding_ = false;
    secondPending_ = false;
  }

  bool enabled_;
  uint8_t pin_;
  unsigned int frequency_;
  uint16_t durationMs_;
  uint16_t gapMs_;
  uint32_t startedAt_ = 0;
  WeatherSound lastWeather_ = WeatherSound::Unavailable;
  Mode mode_ = Mode::Automatic;
  bool sounding_ = false;
  bool secondPending_ = false;
};
