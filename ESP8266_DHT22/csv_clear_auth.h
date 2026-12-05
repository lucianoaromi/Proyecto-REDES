#pragma once
#include <stdint.h>
#include <string.h>

// Definir como macro en secrets.h. Ausente o vacia: borrado deshabilitado.
#ifndef CSV_CLEAR_PASSWORD
#define CSV_CLEAR_PASSWORD ""
#endif

namespace CsvClearAuth {
constexpr size_t MAX_KEY_BYTES = 64;

inline bool isRequest(const char *request) {
  const char *target = strchr(request, ' ');
  if (!target) return false;
  ++target;
  return strncmp(target, "/clearcsv", 9) == 0 &&
      (target[9] == ' ' || target[9] == '?');
}

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
inline bool equalHeader(const char *a, const char *b) {
  while (*a && lower(*a) == lower(*b)) { ++a; ++b; }
  return *a == *b;
}

// Solo recoge los campos necesarios. Se comprueba la clave al terminar la recepcion.
class Headers {
 public:
  void add(const char *name, const char *value) {
    if (equalHeader(name, "Authorization")) {
      if (seen_) { malformed_ = true; return; }
      seen_ = true;
      if (strncmp(value, "Bearer ", 7) != 0) return;
      const size_t size = strlen(value + 7);
      if (!size || size > MAX_KEY_BYTES) return;
      memcpy(token_, value + 7, size);
      tokenLength_ = size;
    } else if (equalHeader(name, "Transfer-Encoding") ||
               (equalHeader(name, "Content-Length") && strcmp(value, "0") != 0)) {
      malformed_ = true;
    }
  }

  int authorize(const char *request, const char *key) const {
    if (strncmp(request, "POST ", 5) != 0) return 405;
    if (strcmp(request, "POST /clearcsv HTTP/1.1") != 0 &&
        strcmp(request, "POST /clearcsv HTTP/1.0") != 0) return 400;
    size_t keyLength = 0;
    while (keyLength <= MAX_KEY_BYTES && key[keyLength]) {
      if (key[keyLength] < 33 || key[keyLength] > 126) return 503;
      ++keyLength;
    }
    if (!keyLength || keyLength > MAX_KEY_BYTES) return 503;
    if (malformed_) return 400;
    // Recorrer toda la clave evita terminar en el primer caracter diferente.
    unsigned difference = static_cast<unsigned>(tokenLength_ ^ keyLength);
    for (size_t i = 0; i < keyLength; ++i)
      difference |= static_cast<unsigned char>(token_[i]) ^ static_cast<unsigned char>(key[i]);
    return difference == 0 ? 200 : 403;
  }

 private:
  char token_[MAX_KEY_BYTES] = {};
  size_t tokenLength_ = 0;
  bool seen_ = false;
  bool malformed_ = false;
};

template <typename Client>
void reject(Client &client, int status) {
  client.println(status == 405 ? "HTTP/1.1 405 Method Not Allowed" :
                 status == 503 ? "HTTP/1.1 503 Service Unavailable" :
                 status == 403 ? "HTTP/1.1 403 Forbidden" : "HTTP/1.1 400 Bad Request");
  if (status == 405) client.println("Allow: POST");
  client.println("Content-Type: text/plain; charset=utf-8");
  client.println("Cache-Control: no-store");
  client.println("Connection: close");
  client.println();
  client.println("Solicitud de borrado rechazada.");
}
} // namespace CsvClearAuth
