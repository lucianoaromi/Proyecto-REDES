#pragma once
#include <stdint.h>
#include <string.h>

namespace HttpRequest {
constexpr size_t MAX_REQUEST_BYTES = 256;
constexpr size_t MAX_HEADER_BYTES = 256;
constexpr size_t MAX_HEADERS_BYTES = 2048; // Incluye los CRLF y la linea vacia final.
constexpr uint32_t TIMEOUT_MS = 1000;

inline bool tokenChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || (c && strchr("!#$%&'*+-.^_`|~", c));
}

inline bool validRequestLine(const char *line) {
  const char *cursor = line;
  while (tokenChar(*cursor)) ++cursor;
  if (cursor == line || *cursor++ != ' ') return false;
  const char *target = cursor;
  while (*cursor && *cursor != ' ') {
    if (static_cast<unsigned char>(*cursor) <= 32) return false;
    ++cursor;
  }
  return cursor != target && (strcmp(cursor, " HTTP/1.1") == 0 ||
                              strcmp(cursor, " HTTP/1.0") == 0);
}

template <typename Client>
class Reader {
 public:
  Reader(Client &client, uint32_t started) : client_(client), started_(started) {}

  // Devuelve un codigo HTTP de error, o 0 al completar la linea CRLF.
  int line(char *buffer, size_t limit, bool header) {
    size_t length = 0;
    bool cr = false;
    while (uint32_t(millis() - started_) < TIMEOUT_MS) {
      const int byte = client_.read(); // WiFiClient::read() no espera nuevos datos.
      if (byte < 0) {
        if (!client_.connected()) return 400;
        delay(1);
        continue;
      }
      if (header && ++headerBytes_ > MAX_HEADERS_BYTES) return 431;
      if (cr) {
        if (byte != '\n') return 400;
        buffer[length] = '\0';
        return 0;
      }
      if (byte == '\r') {
        cr = true;
        continue;
      }
      if ((byte < 32 && !(header && byte == '\t')) || byte == 127) return 400;
      if (length == limit) return header ? 431 : 414;
      buffer[length++] = static_cast<char>(byte);
      if ((length & 127) == 0) yield();
    }
    return 408;
  }

 private:
  Client &client_;
  uint32_t started_;
  size_t headerBytes_ = 0;
};

template <typename Client, typename OnHeader>
int receive(Client &client, uint32_t started, char (&request)[MAX_REQUEST_BYTES + 1], OnHeader onHeader) {
  Reader<Client> reader(client, started);
  int status = reader.line(request, MAX_REQUEST_BYTES, false);
  if (status) return status;
  if (!validRequestLine(request)) return 400;

  char header[MAX_HEADER_BYTES + 1];
  for (;;) {
    status = reader.line(header, MAX_HEADER_BYTES, true);
    if (status || !header[0]) return status;
    char *separator = header;
    while (tokenChar(*separator)) ++separator;
    if (separator == header || *separator != ':') return 400;
    *separator++ = '\0';
    while (*separator == ' ' || *separator == '\t') ++separator;
    char *end = separator + strlen(separator);
    while (end > separator && (end[-1] == ' ' || end[-1] == '\t')) --end;
    *end = '\0';
    onHeader(header, separator);
  }
}

inline const char *errorResponse(int status) {
  switch (status) {
    case 408: return "HTTP/1.1 408 Request Timeout\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    case 414: return "HTTP/1.1 414 URI Too Long\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    case 431: return "HTTP/1.1 431 Request Header Fields Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    default: return "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
  }
}
} // namespace HttpRequest
