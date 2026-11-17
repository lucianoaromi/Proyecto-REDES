#pragma once

#include <ArduinoJson.h>
#include <math.h>
#include <stdint.h>
#include "rain_forecast.h"

#if ARDUINOJSON_VERSION_MAJOR != 6 || ARDUINOJSON_VERSION_MINOR < 21 || \
    (ARDUINOJSON_VERSION_MINOR == 21 && ARDUINOJSON_VERSION_REVISION < 6)
#error "Instalar ArduinoJson 6.21.6 (version probada con ESP8266 Core 3.1.2)."
#endif

struct WeatherReadings {
  float temperature;
  float currentPrecip;
  int conditionCode;
  int humidity;
  RainForecast forecast;
  uint32_t observedAt;
};

constexpr size_t WEATHER_CURRENT_CAPACITY = JSON_OBJECT_SIZE(1) + JSON_OBJECT_SIZE(5) + JSON_OBJECT_SIZE(1);
constexpr size_t WEATHER_HOUR_CAPACITY = JSON_ARRAY_SIZE(1) + JSON_OBJECT_SIZE(4);
constexpr size_t WEATHER_FORECAST_BASE = WEATHER_CURRENT_CAPACITY + JSON_OBJECT_SIZE(2);
constexpr size_t WEATHER_FILTER_CAPACITY = WEATHER_FORECAST_BASE + JSON_ARRAY_SIZE(1) +
    JSON_OBJECT_SIZE(1) + WEATHER_HOUR_CAPACITY;
// Dos dias de hasta 25 horas. 256 bytes para claves y espacio de trabajo del filtro.
constexpr size_t WEATHER_JSON_CAPACITY = WEATHER_FORECAST_BASE + JSON_ARRAY_SIZE(2) +
    2 * (JSON_OBJECT_SIZE(1) + 25 * WEATHER_HOUR_CAPACITY) + 256;

enum class WeatherJsonStatus { Ok, InvalidJson, InvalidFields, IncompleteBody, Timeout };

template <typename Input>
WeatherJsonStatus parseWeatherJson(Input &input, JsonDocument &document, uint32_t now,
                                   WeatherReadings &output) {
  StaticJsonDocument<WEATHER_FILTER_CAPACITY> filter;
  filter["current"]["temp_c"] = true;
  filter["current"]["precip_mm"] = true;
  filter["current"]["condition"]["code"] = true;
  filter["current"]["humidity"] = true;
  filter["current"]["last_updated_epoch"] = true;
  if (now) {
    auto hour = filter["forecast"]["forecastday"][0]["hour"][0];
    hour["time_epoch"] = true;
    hour["will_it_rain"] = true;
    hour["chance_of_rain"] = true;
    hour["precip_mm"] = true;
  }

  DeserializationError error = deserializeJson(document, input,
      DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(10));
  if (error || filter.overflowed() || document.overflowed()) {
    return WeatherJsonStatus::InvalidJson;
  }

  JsonObjectConst current = document["current"];
  // is<T>() rechaza tambien campos ausentes, null, booleanos y cadenas numericas.
  if (!current["temp_c"].is<float>() || !current["precip_mm"].is<float>() ||
      !current["condition"]["code"].is<int>() || !current["humidity"].is<int>()) {
    return WeatherJsonStatus::InvalidFields;
  }

  WeatherReadings candidate = {
    current["temp_c"].as<float>(), current["precip_mm"].as<float>(),
    current["condition"]["code"].as<int>(),
    current["humidity"].as<int>(), {},
    current["last_updated_epoch"].is<uint32_t>() ? current["last_updated_epoch"].as<uint32_t>() : 0
  };
  if (!isfinite(candidate.temperature) || !isfinite(candidate.currentPrecip) ||
      candidate.currentPrecip < 0 || candidate.conditionCode <= 0 ||
      candidate.humidity < 0 || candidate.humidity > 100) {
    return WeatherJsonStatus::InvalidFields;
  }
  if (now) {
    candidate.forecast.capturedAt = now;
    for (JsonObjectConst day : document["forecast"]["forecastday"].as<JsonArrayConst>()) {
      for (JsonObjectConst hour : day["hour"].as<JsonArrayConst>()) {
        if (!hour["time_epoch"].is<uint32_t>() || !hour["will_it_rain"].is<int>() ||
            !hour["chance_of_rain"].is<int>() || !hour["precip_mm"].is<float>()) continue;
        const int willRain = hour["will_it_rain"].as<int>();
        const int chance = hour["chance_of_rain"].as<int>();
        const float precip = hour["precip_mm"].as<float>();
        if ((willRain != 0 && willRain != 1) || chance < 0 || chance > 100 ||
            !isfinite(precip) || precip < 0) continue;
        candidate.forecast.add(hour["time_epoch"].as<uint32_t>(),
            willRain == 1 && (chance >= FORECAST_RAIN_CHANCE || precip >= FORECAST_RAIN_MM));
      }
    }
  }
  output = candidate; // Ninguna asignacion parcial ante datos invalidos.
  return WeatherJsonStatus::Ok;
}

// Lector para ArduinoJson: plazo TOTAL, incluso si el servidor envia bytes lentamente.
// Client y Clock se parametrizan para probar exactamente este lector sin red ni hardware.
template <typename Client, typename Clock>
class WeatherJsonReader {
 public:
  WeatherJsonReader(Client &client, uint32_t timeoutMs, int contentLength)
      : client_(client), started_(Clock::now()), timeoutMs_(timeoutMs),
        contentLength_(contentLength) {}

  int read() {
    if (contentLength_ >= 0 && bytesRead_ >= static_cast<size_t>(contentLength_)) return -1;
    while (static_cast<uint32_t>(Clock::now() - started_) < timeoutMs_) {
      if (client_.available()) {
        int c = client_.read();
        if (c >= 0) {
          ++bytesRead_;
          if ((bytesRead_ & 255U) == 0) Clock::idle(); // Ceder CPU aun con datos continuos.
          return c;
        }
      } else if (!client_.connected()) {
        return -1;
      }
      Clock::idle();
    }
    timedOut_ = true;
    return -1;
  }

  size_t readBytes(char *buffer, size_t length) {
    size_t count = 0;
    while (count < length) {
      int c = read();
      if (c < 0) break;
      buffer[count++] = static_cast<char>(c);
    }
    return count;
  }

  // Tras el objeto raiz solo se admite espacio JSON. Verificar tambien el framing HTTP.
  bool finish() {
    int c;
    while ((c = read()) >= 0) {
      if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
    }
    return !timedOut_ && (contentLength_ < 0 || bytesRead_ == static_cast<size_t>(contentLength_));
  }

  bool timedOut() const { return timedOut_; }
  size_t bytesRead() const { return bytesRead_; }

 private:
  Client &client_;
  uint32_t started_;
  uint32_t timeoutMs_;
  int contentLength_;
  size_t bytesRead_ = 0;
  bool timedOut_ = false;
};

template <typename Client, typename Clock>
WeatherJsonStatus readWeatherResponse(Client &client, int contentLength, uint32_t timeoutMs,
                                     WeatherReadings &output, size_t &bytesRead, uint32_t now) {
  WeatherJsonReader<Client, Clock> reader(client, timeoutMs, contentLength);
  WeatherReadings candidate;
  // Si falta hora o heap, seguir leyendo current con un documento pequeño.
  DynamicJsonDocument forecastDocument(now ? WEATHER_JSON_CAPACITY : 0);
  WeatherJsonStatus status;
  if (forecastDocument.capacity() >= WEATHER_JSON_CAPACITY) {
    status = parseWeatherJson(reader, forecastDocument, now, candidate);
  } else {
    StaticJsonDocument<WEATHER_CURRENT_CAPACITY + 128> currentDocument;
    status = parseWeatherJson(reader, currentDocument, 0, candidate);
  }
  if (status == WeatherJsonStatus::Ok && !reader.finish()) {
    status = WeatherJsonStatus::IncompleteBody;
  }
  bytesRead = reader.bytesRead();
  if (reader.timedOut()) return WeatherJsonStatus::Timeout;
  if (status == WeatherJsonStatus::Ok) output = candidate;
  return status;
}
