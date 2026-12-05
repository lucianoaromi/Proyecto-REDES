#include "connectivity_probe.h"
#include <cassert>
#include <iostream>
std::vector<uint8_t> WiFiUDP::sent, WiFiUDP::received;
IPAddress WiFiUDP::source, WiFiUDP::destination;
uint16_t WiFiUDP::sourcePort = 53;
static void response() {
  WiFiUDP::received = WiFiUDP::sent;
  WiFiUDP::received[2] = 0x81;
  WiFiUDP::received[3] = 0x80;
  WiFiUDP::received[7] = 1;
  WiFiUDP::source = WiFiUDP::destination;
  WiFiUDP::sourcePort = 53;
}
int main() {
  ConnectivityProbe probe;
  probe.begin(0);
  assert(WiFiUDP::destination == IPAddress(1,1,1,1) && WiFiUDP::sent.size() == 29);
  assert(probe.poll() == 0);
  response(); assert(probe.poll() == 1);
  response(); WiFiUDP::source = IPAddress(192,168,0,1); assert(probe.poll() == 0);
  response(); WiFiUDP::sourcePort = 123; assert(probe.poll() == 0);
  response(); WiFiUDP::received[0] ^= 1; assert(probe.poll() == 0);
  response(); WiFiUDP::received[13] = 'x'; assert(probe.poll() == 0);
  response(); WiFiUDP::received[2] &= ~0x80; assert(probe.poll() == 0);
  response(); WiFiUDP::received[2] |= 2; assert(probe.poll() == 0);
  response(); WiFiUDP::received[3] = 0x82; assert(probe.poll() == 0);
  response(); WiFiUDP::received[7] = 0; assert(probe.poll() == 0);
  response(); WiFiUDP::received.resize(12); assert(probe.poll() == 0);
  probe.cancel(); response(); assert(probe.poll() == 0);
  probe.begin(1); assert(WiFiUDP::destination == IPAddress(8,8,8,8));
  response(); assert(probe.poll() == 1);
  std::cout << "PASS: DNS origen, puerto, ID, pregunta, QR, truncamiento, errores y destinos.\n";
}
