#pragma once
#include <stdint.h>
#include <stddef.h>
#include <vector>
#include <algorithm>
class IPAddress {
 public:
  IPAddress() = default;
  IPAddress(unsigned a, unsigned b, unsigned c, unsigned d)
      : value((a << 24) | (b << 16) | (c << 8) | d) {}
  bool operator==(const IPAddress &other) const { return value == other.value; }
 private:
  uint32_t value = 0;
};
inline long random(long minimum, long) { return minimum + 123; }
class WiFiUDP {
 public:
  static std::vector<uint8_t> sent, received;
  static IPAddress source, destination;
  static uint16_t sourcePort;
  int begin(uint16_t) { return 1; }
  int beginPacket(IPAddress server, uint16_t port) { destination = server; return port == 53; }
  size_t write(const uint8_t *data, size_t size) { sent.assign(data, data + size); return size; }
  int endPacket() { return 1; }
  int parsePacket() { return static_cast<int>(received.size()); }
  IPAddress remoteIP() { return source; }
  uint16_t remotePort() { return sourcePort; }
  int read(uint8_t *data, size_t size) {
    size = std::min(size, received.size());
    std::copy(received.begin(), received.begin() + size, data);
    received.clear();
    return static_cast<int>(size);
  }
  void stop() { received.clear(); }
};
