#pragma once
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace WeatherCsv {
enum class StorageState : uint8_t { Unconfirmed, Normal, LowSpace, InfoError };
static const char HEADER[] = "FechaHora,TemperaturaLocal_C,HumedadLocal_pct,TemperaturaExterior_C,HumedadExterior_pct,FechaHoraWeatherAPI";
static const size_t ROW_SIZE = 160;
inline bool legacyHeader(const char *s) {
  return strcmp(s, "FechaHora,Temperatura,Hum.edad") == 0;
}
inline size_t row(char *out, size_t capacity, const char *date, float t, float h,
                  float exteriorT, float exteriorH, time_t updated) {
  char stamp[20] = "";
  if (updated > 0 && isfinite(exteriorT) && isfinite(exteriorH)) {
    struct tm *local = localtime(&updated);
    if (local) strftime(stamp, sizeof(stamp), "%d/%m/%Y %H:%M:%S", local);
  }
  const int n = stamp[0] ?
      snprintf(out, capacity, "%s,%.1f,%.0f,%.1f,%.0f,%s\r\n", date, t, h, exteriorT, exteriorH, stamp) :
      snprintf(out, capacity, "%s,%.1f,%.0f,,,\r\n", date, t, h);
  return n > 0 && static_cast<size_t>(n) < capacity ? static_cast<size_t>(n) : 0;
}
enum class Status { Missing, Empty, Valid, Tail, BadHeader, BadRow, ReadError };
struct Summary {
  Status status = Status::Missing;
  size_t end = 0;       // Primer byte posterior a la última línea completa.
  size_t wireBytes = 0; // Filas exportadas con CRLF y relleno del legado, sin cabecera.
  unsigned long rows = 0;
  char first[11] = {}, last[11] = {};
};

enum class Shape { Invalid, Prefix, Complete };
inline bool digit(char c) { return c >= '0' && c <= '9'; }

inline Shape timestamp(const char *s, size_t n, bool local) {
  if (local && n && s[0] == 'S') {
    if (n > 8 || memcmp(s, "Sin hora", n)) return Shape::Invalid;
    return n == 8 ? Shape::Complete : Shape::Prefix;
  }
  static const char mask[] = "dd/dd/dddd dd:dd:dd";
  if (n > sizeof(mask) - 1) return Shape::Invalid;
  for (size_t i = 0; i < n; ++i) {
    if (mask[i] == 'd' ? !digit(s[i]) : s[i] != mask[i]) return Shape::Invalid;
  }
  auto pair = [&](size_t i) { return 10 * (s[i] - '0') + s[i + 1] - '0'; };
  if ((n >= 1 && s[0] > '3') || (n >= 4 && s[3] > '1') || (n >= 12 && s[11] > '2') ||
      (n >= 15 && s[14] > '5') || (n >= 18 && s[17] > '6'))
    return Shape::Invalid;
  if (n >= 2 && (pair(0) < 1 || pair(0) > 31)) return Shape::Invalid;
  if (n >= 5) {
    const int month = pair(3);
    if (month < 1 || month > 12) return Shape::Invalid;
    static const uint8_t days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (pair(0) > days[month - 1]) return Shape::Invalid;
    if (month == 2 && pair(0) == 29 && n >= 10) {
      const int year = pair(6) * 100 + pair(8);
      if (year % 4 || (year % 100 == 0 && year % 400)) return Shape::Invalid;
    }
  }
  if ((n >= 13 && pair(11) > 23) || (n >= 16 && pair(14) > 59) || (n >= 19 && pair(17) > 60))
    return Shape::Invalid;
  return n == sizeof(mask) - 1 ? Shape::Complete : Shape::Prefix;
}

inline Shape number(const char *s, size_t n) {
  size_t i = n && s[0] == '-' ? 1 : 0;
  if (i == n) return Shape::Prefix;
  if (!digit(s[i])) return Shape::Invalid;
  while (i < n && digit(s[i]))
    ++i;
  if (i == n) return Shape::Complete;
  if (s[i++] != '.') return Shape::Invalid;
  if (i == n) return Shape::Prefix;
  while (i < n && digit(s[i]))
    ++i;
  return i == n ? Shape::Complete : Shape::Invalid;
}

inline Shape rowShape(const char *line, bool legacy) {
  const unsigned last = legacy ? 2 : 5;
  bool exterior = false;
  const char *field = line;
  for (unsigned i = 0; i <= last; ++i) {
    const char *comma = strchr(field, ',');
    const size_t n = comma ? static_cast<size_t>(comma - field) : strlen(field);
    if (i == 3) exterior = n != 0;
    Shape shape;
    if (i >= 3 && !exterior)
      shape = n ? Shape::Invalid : Shape::Complete;
    else if (i == 0 || i == 5)
      shape = timestamp(field, n, i == 0);
    else
      shape = number(field, n);
    if (shape == Shape::Invalid || (comma && shape != Shape::Complete)) return Shape::Invalid;
    if (!comma) return i == last ? shape : Shape::Prefix;
    field = comma + 1;
  }
  return Shape::Invalid;
}

// El tamaño se comprueba contra el descriptor antes del recorrido. Una lectura
// corta dentro de esos bytes siempre es un error de E/S, incluso en el último bloque.
template <typename Input, typename Emit>
Status scan(Input &input, size_t bytes, bool legacy, Summary &summary, Emit emit) {
  if (!bytes) return Status::Empty;
  uint8_t block[256];
  char line[ROW_SIZE];
  size_t used = 0;
  bool cr = false;
  for (size_t base = 0; base < bytes;) {
    const size_t count = bytes - base < sizeof(block) ? bytes - base : sizeof(block);
    if (input.read(block, count) != static_cast<int>(count)) return Status::ReadError;
    for (size_t i = 0; i < count; ++i) {
      const char ch = static_cast<char>(block[i]);
      const Status invalid = summary.end ? Status::BadRow : Status::BadHeader;
      if (ch == '\r' && !cr) {
        cr = true;
        continue;
      }
      if (ch != '\n') {
        if (cr || ch < ' ' || ch > '~' || used + 1 >= sizeof(line)) return invalid;
        line[used++] = ch;
        continue;
      }
      line[used] = '\0';
      const size_t next = base + i + 1;
      if (!summary.end) {
        if (!(legacy ? legacyHeader(line) : strcmp(line, HEADER) == 0)) return Status::BadHeader;
      } else {
        const Shape shape = rowShape(line, legacy);
        if (shape != Shape::Complete) {
          return next == bytes && shape == Shape::Prefix && strchr(line, ',') ? Status::Tail : Status::BadRow;
        }
        if (!emit(line, used, legacy)) return Status::ReadError;
        if (!summary.rows) memcpy(summary.first, line, 10);
        memcpy(summary.last, line, 10);
        ++summary.rows;
        summary.wireBytes += used + (legacy ? 5 : 2);
      }
      summary.end = next;
      used = 0;
      cr = false;
    }
    base += count;
    yield();
  }
  if (!summary.end) return Status::BadHeader;
  if (!used && !cr) return Status::Valid;
  line[used] = '\0';
  return used && rowShape(line, legacy) != Shape::Invalid ? Status::Tail : Status::BadRow;
}

inline bool recoverable(const Summary &legacy, const Summary &active) {
  // Un único sufijo en el historial combinado, siempre con alguna fila anterior.
  if (!legacy.rows && !active.rows) return false;
  if (legacy.status == Status::Tail) return !active.rows && active.status != Status::Tail;
  return active.status == Status::Tail;
}

template <typename Output> struct ExportBuffer {
  Output &output;
  uint8_t buffer[512];
  size_t used = 0;
  size_t remaining;
  bool sendFailed = false;
  bool flush() {
    size_t sent = 0;
    while (sent < used) {
      const size_t n = output.write(buffer + sent, used - sent);
      if (!n) {
        sendFailed = true;
        return false;
      }
      sent += n;
    }
    used = 0;
    return true;
  }
  bool append(const char *text, size_t length) {
    if (length > remaining) return false;
    remaining -= length;
    while (length) {
      if (used == sizeof(buffer) && !flush()) return false;
      const size_t space = sizeof(buffer) - used;
      const size_t n = length < space ? length : space;
      memcpy(buffer + used, text, n);
      used += n;
      text += n;
      length -= n;
    }
    return true;
  }
  ExportBuffer(Output &out, size_t length) : output(out), remaining(length) {}
};
} // namespace WeatherCsv
