#pragma once
#include <WiFiUdp.h>
#include <string.h>

// DNS por IP evita una resolución síncrona adicional. Solo se consulta example.com.
class ConnectivityProbe {
 public:
  void begin(uint8_t destination) {
    cancel();
    server_ = destination == 0 ? IPAddress(1, 1, 1, 1) : IPAddress(8, 8, 8, 8);
    transaction_ = static_cast<uint16_t>(random(1, 65536));
    if (!udp_.begin(0)) return;
    uint8_t query[sizeof(QUESTION) + 12] = {};
    query[0] = transaction_ >> 8;
    query[1] = transaction_ & 255;
    query[2] = 1; // RD
    query[5] = 1; // Una pregunta
    memcpy(query + 12, QUESTION, sizeof(QUESTION));
    if (udp_.beginPacket(server_, 53)) {
      udp_.write(query, sizeof(query));
      sent_ = udp_.endPacket() == 1;
    }
  }
  int poll() {
    if (!sent_) return 0;
    const int size = udp_.parsePacket();
    if (!size) return 0;
    const bool source = udp_.remoteIP() == server_ && udp_.remotePort() == 53;
    uint8_t response[sizeof(QUESTION) + 12] = {};
    const int count = udp_.read(response, sizeof(response));
    // El resto del datagrama se descarta al cerrar el socket o parsear el siguiente.
    if (!source || count != static_cast<int>(sizeof(response)) ||
        response[0] != (transaction_ >> 8) || response[1] != (transaction_ & 255) ||
        response[2] & 0x7a || !(response[2] & 0x80) || (response[3] & 15) != 0 ||
        response[4] != 0 || response[5] != 1 || (response[6] == 0 && response[7] == 0) ||
        memcmp(response + 12, QUESTION, sizeof(QUESTION)) != 0) return 0;
    return 1;
  }
  void cancel() { udp_.stop(); sent_ = false; }

 private:
  // QNAME example.com, QTYPE A, QCLASS IN.
  static constexpr uint8_t QUESTION[] = {7,'e','x','a','m','p','l','e',3,'c','o','m',0,0,1,0,1};
  WiFiUDP udp_;
  IPAddress server_;
  uint16_t transaction_ = 0;
  bool sent_ = false;
};
constexpr uint8_t ConnectivityProbe::QUESTION[];
