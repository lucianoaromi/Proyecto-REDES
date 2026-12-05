#pragma once
#include <stdint.h>
#include <string.h>

// Motivos del Core 3.1.2 caben en este buffer. Sin almacenamiento en flash.
class ResetDiagnostics {
 public:
  void capture(const char *reason) {
    strncpy(reason_, reason, sizeof(reason_) - 1);
    reason_[sizeof(reason_) - 1] = '\0';
  }

  template <typename Output, typename Esp>
  void printState(Output &output, uint32_t uptime, const Esp &esp) const {
    uint32_t free = 0, largest = 0;
    uint8_t fragmentation = 0;
    esp.getHeapStats(&free, &largest, &fragmentation);
    output.print(F("{\"uptimeMs\":")); output.print(uptime);
    output.print(F(",\"resetReason\":\""));
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(reason_); *p; ++p) {
      if (*p == '"' || *p == '\\') {
        output.print('\\'); output.print(static_cast<char>(*p));
      } else if (*p < 32) {
        output.print(F("\\u00"));
        output.print("0123456789abcdef"[*p >> 4]);
        output.print("0123456789abcdef"[*p & 15]);
      } else output.print(static_cast<char>(*p));
    }
    output.print(F("\",\"freeHeap\":")); output.print(free);
    output.print(F(",\"maxFreeBlock\":")); output.print(largest);
    output.print(F(",\"heapFragmentation\":")); output.print(fragmentation);
    // Marca mínima de pila libre desde el arranque, calculada por el Core.
    output.print(F(",\"freeContStack\":")); output.print(esp.getFreeContStack());
    output.print('}');
  }

 private:
  char reason_[64] = {};
};
