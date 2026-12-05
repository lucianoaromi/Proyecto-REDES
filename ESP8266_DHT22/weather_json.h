#pragma once

#include <ArduinoJson.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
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

enum class WeatherJsonStatus { Ok, InvalidJson, InvalidFields, IncompleteBody, Timeout, NoMemory };

namespace WeatherJsonDetail {

enum class Field : uint8_t {
  Ignore, Root, Current, Condition, Forecast, Days, Day, Hours, Hour,
  Temperature, CurrentPrecip, Code, Humidity, Observation, Epoch, WillRain, Chance, HourPrecip
};

inline bool space(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
inline bool digit(int c) { return c >= '0' && c <= '9'; }

inline Field member(Field object, const char *key) {
  switch (object) {
    case Field::Root:
      if (!strcmp(key, "current")) return Field::Current;
      if (!strcmp(key, "forecast")) return Field::Forecast;
      break;
    case Field::Current:
      if (!strcmp(key, "temp_c")) return Field::Temperature;
      if (!strcmp(key, "precip_mm")) return Field::CurrentPrecip;
      if (!strcmp(key, "condition")) return Field::Condition;
      if (!strcmp(key, "humidity")) return Field::Humidity;
      if (!strcmp(key, "last_updated_epoch")) return Field::Observation;
      break;
    case Field::Condition:
      if (!strcmp(key, "code")) return Field::Code;
      break;
    case Field::Forecast:
      if (!strcmp(key, "forecastday")) return Field::Days;
      break;
    case Field::Day:
      if (!strcmp(key, "hour")) return Field::Hours;
      break;
    case Field::Hour:
      if (!strcmp(key, "time_epoch")) return Field::Epoch;
      if (!strcmp(key, "will_it_rain")) return Field::WillRain;
      if (!strcmp(key, "chance_of_rain")) return Field::Chance;
      if (!strcmp(key, "precip_mm")) return Field::HourPrecip;
      break;
    default:
      break;
  }
  return Field::Ignore;
}

// Recorre el esquema sin construir un arbol. ArduinoJson decodifica los
// numeros seleccionados. El recorrido valida tambien los valores descartados.
template <typename Input>
class WeatherProjection {
 public:
  WeatherProjection(Input &input, uint32_t now) : input_(input) {
    readings_.forecast.capturedAt = now;
  }

  WeatherJsonStatus parse(WeatherReadings &output) {
    advance();
    skipSpace();
    if (next_ != '{' || !body()) return error_;
    if (!input_.finish(next_)) return WeatherJsonStatus::IncompleteBody;
    if (!isfinite(readings_.temperature) || !isfinite(readings_.currentPrecip) ||
        readings_.currentPrecip < 0 || readings_.conditionCode <= 0 ||
        readings_.humidity < 0 || readings_.humidity > 100) {
      return WeatherJsonStatus::InvalidFields;
    }
    output = readings_;
    return WeatherJsonStatus::Ok;
  }

 private:
  struct Hour {
    uint32_t epoch = 0;
    int willRain = -1;
    int chance = -1;
    float precip = NAN;
  };

  struct Container {
    uint32_t seen;
    Field field;
    char close;
  };

  void advance() { next_ = input_.read(); }

  bool take(int c) {
    if (next_ != c) return false;
    advance();
    return true;
  }

  void skipSpace() {
    while (space(next_)) advance();
  }

  bool literal(const char *word) {
    while (*word) {
      if (!take(*word++)) return false;
    }
    return true;
  }

  static int hex(int c) {
    if (digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  bool utf8Tail(int lead) {
    if (lead < 0xC2 || lead > 0xF4) return false;
    int remaining = lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : 3;
    const int min = lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
    const int max = lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
    if (next_ < min || next_ > max) return false;
    advance();
    while (--remaining) {
      if (next_ < 0x80 || next_ > 0xBF) return false;
      advance();
    }
    return true;
  }

  // Las claves buscadas son ASCII. Las demas pueden ser arbitrariamente largas.
  bool string(char *key = nullptr, size_t capacity = 0) {
    if (!take('"')) return false;
    size_t size = 0;
    while (next_ != '"') {
      if (next_ < 0x20) return false;
      int c = next_;
      advance();
      if (c == '\\') {
        c = next_;
        advance();
        if (c == 'u') {
          c = 0;
          for (int i = 0; i < 4; ++i) {
            const int nibble = hex(next_);
            if (nibble < 0) return false;
            c = c * 16 + nibble;
            advance();
          }
        } else {
          if (c <= 0 || !strchr("\"\\/bfnrt", c)) return false;
          if (c != '"' && c != '\\' && c != '/') c = 0;
        }
      } else if (c >= 0x80 && !utf8Tail(c)) {
        return false;
      }
      if (key && size < capacity) key[size++] = c > 0 && c < 0x80 ? static_cast<char>(c) : '?';
    }
    if (key) key[size < capacity ? size : 0] = '\0';
    return take('"');
  }

  bool nextField(Container &container, Field &field) {
    if (container.close == ']') {
      field = container.field == Field::Days ? Field::Day :
              container.field == Field::Hours ? Field::Hour : Field::Ignore;
      return true;
    }
    skipSpace();
    char key[sizeof("last_updated_epoch")];
    if (!string(container.field == Field::Ignore ? nullptr : key, sizeof(key))) return false;
    field = container.field == Field::Ignore ? Field::Ignore : member(container.field, key);
    if (field != Field::Ignore) {
      const uint32_t bit = uint32_t{1} << static_cast<unsigned>(field);
      if (container.seen & bit) return false; // Rechazar campos meteorologicos ambiguos.
      container.seen |= bit;
    }
    skipSpace();
    return take(':');
  }

  bool body() {
    // Mismo limite de anidamiento que el parser anterior, sin llamadas recursivas.
    Container containers[10];
    size_t depth = 0;
    Field field = Field::Root;
    do {
      skipSpace();
      if (next_ == '{' || next_ == '[') {
        if (depth == sizeof(containers) / sizeof(containers[0])) return false;
        const bool object = next_ == '{';
        if ((field == Field::Forecast && !readings_.forecast.capturedAt) ||
            (object && (field == Field::Days || field == Field::Hours || field >= Field::Temperature))) {
          field = Field::Ignore;
        }
        if (object && field == Field::Hour) hour_ = Hour{};
        auto &container = containers[depth++];
        container = {0, field, object ? '}' : ']'};
        advance();
        skipSpace();
        if (next_ != container.close) {
          if (!nextField(container, field)) return false;
          continue;
        }
      } else if (!scalar(field)) {
        return false;
      }

      // Termino un valor. Separar el siguiente o cerrar sus contenedores.
      while (depth) {
        auto &container = containers[depth - 1];
        skipSpace();
        if (!take(container.close)) {
          if (!take(',') || !nextField(container, field)) return false;
          break;
        }
        if (container.close == '}' && container.field == Field::Hour) addHour();
        --depth;
      }
    } while (depth);
    return true;
  }

  bool scalar(Field field) {
    if (next_ == '"') return string();
    if (next_ == 't') return literal("true");
    if (next_ == 'f') return literal("false");
    if (next_ == 'n') return literal("null");
    return number(field);
  }

  void numberByte(size_t &size, bool keep) {
    if (keep && size < sizeof(number_) - 1) number_[size++] = static_cast<char>(next_);
    else if (keep) size = sizeof(number_);
    advance();
  }

  void digits(size_t &size, bool keep) {
    while (digit(next_)) numberByte(size, keep);
  }

  bool number(Field field) {
    const bool keep = field >= Field::Temperature;
    size_t size = 0;
    if (next_ == '-') numberByte(size, keep);
    if (!digit(next_)) return false;
    if (next_ == '0') numberByte(size, keep);
    else digits(size, keep);
    if (next_ == '.') {
      numberByte(size, keep);
      if (!digit(next_)) return false;
      digits(size, keep);
    }
    if (next_ == 'e' || next_ == 'E') {
      numberByte(size, keep);
      if (next_ == '+' || next_ == '-') numberByte(size, keep);
      if (!digit(next_)) return false;
      digits(size, keep);
    }
    if (!keep || size >= sizeof(number_)) return true;
    number_[size] = '\0';
    return decodeNumber(field);
  }

  bool decodeNumber(Field field) {
    StaticJsonDocument<0> scalar; // El valor numerico raiz no requiere slots.
    const auto status = deserializeJson(scalar, number_);
    if (status == DeserializationError::NoMemory) {
      error_ = WeatherJsonStatus::NoMemory;
      return false;
    }
    if (status) return false;
    const auto value = scalar.as<JsonVariantConst>();
    switch (field) {
      case Field::Temperature: readings_.temperature = value.as<float>(); break;
      case Field::CurrentPrecip: readings_.currentPrecip = value.as<float>(); break;
      case Field::Code: readings_.conditionCode = value.is<int>() ? value.as<int>() : 0; break;
      case Field::Humidity: readings_.humidity = value.is<int>() ? value.as<int>() : -1; break;
      case Field::Observation: readings_.observedAt = value.is<uint32_t>() ? value.as<uint32_t>() : 0; break;
      case Field::Epoch: hour_.epoch = value.is<uint32_t>() ? value.as<uint32_t>() : 0; break;
      case Field::WillRain: hour_.willRain = value.is<int>() ? value.as<int>() : -1; break;
      case Field::Chance: hour_.chance = value.is<int>() ? value.as<int>() : -1; break;
      case Field::HourPrecip: hour_.precip = value.as<float>(); break;
      default: break;
    }
    return true;
  }

  void addHour() {
    if ((hour_.willRain != 0 && hour_.willRain != 1) || hour_.chance < 0 || hour_.chance > 100 ||
        !isfinite(hour_.precip) || hour_.precip < 0) return;
    readings_.forecast.add(hour_.epoch, hour_.willRain == 1 &&
        (hour_.chance >= FORECAST_RAIN_CHANCE || hour_.precip >= FORECAST_RAIN_MM));
  }

  Input &input_;
  WeatherReadings readings_{NAN, NAN, 0, -1, {}, 0};
  Hour hour_;
  char number_[64];
  int next_ = -1;
  WeatherJsonStatus error_ = WeatherJsonStatus::InvalidJson;
};

} // namespace WeatherJsonDetail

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

  // Tras el objeto raiz solo se admite espacio JSON. Verificar tambien el framing HTTP.
  bool finish(int c) {
    while (c >= 0) {
      if (!WeatherJsonDetail::space(c)) return false;
      c = read();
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
  WeatherJsonDetail::WeatherProjection<WeatherJsonReader<Client, Clock>> projection(reader, now);
  const WeatherJsonStatus status = projection.parse(output);
  bytesRead = reader.bytesRead();
  return reader.timedOut() ? WeatherJsonStatus::Timeout : status;
}
