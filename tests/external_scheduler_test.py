"""Ejecuta el despacho real del sketch con reloj, cola HTTP y transportes simulados."""
import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--compiler", required=True)
parser.add_argument("--output", required=True, type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
sketch = (root / "ESP8266_DHT22/ESP8266_DHT22.ino").read_text(encoding="utf-8")


def function(name):
    start = sketch.index("bool " + name + "(")
    return sketch[start:sketch.index("\n}", start) + 2]


def simulated_service(name, result):
    # Mantener el guard de Wi-Fi/hora/RAM que precede a la creación del cliente TLS.
    body = function(name)
    start_tls = body.index("  DIAG_ESTADO(", body.index("if (!puedeIniciarTLS())"))
    return body[:start_tls] + result + "\n}"


constants = "\n".join(re.search(r"^(?:const|constexpr) [^\n]*\b" + name + r" = [^;]+;",
                                sketch, re.M).group()
                      for name in ("WEATHER_INTERVAL", "EXTERNAL_RETRY_MS", "EXTERNAL_MAX_HTTP_WAIT_MS"))
loop = sketch.split("void loop() {", 1)[1].split("\n}", 1)[0]
dispatch = loop[loop.index("  if (!serviciosRedIniciados ||"):]
http = sketch.split("static void atenderClienteHTTP() {", 1)[1]
accept_client = http.split("  const uint32_t receptionStarted", 1)[0]
assert loop.index("wifiProvisioning.process();") < loop.index("atenderConectividad();")
assert loop.index("atenderConectividad();") < loop.index("actualizarLedsClima(ahora);")
assert loop.index("actualizarLedsClima(ahora);") < loop.index("leerDHT()") < loop.index(dispatch)

stubs = r'''
#define PSTR(s) s
#define printf_P printf
#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
using String = std::string;
uint32_t ticks = 0;
uint32_t millis() { return ticks; }
bool clockReady = true;
bool horaValidaParaTLS() { return clockReady; }
bool serviciosRedIniciados = true, avisoInicioPendiente = true, climaInicialPendiente = true;
bool intentoTelegramRealizado = false, intentoWeatherRealizado = false;
bool rainWindowActive = false, rainLedState = false, weatherLastAttemptOk = false;
uint32_t ultimoIntentoWifi = 0, ultimoIntentoTelegram = 0, ultimoIntentoWeather = 0, lastWeatherCheck = 0;
String alertaPendiente;
constexpr int WL_CONNECTED = 1;
struct {
  int state = WL_CONNECTED;
  int reconnects = 0;
  int status() { return state; }
  void reconnect() { ++reconnects; }
  struct IP { String toString() { return "simulada"; } };
  IP localIP() { return {}; }
} WiFi;
struct { bool portal = false; bool portalActive() { return portal; } } wifiProvisioning;
struct {
  unsigned heap = 35000, block = 17000;
  unsigned getFreeHeap() { return heap; }
  unsigned getMaxFreeBlockSize() { return block; }
} ESP;
using WiFiClient = bool;
struct {
  bool queued = false;
  int accepted = 0;
  bool hasClient() { return queued; }
  WiFiClient available() { assert(queued); ++accepted; return true; }
} server;
struct { bool manual() { return false; } } ledApi;
struct { void printf(const char*, ...) {} } Serial;
void actualizarLedsClima(uint32_t) {}
#define DIAG_WEATHER_PERIODICO(...)
#define DIAG_ESTADO(...)
#define DIAG_RECONEXION_WIFI()
#define DIAG_REINICIAR_INTENTO_TG()
#define DIAG_REARMAR_WEATHER()
#define DIAG_REINICIAR_INTENTO_WEATHER()
#define DIAG_MEMORIA(...)
#define DIAG_APLAZAMIENTO_TLS(...)
#define DIAG_FIN(service, start, ...) (void)(start)
std::string turns;
bool success = true;
uint32_t duration = 0;
bool complete(char service) {
  turns += service;
  ticks += duration;
  return success;
}
'''

cases = r'''
void step(uint32_t now, bool http = false) {
  ticks = now;
  server.queued = http;
  const auto before = turns.size();
  const int accepted = server.accepted;
  dispatchOnce();
  assert(turns.size() - before <= 1);
  if (turns.size() != before) assert(server.accepted == accepted);
}
int main(int argc, char** argv) {
  assert(argc == 2);
  const std::string scenario = argv[1];
  if (scenario == "idle") {
    step(0); step(1);
    assert(turns == "TW" && server.accepted == 0);
    step(2, true); assert(server.accepted == 1 && turns == "TW");
  } else if (scenario == "busy") {
    for (uint32_t t = 0; t < 2000; t += 100) step(t, true);
    assert(turns.empty() && server.accepted == 20);
    step(2000, true); assert(turns == "T");
    step(2001, true); step(4000, true);
    assert(turns == "T" && server.accepted == 22);
    step(4001, true); assert(turns == "TW" && server.accepted == 22);
    step(4002, true); assert(server.accepted == 23);
  } else if (scenario == "gap") {
    step(500, true); step(501);
    assert(server.accepted == 1 && turns == "T");
  } else if (scenario == "long_http") {
    step(100, true);
    // Una descarga retiene esta vuelta; en la primera decisión posterior ya vence el plazo.
    step(7100, true);
    assert(turns == "T" && server.accepted == 1);
    step(7101, true); assert(server.accepted == 2);
  } else if (scenario == "weather") {
    avisoInicioPendiente = false;
    success = false; step(0); step(29999);
    assert(turns == "W");
    success = true; step(30000); assert(!climaInicialPendiente);
    step(629999, true); assert(turns == "WW" && server.accepted == 1);
    success = false; step(630000); step(660000);
    assert(turns == "WWW"); // fallo periódico: siguiente turno a los 10 min
    step(1230000); assert(turns == "WWWW");
  } else if (scenario == "telegram") {
    climaInicialPendiente = false;
    success = false; step(0); step(29999, true); assert(turns == "T");
    success = true; alertaPendiente = "simulada"; step(30000);
    assert(!avisoInicioPendiente && !alertaPendiente.empty());
    step(59999); assert(turns == "TT");
    step(60000); assert(turns == "TTT" && alertaPendiente.empty());
  } else if (scenario == "ties") {
    success = false; duration = 31000; // los dos reintentos vencen mientras TLS ocupa el bucle
    for (int i = 0; i < 4; ++i) {
      step(ticks, true);
      assert(server.accepted == i + 1);
      step(ticks + 2000, true);
    }
    assert(turns == "TWTW" && server.accepted == 4);
  } else if (scenario == "network") {
    WiFi.state = 0; step(0); step(30000, true); step(30100);
    assert(WiFi.reconnects == 1 && turns.empty());
    WiFi.state = WL_CONNECTED; clockReady = false; step(60000, true);
    assert(turns.empty() && server.accepted == 2);
    clockReady = true; step(60001); assert(turns == "T");
  } else if (scenario == "portal") {
    serviciosRedIniciados = false; step(0, true);
    serviciosRedIniciados = true; wifiProvisioning.portal = true; step(300000, true);
    assert(turns.empty() && server.accepted == 0 && !intentoTelegramRealizado);
    wifiProvisioning.portal = false; step(300001); assert(turns == "T");
  } else if (scenario == "memory") {
    ESP.heap = 34999; step(0); assert(intentoTelegramRealizado && turns.empty());
    ESP.heap = 35000; ESP.block = 16999; step(1);
    assert(intentoWeatherRealizado && turns.empty());
    ESP.block = 17000; step(29999, true); assert(turns.empty() && server.accepted == 1);
    step(30000); step(30001); assert(turns == "TW");
  } else if (scenario == "burst") {
    rainWindowActive = true; step(0); step(4000, true); step(60000);
    assert(turns == "T" && !intentoWeatherRealizado && server.accepted == 1);
    rainWindowActive = false; step(60001, true);
    rainWindowActive = true; step(62001, true); assert(!intentoWeatherRealizado);
    rainWindowActive = false; step(62002, true); step(64002, true); assert(turns == "TW");
  } else if (scenario == "wrap") {
    climaInicialPendiente = false;
    const uint32_t start = UINT32_MAX - 999;
    lastWeatherCheck = start; // aún no corresponde la consulta periódica
    success = false; step(start, true); step(999, true); assert(turns.empty());
    step(1000, true); assert(turns == "T");
    step(30999); assert(turns == "T"); step(31000); assert(turns == "TT");
  } else return 1;
  std::cout << "PASS " << scenario << "\n";
}
'''
program = "\n".join((stubs, constants, function("puedeIniciarTLS"),
                     simulated_service("enviarTelegram", "  (void)mensaje; return complete('T');"),
                     simulated_service("actualizarClimaApi", "  return complete('W');"),
                     function("atenderServiciosExternos"),
                     "void atenderClienteHTTP() {", accept_client, "}",
                     "void dispatchOnce() {", dispatch, "}", cases))
args.output.mkdir(exist_ok=True, parents=True)
cpp = args.output / "external_scheduler_test.cpp"
cpp.write_text(program, encoding="utf-8")
exe = args.output / "external_scheduler_test.exe"
if Path(args.compiler).stem.lower() == "cl":
    flags = ["/nologo", "/std:c++17", "/EHsc", "/utf-8", "/W4", "/WX",
             "/Fo:" + str(exe.with_suffix(".obj")), "/Fe:" + str(exe)]
else:
    flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-o", str(exe)]
subprocess.run([args.compiler, *flags, str(cpp)], check=True)
for scenario in ("idle", "busy", "gap", "long_http", "weather", "telegram", "ties", "network", "portal",
                 "memory", "burst", "wrap"):
    subprocess.run([str(exe), scenario], check=True)
