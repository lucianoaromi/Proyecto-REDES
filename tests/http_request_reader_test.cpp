#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>

uint32_t ticks;
unsigned yields;
uint32_t millis() { return ticks; }
void delay(unsigned ms) { ticks += ms; ++yields; }
void yield() { ++yields; }
#include "http_request_reader.h"

struct Client {
  std::string bytes;
  size_t position = 0;
  uint32_t started = 0, gap = 0;
  bool holdOpen = true;
  bool connected() const { return holdOpen || position < bytes.size(); }
  int read() {
    if (position == bytes.size() || ticks - started < position * gap) return -1;
    return static_cast<unsigned char>(bytes[position++]);
  }
};

int receive(const std::string &wire, uint32_t gap = 0, bool holdOpen = true, uint32_t now = 0) {
  ticks = now;
  yields = 0;
  Client client{wire, 0, now, gap, holdOpen};
  char request[HttpRequest::MAX_REQUEST_BYTES + 1];
  return HttpRequest::receive(client, now, request, [](const char *, const char *) {});
}

int main() {
  const std::string request = "GET /data HTTP/1.1\r\n";
  assert(receive(request + "\r\n") == 0);
  assert(receive(request + "Host: monitor.local\r\n") == 408 && ticks == 1000 && yields > 0);
  assert(receive("") == 408 && ticks == 1000);
  assert(receive(request + "Host: monitor.local\r\n\r\n", 45) == 408 && ticks == 1000);
  assert(receive(request + "Host: monitor.local\r\n\r\n", 10) == 0 && ticks < 1000);
  assert(receive("GET /" + std::string(300, 'x') + " HTTP/1.1\r\n\r\n") == 414);
  assert(receive(request + "X: " + std::string(254, 'x') + "\r\n\r\n") == 431);
  assert(receive(request + "X: " + std::string(253, 'x') + "\r\n\r\n") == 0 && yields > 0);
  const std::string header = "X:" + std::string(198, 'x') + "\r\n";
  std::string headers;
  for (int i = 0; i < 10; ++i) headers += header;
  assert(receive(request + headers + "Y:" + std::string(22, 'y') + "\r\n\r\n") == 0);
  assert(receive(request + headers + "Y:" + std::string(23, 'y') + "\r\n\r\n") == 431);
  assert(receive("GET /data HTTP/1.1\n\n") == 400);
  assert(receive(request + "Host: bad\rX") == 400);
  assert(receive(request + "Host : invalid\r\n\r\n") == 400);
  assert(receive(request + "Host: \r", 0, false) == 400 && ticks == 0);
  assert(receive("GET /data", 0, false) == 400 && ticks == 0);
  assert(receive(request + "\r\n", 45, true, UINT32_MAX - 50) == 0);
  assert(receive(request + "Host: monitor.local\r\n\r\n", 45, true, UINT32_MAX - 50) == 408 && ticks == 949);

  const char *browserRequests[] = {"GET / HTTP/1.1", "GET /data HTTP/1.1", "GET /csv HTTP/1.1",
      "GET /csvinfo HTTP/1.1", "GET /led HTTP/1.1", "PUT /led?mode=manual&on=1 HTTP/1.1",
      "PUT /led?mode=auto HTTP/1.1", "POST /clearcsv HTTP/1.1"};
  for (const char *line : browserRequests) {
    const std::string browserHeaders = "\r\nHost: monitor.local\r\nConnection: keep-alive\r\n"
        "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/130.0.0.0 Safari/537.36\r\n"
        "Accept: */*\r\nAccept-Language: es-AR,es;q=0.9\r\nAccept-Encoding: gzip, deflate\r\n"
        "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n"
        "Referer: http://monitor.local/\r\n\r\n";
    assert(receive(line + browserHeaders) == 0);
  }
  std::cout << "PASS: recepcion HTTP valida, CRLF, solicitudes normales, 400/408/414/431, "
               "limites, desconexion y rollover. Espera global simulada: 1000 ms.\n";
}
