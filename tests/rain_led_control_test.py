"""Ejecuta los callbacks reales de lluvia y controlador HTTP con GPIO/Ticker simulados."""
import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--compiler", required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
source = (root / "ESP8266_DHT22/ESP8266_DHT22.ino").read_text(encoding="utf-8")
names = ["toggleRainLed", "stopRainWindow", "startRainWindow", "disableRainPattern",
         "enableRainPattern", "actualizarPatronLluvia", "cambiarControlLluvia",
         "estadoLedLluvia", "actualizarLedsClima"]

def function(name):
    match = re.search(r"^(?:void|bool) (?:IRAM_ATTR )?" + name + r"\([^\n]*\) \{", source, re.M)
    assert match, name
    return source[match.start():source.index("\n}", match.start()) + 2]

constants = "\n".join(re.search(r"^const [^\n]*\b" + name + r"\s*=[^;]*;", source, re.M).group()
                      for name in ["BRILLO_LLUVIA", "BRILLO_LLUVIA_MANUAL", "RAIN_BLINK_INTERVAL",
                                   "RAIN_BURST_DURATION", "RAIN_BURST_PERIOD", "MODO_PRUEBA_LLUVIA",
                                   "MIN_TLS_TIME", "WEATHER_INTERVAL"])
globals_cpp = source[source.index("bool  lluviaApi"):source.index("unsigned long lastWeatherCheck")]
publish = source[source.index("  tempApi = readings.temperature;"):source.index('  Serial.printf_P(PSTR("[API] Temp API')]
# Verificar también los puntos de integración que pueden devolver las salidas al automático.
assert "actualizarLedsClima(millis());" in source[source.index("if (!active) {"):source.index("ledApi.connectionAlert(active);")]
assert "actualizarLedsClima(millis());" in source[source.index("clearHeaders.authorize"):source.index("if (ledApi.handleRequest")]
prefix = r'''
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#define IRAM_ATTR
#define HIGH 1
#define LOW 0
const uint8_t LED_API = 12, LED_RAIN = 13;
struct Write { int pin, value; };
std::vector<Write> writes;
int d6 = 0, d7 = 0;
void digitalWrite(unsigned char pin, int value) {
  if (pin != LED_API) std::abort();
  d6 = value; writes.push_back({pin,value});
}
void analogWrite(unsigned char pin, int value) {
  if (pin != LED_RAIN || value < 0 || value > 255) std::abort();
  d7 = value; writes.push_back({pin,value});
}
unsigned long ticks = 0;
unsigned long millis() { return ticks; }
void (*duringDetach)() = nullptr;
struct Ticker {
  void (*callback)() = nullptr;
  unsigned long interval = 0;
  bool repeat = false;
  int attachments = 0;
  void detach() {
    callback = nullptr;
    if (duringDetach) { auto pending = duringDetach; duringDetach = nullptr; pending(); }
  }
  void attach_ms(unsigned long ms, void (*fn)()) {
    interval = ms; callback = fn; repeat = true; ++attachments;
  }
  void once_ms(unsigned long ms, void (*fn)()) {
    attach_ms(ms, fn); repeat = false;
  }
  void fire() {
    auto pending = callback;
    if (!repeat) callback = nullptr;
    if (pending) pending();
  }
};
#include "led_api_control.h"
#include "rain_detection.h"
#include "rain_forecast.h"
#include "weather_observation.h"
const uint32_t firstEpoch = 1794939300;
time_t simulatedEpoch = firstEpoch, weatherLastSuccessTime = 0;
time_t horaSincronizadaActual() { return simulatedEpoch; }
uint32_t weatherObservedAt = firstEpoch;
unsigned long weatherLastSuccessMillis = 0;
bool weatherLastAttemptOk = false, weatherQueryError = false;
RainForecast pronosticoApi;
RainForecastState estadoPronosticoApi = RainForecastState::Unavailable;
WeatherObservation::State estadoObservacion = WeatherObservation::State::Unverified;
float tempApi = 20, humApi = 50;
float precipApi = 0;
int conditionCodeApi = 0;
RainCriterion rainCriterionApi = RainCriterion::None;
struct Readings {
  float currentPrecip; int conditionCode; float temperature, humidity;
  uint32_t observedAt; RainForecast forecast;
};
struct CurrentReadings { float currentPrecip; int conditionCode; };
void cambiarControlLluvia(bool, bool);
bool estadoLedLluvia();
LedApiControl ledApi(LED_API, cambiarControlLluvia, estadoLedLluvia);
struct Output {
  std::string text;
  void print(const char *s) { text += s; }
  void println(const char *s = "") { text += s; text += "\r\n"; }
};
int checks = 0;
void check(bool value, const char *message) {
  ++checks;
  if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
void command(const char *line) {
  Output out;
  check(ledApi.handleRequest(line,out), "ruta LED");
  check(out.text.find("HTTP/1.1 200 OK") == 0, "HTTP 200");
}
'''
suffix = r'''
void applyCurrent(CurrentReadings r) {
  publish({r.currentPrecip, r.conditionCode, tempApi, humApi, weatherObservedAt, pronosticoApi});
}
bool stopped() {
  return !rainBlinkTicker.callback && !rainWindowEndTicker.callback && !rainBurstTicker.callback;
}
void automatic() { command("PUT /led?mode=auto HTTP/1.1"); }
void manual(bool on) {
  command(on ? "PUT /led?mode=manual&on=1 HTTP/1.1" : "PUT /led?mode=manual&on=0 HTTP/1.1");
  check(ledApi.manual(), "modo manual");
  check(d6 == (on ? HIGH : LOW) && d7 == (on ? BRILLO_LLUVIA_MANUAL : 0), "ambos GPIO");
  check(stopped() && !rainPatternEnabled && !rainWindowActive, "Ticker desarmados");
}
int main() {
  ledApi.begin();
  check(!ledApi.manual() && d6 == 0 && d7 == 0 && stopped(), "arranque automatico");
  check(BRILLO_LLUVIA == 32 && BRILLO_LLUVIA_MANUAL == 32, "PWM automatico y manual");
  check(RAIN_BLINK_INTERVAL == 500 && RAIN_BURST_DURATION == 60000 &&
        RAIN_BURST_PERIOD == 300000, "tiempos originales");
  lluviaPronosticoApi = true; ticks = 1000; actualizarPatronLluvia();
  check(rainPatternEnabled && rainWindowActive && lastRainBurst == ticks, "primera rafaga");
  check(rainBlinkTicker.interval == 500 && rainWindowEndTicker.interval == 60000 &&
        rainBurstTicker.interval == 300000, "Ticker configurados");
  rainBlinkTicker.fire();
  check(d7 == 32 && rainLedState, "parpadeo ON");
  rainBlinkTicker.fire();
  check(d7 == 0 && !rainLedState, "parpadeo OFF");
  auto oldBlink = rainBlinkTicker.callback;
  auto oldStop = rainWindowEndTicker.callback;
  auto oldStart = rainBurstTicker.callback;
  duringDetach = oldBlink; // Callback pendiente justo al pasar a manual.
  manual(true);
  size_t count = writes.size();
  oldBlink(); oldStop(); oldStart();
  disableRainPattern(); enableRainPattern();
  lluviaApi = true; lluviaPronosticoApi = false;
  actualizarPatronLluvia(); ledApi.weather(12);
  check(writes.size() == count && d6 == HIGH && d7 == 32, "manual inmune a callbacks y clima");
  manual(false);
  count = writes.size();
  oldBlink(); oldStop(); oldStart();
  ledApi.weather(40); actualizarPatronLluvia();
  check(writes.size() == count && d6 == LOW && d7 == 0, "OFF no reactivado por clima/Ticker");
  automatic();
  check(!ledApi.manual() && d6 == HIGH && d7 == 32 && stopped(), "lluvia actual fija restaurada");
  Output snapshot; ledApi.printState(snapshot);
  check(snapshot.text == "{\"mode\":\"auto\",\"on\":true,\"d6\":true,\"d7\":true}", "estado ambos ON");
  manual(true);
  lluviaApi = false; lluviaPronosticoApi = false; ledApi.weather(20);
  automatic();
  check(d6 == LOW && d7 == 0 && stopped(), "sin lluvia restaurado");
  manual(false);
  lluviaPronosticoApi = true; ledApi.weather(35); ticks = 450000;
  automatic();
  check(d6 == HIGH && d7 == 0 && rainWindowActive && lastRainBurst == ticks, "pronostico reinicia rafaga");
  const int attachments = rainBlinkTicker.attachments;
  automatic();
  check(rainBlinkTicker.attachments == attachments, "automatico repetido no reinicia");
  ticks += 500; rainBlinkTicker.fire();
  check(d7 == 32, "parpadeo restaurado");
  ticks = lastRainBurst + 60000; rainWindowEndTicker.fire();
  check(d7 == 0 && !rainWindowActive && !rainBlinkTicker.callback && rainBurstTicker.callback,
        "fin de ventana mantiene repeticion");
  ticks = lastRainBurst + 300000; rainBurstTicker.fire();
  check(rainWindowActive && rainBlinkTicker.callback && rainWindowEndTicker.callback, "siguiente rafaga");
  lluviaApi = true; actualizarPatronLluvia();
  check(d7 == 32 && stopped(), "actual tiene prioridad sobre pronostico");
  lluviaApi = lluviaPronosticoApi = false; actualizarPatronLluvia();
  check(d7 == 0 && stopped(), "fin de lluvia");
  ledApi.weather(34.9f); check(d6 == LOW, "D6 umbral inferior");
  ledApi.weather(35); check(d6 == HIGH, "D6 umbral original");
  manual(true);
  ledApi.begin();
  check(!ledApi.manual() && d6 == LOW && d7 == 0 && stopped(), "reinicio borra modo manual");
  struct RainCase { float precip; int code; bool confirmed; };
  const RainCase cases[] = {{0.02f,1183,false}, {0.08f,1183,false}, {0.09f,1183,false},
      {0.10f,1183,false}, {0.15f,1189,false}, {0.15f,1087,false},
      {0.09f,1000,false}, {0,1183,false}, {0.05f,1195,false},
      {0.74f,1183,false}, {0.75f,1183,true}, {0.76f,1183,true},
      {0.75f,1189,true}, {0.76f,1195,true}, {0.75f,1087,false}, {0.76f,1000,false}};
  pronosticoApi.capturedAt = firstEpoch;
  pronosticoApi.add(firstEpoch, true);
  for (const auto &test : cases) {
    applyCurrent({test.precip, test.code});
    lluviaPronosticoApi = false;
    actualizarPatronLluvia();
    check(lluviaApi == test.confirmed && d7 == (test.confirmed ? 32 : 0) && stopped(),
        "criterio combinado controla GPIO fijo");
    lluviaPronosticoApi = true;
    actualizarPatronLluvia();
    check(test.confirmed ? stopped() && d7 == 32 : rainPatternEnabled && rainWindowActive,
        "pronostico independiente y prioridad de lluvia actual");
    if (!test.confirmed) {
      rainBlinkTicker.fire();
      check(d7 == 32, "pronostico parpadea pese a lluvia actual sin confirmar");
    }
    manual(false);
    applyCurrent({0.75f, 1183});
    actualizarPatronLluvia();
    check(d7 == 0 && stopped(), "manual OFF domina lluvia confirmada");
    manual(true);
    applyCurrent({0.75f, 1087});
    actualizarPatronLluvia();
    check(d7 == 32 && stopped(), "manual ON domina criterio no confirmado");
    automatic();
    check(!lluviaApi && rainPatternEnabled, "retorno automatico recupera pronostico");
  }
  ledApi.begin();
  tempApi = 40;
  applyCurrent({0.75f, 1183});
  actualizarPatronLluvia();
  check(d6 == HIGH && d7 == 32, "clima antes de alerta");
  ledApi.connectionAlert(true);
  check(d6 == LOW && d7 == 0 && stopped(), "alerta suspende lluvia y temperatura");
  count = writes.size();
  oldBlink(); oldStop(); oldStart();
  actualizarPatronLluvia(); ledApi.weather(39);
  check(writes.size() == count, "ninguna salida automatica interfiere con alerta");
  ledApi.tickConnectionAlert();
  check(d6 == HIGH && d7 == 32, "alerta ambos ON");
  ledApi.tickConnectionAlert();
  check(d6 == LOW && d7 == 0, "alerta ambos OFF");
  manual(true);
  ledApi.tickConnectionAlert(); actualizarPatronLluvia();
  check(d6 == HIGH && d7 == 32, "manual ON domina alerta");
  manual(false);
  ledApi.tickConnectionAlert();
  check(d6 == LOW && d7 == 0, "manual OFF domina alerta");
  automatic();
  ledApi.tickConnectionAlert();
  check(d6 == HIGH && d7 == 32 && stopped(), "automatico durante falla retoma alerta");
  ledApi.connectionAlert(false);
  check(d6 == HIGH && d7 == 32 && stopped(), "recuperacion restaura calor y lluvia actual");
  applyCurrent({0.02f, 1087}); lluviaPronosticoApi = true; actualizarPatronLluvia();
  ledApi.connectionAlert(true);
  check(stopped(), "alerta suspende pronostico");
  ledApi.connectionAlert(false);
  check(rainPatternEnabled && rainWindowActive && d6 == HIGH, "recuperacion restaura pronostico vigente");
  ticks += 500; rainBlinkTicker.fire();
  check(d7 == 32, "Ticker vuelve a funcionar");
  ledApi.connectionAlert(true); manual(true);
  ledApi.connectionAlert(false);
  check(ledApi.manual() && d6 == HIGH && d7 == 32 && stopped(), "recuperacion conserva seleccion manual");

  // Repetir la publicación real del mismo current durante dos horas.
  automatic();
  const Readings wet = {0.75f, 1183, 36, 72, firstEpoch, {}};
  for (unsigned minute = 0; minute <= 120; minute += 10) {
    ticks += WEATHER_INTERVAL;
    simulatedEpoch = firstEpoch + minute * 60;
    publish(wet);
    check(weatherLastSuccessTime == simulatedEpoch && weatherObservedAt == firstEpoch, "consulta y observacion independientes");
    check(d6 == (minute <= 30) && d7 == (minute <= 30 ? 32 : 0), "repetir consulta no rejuvenece calor/lluvia");
  }
  using State = WeatherObservation::State;
  simulatedEpoch = firstEpoch + 1800; actualizarLedsClima(ticks);
  check(estadoObservacion == State::Current && d6 && d7 == 32, "1800 s inclusive tras ajuste NTP");
  ++simulatedEpoch; actualizarLedsClima(ticks);
  check(estadoObservacion == State::Old && !d6 && !d7 && stopped(), "1801 s apaga sin consulta");
  simulatedEpoch = firstEpoch - 120; actualizarLedsClima(ticks);
  check(estadoObservacion == State::Current && d6 && d7 == 32, "adelanto de 120 s permitido");
  --simulatedEpoch; actualizarLedsClima(ticks);
  check(estadoObservacion == State::Unverified && !d6 && !d7, "adelanto de 121 s");
  for (auto invalid : {0U, uint32_t(MIN_TLS_TIME - 1), UINT32_MAX}) {
    simulatedEpoch = firstEpoch; weatherObservedAt = invalid; actualizarLedsClima(ticks);
    check(estadoObservacion == State::Unverified && !d6 && !d7, "epoch ausente, implausible o fuera de tolerancia");
  }
  weatherObservedAt = firstEpoch; simulatedEpoch = 0; actualizarLedsClima(ticks);
  check(estadoObservacion == State::Unverified && !d6 && !d7, "sin reloj sincronizado");
  simulatedEpoch = firstEpoch; weatherLastAttemptOk = false; actualizarLedsClima(ticks);
  check(d6 && d7 == 32 && !lluviaPronosticoApi, "fallo de consulta conserva observacion vigente");
  manual(true); simulatedEpoch += 1801;
  RainForecast nearby; nearby.capturedAt = static_cast<uint32_t>(simulatedEpoch);
  nearby.add(nearby.capturedAt, true);
  publish({0.75f,1183,36,72,firstEpoch,nearby});
  check(ledApi.manual() && d6 && d7 == 32 && stopped(), "manual domina caducidad y pronostico");
  automatic();
  check(!d6 && rainPatternEnabled && rainWindowActive && !d7, "salir de manual restaura solo pronostico vigente");
  rainBlinkTicker.fire(); check(d7 == 32, "PWM del pronostico independiente");
  ticks += WEATHER_INTERVAL; actualizarLedsClima(ticks);
  check(!d7 && stopped(), "pronostico vence a diez minutos");
  simulatedEpoch = firstEpoch; publish(wet); ledApi.connectionAlert(true); ledApi.tickConnectionAlert();
  simulatedEpoch += 1801; actualizarLedsClima(ticks);
  check(d6 && d7 == 32 && stopped(), "alerta domina pese a expiracion");
  ledApi.connectionAlert(false);
  check(!d6 && !d7 && stopped(), "recuperar red no restaura datos caducados");
  weatherObservedAt = static_cast<uint32_t>(simulatedEpoch); applyCurrent({0.75f,1183});
  check(d6 && d7 == 32 && stopped(), "nueva observacion recupera automatismos");
  std::cout << "PASS: " << checks << " comprobaciones D6/D7, PWM y callbacks Ticker reales.\n";
}
'''
args.output.mkdir(parents=True, exist_ok=True)
cpp = args.output / "rain_led_under_test.cpp"
cpp.write_text(prefix + constants + "\n" + globals_cpp + "\n" +
               "\n".join(function(name) for name in names) +
               "\n#define time(ignored) horaSincronizadaActual()\nvoid publish(Readings readings) {\n" +
               publish + "}\n#undef time\n" + suffix, encoding="utf-8")
binary = args.output / "rain_led_test.exe"
include = str(root / "ESP8266_DHT22")
if Path(args.compiler).stem.lower() == "cl":
    cmd = [args.compiler, "/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
           "/I" + include, str(cpp), "/Fo" + str(binary.with_suffix(".obj")), "/Fe" + str(binary)]
else:
    cmd = [args.compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I" + include,
           str(cpp), "-o", str(binary)]
subprocess.run(cmd, check=True)
subprocess.run([str(binary)], check=True)
