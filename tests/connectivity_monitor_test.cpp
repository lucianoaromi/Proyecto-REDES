#include "connectivity_monitor.h"
#include <cassert>
#include <iostream>

struct Transport {
  int result = 0;
  int attempts = 0;
  unsigned destination = 0;
  void begin(unsigned target) { destination = target; result = 0; ++attempts; }
  int poll() { return result; }
  void cancel() {}
};
using Monitor = ConnectivityMonitor<Transport>;

static void success(Monitor &monitor, Transport &transport, uint32_t &now) {
  monitor.process(now, true, true);
  transport.result = 1;
  monitor.process(++now, true, true);
}
static void failure(Monitor &monitor, Transport &transport, uint32_t &now) {
  monitor.process(now, true, true);
  now += Monitor::PROBE_TIMEOUT_MS;
  monitor.process(now, true, true);
  assert(transport.destination == 1);
  now += Monitor::PROBE_TIMEOUT_MS;
  monitor.process(now, true, true);
}
int main() {
  Transport transport;
  Monitor monitor(transport);
  uint32_t now = 0;
  monitor.process(now, false, false);
  now = 600000;
  monitor.process(now, false, false);
  assert(!monitor.alarm() && transport.attempts == 0); // Arranque y portal.
  success(monitor, transport, now);
  assert(monitor.state() == ConnectivityState::Starting);
  now += Monitor::PROBE_INTERVAL_MS;
  success(monitor, transport, now);
  assert(monitor.state() == ConnectivityState::Online);
  now += Monitor::PROBE_INTERVAL_MS;
  failure(monitor, transport, now);
  assert(!monitor.alarm());
  now += Monitor::PROBE_INTERVAL_MS;
  success(monitor, transport, now);
  assert(!monitor.alarm()); // Una falla transitoria se descarta.
  for (unsigned i = 0; i < 3; ++i) {
    now += Monitor::PROBE_INTERVAL_MS;
    failure(monitor, transport, now);
    assert(monitor.alarm() == (i == 2));
  }
  assert(monitor.state() == ConnectivityState::ExternalLost);
  now += Monitor::RECOVERY_INTERVAL_MS;
  success(monitor, transport, now);
  assert(monitor.alarm());
  now += Monitor::RECOVERY_INTERVAL_MS;
  success(monitor, transport, now);
  assert(monitor.state() == ConnectivityState::Online);

  monitor.process(++now, true, false);
  now += Monitor::WIFI_CONFIRM_MS - 1;
  monitor.process(now, true, false);
  assert(!monitor.alarm());
  monitor.process(++now, true, false);
  assert(monitor.state() == ConnectivityState::WifiLost);
  success(monitor, transport, now);
  assert(monitor.alarm());
  now += Monitor::RECOVERY_INTERVAL_MS;
  success(monitor, transport, now);
  assert(!monitor.alarm());

  monitor.process(++now, true, false);
  now += 1000;
  monitor.process(now, true, true);
  assert(!monitor.alarm()); // Corte Wi-Fi breve.
  monitor.externalSuccess(++now);
  now += Monitor::PROBE_INTERVAL_MS;
  monitor.process(now, true, true);
  monitor.externalSuccess(++now);
  assert(monitor.state() == ConnectivityState::Online); // TLS ya existente.

  monitor.process(now, false, true);
  monitor.externalSuccess(++now);
  assert(monitor.state() == ConnectivityState::Starting && !monitor.alarm());
  now = UINT32_MAX - 20000;
  success(monitor, transport, now);
  now += Monitor::PROBE_INTERVAL_MS;
  success(monitor, transport, now);
  assert(monitor.state() == ConnectivityState::Online);
  now += 20000; // rollover
  monitor.process(now, true, false);
  now += Monitor::WIFI_CONFIRM_MS;
  monitor.process(now, true, false);
  assert(monitor.alarm());

  Transport initialTransport;
  Monitor initial(initialTransport);
  now = 0;
  initial.process(now, true, false);
  now = Monitor::STARTUP_GRACE_MS - 1;
  initial.process(now, true, false);
  assert(!initial.alarm());
  initial.process(++now, true, false);
  assert(initial.alarm());

  Transport fallbackTransport;
  Monitor fallback(fallbackTransport);
  now = 100;
  fallback.process(now, true, true);
  assert(fallbackTransport.attempts == 1);
  for (unsigned i = 0; i < 100; ++i) fallback.process(now, true, true);
  assert(fallbackTransport.attempts == 1); // Sin envíos repetidos por loop.
  now += Monitor::PROBE_TIMEOUT_MS;
  fallback.process(now, true, true);
  assert(fallbackTransport.destination == 1);
  fallbackTransport.result = 1;
  fallback.process(++now, true, true);
  assert(!fallback.alarm()); // Primer DNS bloqueado, segundo disponible.
  now += Monitor::PROBE_INTERVAL_MS;
  fallback.process(now, true, true);
  fallback.externalSuccess(++now); // TLS válido cancela una sonda pendiente.
  assert(fallback.state() == ConnectivityState::Online);

  Transport unavailableTransport;
  Monitor unavailable(unavailableTransport);
  now = 0;
  for (unsigned i = 0; i < 3; ++i) {
    failure(unavailable, unavailableTransport, now);
    assert(unavailable.alarm() == (i == 2));
    now += Monitor::PROBE_INTERVAL_MS;
  }
  assert(unavailable.state() == ConnectivityState::ExternalLost);
  std::cout << "PASS: Wi-Fi, acceso externo, dos destinos, confirmacion, recuperacion, TLS, portal y rollover.\n";
}
