"""Compila el bloque /data y el serializador reales con estado y Print simulados."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--compiler", required=True)
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--wasi", action="store_true", help="Usar Zig y ejecutar en el sandbox WASI de Node")
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
source = (Path(__file__).resolve().parents[1] / "ESP8266_DHT22/ESP8266_DHT22.ino").read_text(encoding="utf-8")
helper = source.split("void imprimirClimaExterior(Print &output) {", 1)[1].split("\nvoid loop()", 1)[0]
helper = "void imprimirClimaExterior(Print &output) {" + helper
update_start = source.index("void actualizarLedsClima(unsigned long ahora) {")
weather_update = source[update_start:source.index("\nbool actualizarClimaApi()", update_start)]
endpoint = source.split('  if (HttpActiveClients::isDataRequest(requestLine)) {\n', 1)[1].split("\n  // /csv", 1)[0]
endpoint = endpoint.rsplit("\n  }", 1)[0]
prefix = r'''
#define PERF_HTTP_ROUTE(...) ((void)0)
#define PERF_HTTP_PHASE(...) ((void)0)
#define PERF_HTTP_MOON_BEGIN() ((void)0)
#define PERF_HTTP_MOON_END() ((void)0)
#define F(s) s
#include <cmath>
#include <math.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#define HIGH 1
#define LOW 0
void digitalWrite(unsigned char, int) {}
#include "led_api_control.h"
#include "http_active_clients.h"
#include "rain_detection.h"
#include "rain_forecast.h"
#include "weather_observation.h"
#include "local_average.h"
#include "reset_diagnostics.h"
ResetDiagnostics resetDiagnostics;
struct {
  void getHeapStats(uint32_t *free, uint32_t *largest, uint8_t *frag) const {
    *free = 40112; *largest = 32000; *frag = 12;
  }
  uint32_t getFreeContStack() const { return 1536; }
} ESP;
LocalAverage localAverage;
float precipApi = NAN;
int conditionCodeApi = 0;
RainCriterion rainCriterionApi = RainCriterion::None;
bool lluviaApi = false, lluviaPronosticoApi = false, rainWindowActive = false;
RainForecast pronosticoApi;
RainForecastState estadoPronosticoApi = RainForecastState::Unavailable;
constexpr uint32_t MIN_TLS_TIME = 1704067200;
WeatherObservation::State estadoObservacion = WeatherObservation::State::Unverified;
bool weatherQueryError = false;
const bool MODO_PRUEBA_LLUVIA = false;
bool d7 = false;
void actualizarPatronLluvia() { d7 = lluviaApi; }
HttpActiveClients httpClients;
void rainMode(bool manual, bool on) { d7 = manual && on; }
bool rainState() { return d7; }
LedApiControl ledApi(12, rainMode, rainState);
using String = std::string;
uint32_t remoteAddress = 0x0100007f;
struct Print {
  std::ostringstream text;
  void print(const char *s) { text << s; }
  void print(const String &s) { text << s; }
  void print(char c) { text << c; }
  void print(int n) { text << n; }
  void print(uint32_t n) { text << n; }
  void print(float n, int digits) { text << std::fixed << std::setprecision(digits) << n; }
  void println(const char *s = "") { text << s << "\r\n"; }
  void stop() {}
  uint32_t remoteIP() { return remoteAddress; }
};
float tempApi = NAN, humApi = NAN;
time_t weatherLastSuccessTime = 0;
uint32_t weatherObservedAt = 0;
time_t weatherNow = 1794939831;
time_t horaSincronizadaActual() { return weatherNow; }
time_t fakeWeatherTime(time_t *) { return weatherNow; }
#ifdef __wasi__
struct tm *weatherLocaltime(const time_t *epoch) {
  const time_t localEpoch = *epoch - 3 * 3600;
  return std::gmtime(&localEpoch);
}
#endif
uint32_t weatherLastSuccessMillis = 0, ticks = 0;
bool weatherLastAttemptOk = false;
const uint32_t WEATHER_INTERVAL = 600000;
uint32_t millis() { return ticks; }
float tempFiltrada = 26.8f, humFiltrada = 52, TEMPERATURA = 0, HUMEDAD = 0;
float tempMin = 24.1f, tempMax = 28.4f, humMin = 48, humMax = 60;
const int HOUR_POINTS = 60;
int histCount = 3, histIndex = 3;
float histTemp[HOUR_POINTS] = {26.2f, 26.6f, 26.8f}, histHum[HOUR_POINTS] = {51, 52, 52};
String interfaceTime = "18/10/2026 05:12:00";
String obtenerFechaHora() { return interfaceTime; }
int faseLunar() { return 2; }
String faseIcono(int) { return "🌓"; }
String faseNombre(int) { return "Cuarto creciente"; }
void calcularLunas(String &a, String &b) { a = "09/11/2026"; b = "26/10/2026"; }
'''
suffix = r'''
void emit() {
  // El fixture de serialización inyecta fases de Ticker y estados de los pines.
  estadoObservacion = WeatherObservation::classify(weatherObservedAt, weatherNow, MIN_TLS_TIME);
  Print client;
  getData(client);
  String response = client.text.str();
  std::cout << response.substr(response.find("\r\n\r\n") + 4) << '\n';
}
int main() {
  ResetDiagnostics bounded;
  bounded.capture(String(256, 'x').c_str());
  Print diagnostic;
  bounded.printState(diagnostic, UINT32_MAX, ESP);
  const String expected = "{\"uptimeMs\":4294967295,\"resetReason\":\"" + String(63, 'x') +
      "\",\"freeHeap\":40112,\"maxFreeBlock\":32000,\"heapFragmentation\":12,\"freeContStack\":1536}";
  if (diagnostic.text.str() != expected) return 1;
  // Ejercitar escape JSON y conservación del motivo capturado en setup.
  char reason[] = "External System \"test\"\\reset\n\t\x01";
  resetDiagnostics.capture(reason);
  reason[0] = 'X';
#if defined(_WIN32)
  _putenv_s("TZ", "ART3");
  _tzset();
#elif !defined(__wasi__)
  setenv("TZ", "ART3", 1);
  tzset();
#endif
  emit();
  localAverage.add(1000, 25, 45);
  tempApi = 32.4f; humApi = 64; weatherLastSuccessTime = 1792311000;
  weatherObservedAt = static_cast<uint32_t>(weatherNow);
  ticks = 1000; weatherLastSuccessMillis = ticks; weatherLastAttemptOk = true; emit();
  ticks = 11000; interfaceTime = "18/10/2026 05:13:00"; emit();
  weatherLastAttemptOk = false; weatherQueryError = true; emit();
  weatherLastAttemptOk = true; weatherQueryError = false; ticks = 601001; emit();
  ticks = weatherLastSuccessMillis; tempApi = 0; humApi = 0; emit();
  tempApi = -5.2f; humApi = 100; emit();
  weatherLastSuccessMillis = UINT32_MAX - 1000; ticks = 999; emit();
  httpClients = HttpActiveClients(); remoteAddress = 1; ticks = 0; emit();
  remoteAddress = 2; ticks = 100; emit();
  remoteAddress = 1; ticks = 200; emit();
  ticks = 30100; emit();
  tempApi = 35; precipApi = 0.02f; conditionCodeApi = 1183;
  estadoPronosticoApi = RainForecastState::Dry;
  rainCriterionApi = RainCriterion::BelowThreshold; lluviaApi = false; d7 = false;
  ledApi.weather(tempApi); emit();
  tempApi = 34.9f; ledApi.weather(tempApi); lluviaApi = false;
  lluviaPronosticoApi = true; rainWindowActive = true; d7 = false; emit();
  rainWindowActive = false; emit();
  Print reply; ledApi.handleRequest("PUT /led?mode=manual&on=1 HTTP/1.1", reply); emit();
  ledApi.handleRequest("PUT /led?mode=manual&on=0 HTTP/1.1", reply); emit();
  ledApi.handleRequest("PUT /led?mode=auto HTTP/1.1", reply); emit();
  lluviaPronosticoApi = false; emit();
  weatherLastAttemptOk = false; weatherQueryError = true; emit();
  weatherLastAttemptOk = true; weatherQueryError = false; weatherLastSuccessMillis = ticks; emit();
  const uint32_t forecastEpoch = static_cast<uint32_t>(weatherNow);
  pronosticoApi.capturedAt = forecastEpoch;
  pronosticoApi.add(forecastEpoch, true);
  actualizarLedsClima(ticks); emit();
  ticks += WEATHER_INTERVAL;
  actualizarLedsClima(ticks); emit();
  lluviaApi = true; d7 = true; precipApi = 1.50f;
  rainCriterionApi = RainCriterion::Measured;
  actualizarLedsClima(ticks); emit();
  weatherLastSuccessTime = weatherNow;
  weatherObservedAt = 1794939300;
  weatherLastSuccessMillis = ticks; emit();
  weatherNow = 1794970801; emit();  // Cruce de medianoche sin consulta nueva.
  weatherLastSuccessTime = weatherNow;
  weatherObservedAt = 1794970680; emit();  // Ambos epochs caen el mismo día en UTC.
  weatherObservedAt = 0; emit();
  weatherObservedAt = static_cast<uint32_t>(weatherNow + 121); emit();
  weatherObservedAt = static_cast<uint32_t>(weatherNow);
  weatherLastAttemptOk = true;
  estadoPronosticoApi = RainForecastState::Dry;
  const float amounts[] = {0.02f, 0.10f, 1.49f, 1.50f, 1.51f, 1.50f, 0.09f, 0, 0.05f, 1.51f};
  const int codes[] = {1183, 1183, 1183, 1183, 1189, 1087, 1000, 1183, 1195, 1087};
  for (unsigned i = 0; i < 10; ++i) {
    precipApi = amounts[i]; conditionCodeApi = codes[i];
    rainCriterionApi = currentRainCriterion(precipApi, conditionCodeApi);
    lluviaApi = rainCriterionApi == RainCriterion::Measured;
    d7 = lluviaApi; emit();
  }
  lluviaApi = false; d7 = false; lluviaPronosticoApi = true;
  rainCriterionApi = RainCriterion::Unconfirmed; precipApi = 1.50f; conditionCodeApi = 1087;
  emit();
  lluviaPronosticoApi = false; estadoPronosticoApi = RainForecastState::Unavailable;
  emit();
  // El contexto describe el patron activo, no la fase instantanea del GPIO.
  ledApi.connectionAlert(true); emit();
  ledApi.tickConnectionAlert(); emit();
  ledApi.tickConnectionAlert(); emit();
  ledApi.handleRequest("PUT /led?mode=manual&on=1 HTTP/1.1", reply); emit();
  ledApi.handleRequest("PUT /led?mode=manual&on=0 HTTP/1.1", reply); emit();
  ledApi.handleRequest("PUT /led?mode=auto HTTP/1.1", reply); emit();
  weatherLastSuccessTime = 0; tempApi = NAN; humApi = NAN; emit();
  ledApi.connectionAlert(false); emit();
  weatherLastSuccessTime = weatherNow; tempApi = 32; humApi = 64;
  ledApi.weather(tempApi); lluviaPronosticoApi = true; rainWindowActive = false; emit();
  rainWindowActive = true; d7 = false; emit();
  d7 = true; emit();
  lluviaPronosticoApi = false; rainWindowActive = false; d7 = false;
  estadoPronosticoApi = RainForecastState::Dry; rainCriterionApi = RainCriterion::None; emit();
  localAverage = LocalAverage{}; emit();
  localAverage.add(ticks, 0, 50); tempFiltrada = 0; emit();
  ticks += 10000; emit();
  ++ticks; emit();
  ticks += 300000; emit();
  localAverage.add(ticks, 25, 60); tempFiltrada = 25; humFiltrada = 60; emit();
  weatherObservedAt = static_cast<uint32_t>(weatherNow + 120); emit();
  weatherNow = 0; emit();
}
'''
cpp = args.output / "endpoint_under_test.cpp"
cpp.write_text(prefix + weather_update +
               "\n#define time fakeWeatherTime\n#ifdef __wasi__\n#define localtime weatherLocaltime\n#endif\n" +
               helper + "\n#undef time\n#ifdef __wasi__\n#undef localtime\n#endif\n" +
               "\nvoid getData(Print &client) {\n" + endpoint + "\n}\n" + suffix, encoding="utf-8")
binary = args.output / ("endpoint_test.wasm" if args.wasi else "endpoint_test.exe")
command = [args.compiler]
if args.wasi:
    command += ["c++", "-target", "wasm32-wasi", "-fno-exceptions", "-fno-rtti"]
include = str(Path(__file__).resolve().parents[1] / "ESP8266_DHT22")
if Path(args.compiler).stem.lower() == "cl":
    command += ["/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
                "/D_CRT_SECURE_NO_WARNINGS", "/I" + include,
                "/Fo" + str(binary.with_suffix(".obj")), "/Fe" + str(binary), str(cpp)]
else:
    command += ["-I" + include, "-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", str(cpp), "-o", str(binary)]
subprocess.run(command, check=True)
if args.wasi:
    runner = args.output / "run_endpoint.cjs"
    runner.write_text("const {WASI}=require('node:wasi'); const fs=require('node:fs'); "
                      "(async()=>{const w=new WASI({version:'preview1',args:[],env:{},preopens:{},returnOnExit:true});"
                      "const {instance}=await WebAssembly.instantiate(fs.readFileSync(process.argv[2]),"
                      "{wasi_snapshot_preview1:w.wasiImport});process.exitCode=w.start(instance);})();", encoding="utf-8")
    result = subprocess.run(["node", str(runner), str(binary)], capture_output=True, text=True, encoding="utf-8", check=True)
else:
    result = subprocess.run([str(binary)], capture_output=True, text=True, encoding="utf-8", check=True)
rows = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
assert len(rows) == 61
legacy = {"temp", "hum", "tmin", "tmax", "hmin", "hmax", "time", "hcount", "moonIcon", "moonName", "nextNewMoon", "nextFullMoon", "histT", "histH"}
for row in rows[:8]:
    assert set(row) == legacy | {"weather", "led", "clients", "ledContext", "tempAvg", "humAvg", "sampleId", "sampleAge", "diagnostics"}
    assert row["clients"] == {"active": 1, "limited": False}
    assert row["led"] == {"mode": "auto", "on": False, "d6": False, "d7": False}
    assert row["histT"] == [26.2, 26.6, 26.8]
    assert row["hcount"] == 3 and row["moonName"] == "Cuarto creciente"
assert rows[0]["weather"] == {"valid": False, "temp": None, "hum": None, "updated": None, "observed": None, "stale": False, "queryError": False, "observationStatus": "unverified"}
assert rows[0]["tempAvg"] is None and rows[0]["humAvg"] is None
assert rows[1]["tempAvg"] == 25 and rows[1]["humAvg"] == 45
weather = rows[1]["weather"]
assert weather["valid"] and weather["temp"] == 32.4 and weather["hum"] == 64 and not weather["stale"]
assert weather["updated"] and rows[2]["weather"] == weather and rows[2]["time"] != rows[1]["time"]
assert rows[3]["weather"] == dict(weather, queryError=True)
assert rows[4]["weather"] == weather
assert rows[5]["weather"]["temp"] == 0 and rows[5]["weather"]["hum"] == 0
assert rows[6]["weather"]["temp"] == -5.2 and rows[6]["weather"]["hum"] == 100
assert not rows[7]["weather"]["stale"]
assert [row["clients"]["active"] for row in rows[8:12]] == [1, 2, 2, 1]
assert all(not row["clients"]["limited"] for row in rows[8:])
(args.output / "endpoint-results.json").write_text(json.dumps(rows, ensure_ascii=False, indent=2), encoding="utf-8")
assert rows[0]["ledContext"]["d6"] == rows[0]["ledContext"]["d7"] == "unavailable"
assert rows[0]["ledContext"]["precip"] is None and rows[0]["ledContext"]["code"] is None
assert rows[12]["ledContext"] == {"d6":"hot", "d7":"below_threshold", "criterion":"below_threshold", "window":False, "precip":0.02, "code":1183, "threshold":35}
assert rows[12]["led"]["d6"] and not rows[12]["led"]["d7"]
assert rows[13]["ledContext"]["d6"] == "normal" and not rows[13]["led"]["d6"]
for index in (13, 14, 17):
    assert rows[index]["ledContext"]["d7"] == "forecast" and not rows[index]["led"]["d7"]
assert rows[13]["ledContext"]["window"] and not rows[14]["ledContext"]["window"]
for index in (15, 16):
    assert rows[index]["ledContext"]["d6"] == rows[index]["ledContext"]["d7"] == "manual"
assert rows[15]["led"]["on"] and not rows[16]["led"]["on"]
assert rows[18]["ledContext"]["d7"] == "below_threshold" and not rows[18]["led"]["d7"]
assert rows[19]["weather"]["queryError"] and not rows[19]["weather"]["stale"]
assert not rows[20]["weather"]["queryError"]
assert rows[19]["weather"]["updated"] == rows[20]["weather"]["updated"]
assert rows[1]["ledContext"]["d7"] == "forecast_unavailable" and rows[1]["weather"]["valid"]
assert rows[21]["ledContext"]["d7"] == "forecast"
assert rows[22]["ledContext"]["d7"] == "forecast_unavailable" and rows[22]["weather"]["valid"]
assert rows[23]["ledContext"]["d7"] == "rain" and rows[23]["led"]["d7"]
assert rows[24]["weather"]["observed"] == "15:15" and rows[24]["weather"]["updated"] == "17/11/2026 15:23:51"
assert rows[25]["weather"]["observed"] == "17/11 15:15" and rows[25]["weather"]["updated"] == rows[24]["weather"]["updated"]
assert rows[26]["weather"]["observed"] == "17/11 23:58" and rows[26]["weather"]["updated"] == "18/11/2026 00:00:01"
assert rows[25]["weather"]["observationStatus"] == "old" and rows[25]["weather"]["stale"]
assert all(r["weather"]["observed"] is None and r["weather"]["valid"] and
           r["weather"]["observationStatus"] == "unverified" for r in (rows[27],rows[28],rows[60]))
assert rows[59]["weather"]["observed"] and rows[59]["weather"]["observationStatus"] == "current"
expected_states = ["below_threshold", "below_threshold", "below_threshold", "rain", "rain",
                   "rain_unconfirmed", "below_threshold", "below_threshold", "below_threshold", "rain_unconfirmed"]
assert [row["ledContext"]["d7"] for row in rows[29:39]] == expected_states
assert [row["led"]["d7"] for row in rows[29:39]] == [False, False, False, True, True, False, False, False, False, False]
assert all(rows[index]["ledContext"]["criterion"] == "unconfirmed" for index in (34, 38))
assert rows[39]["ledContext"]["d7"] == "forecast" and rows[39]["ledContext"]["criterion"] == "unconfirmed"
assert rows[40]["ledContext"]["d7"] == "rain_unconfirmed" and not rows[40]["led"]["d7"]
for index in (41, 42, 43, 46, 47):
    assert rows[index]["ledContext"]["d6"] == rows[index]["ledContext"]["d7"] == "connection_alert"
assert [rows[index]["led"]["d7"] for index in (41, 42, 43)] == [False, True, False]
for index in (44, 45):
    assert rows[index]["ledContext"]["d6"] == rows[index]["ledContext"]["d7"] == "manual"
assert rows[44]["led"]["on"] and not rows[45]["led"]["on"]
assert not rows[47]["weather"]["valid"]
assert rows[48]["ledContext"]["d6"] == rows[48]["ledContext"]["d7"] == "unavailable"
assert all(rows[index]["ledContext"]["d7"] == "forecast" for index in (49, 50, 51))
assert not rows[49]["ledContext"]["window"]
assert rows[50]["ledContext"]["window"] and rows[51]["ledContext"]["window"]
assert not rows[50]["led"]["d7"] and rows[51]["led"]["d7"]
assert rows[52]["ledContext"]["d7"] == "dry"
print("PASS: 61 respuestas /data: vigencia, error de consulta, fechas, lluvia, ráfaga/pausa, alerta y prioridad manual D6/D7.")

assert rows[0]["temp"] is None and rows[0]["hum"] is None and rows[0]["tmin"] is None
assert rows[0]["sampleId"] is None
for row in rows:
    diagnostic = row["diagnostics"]
    assert set(diagnostic) == {"uptimeMs", "resetReason", "freeHeap", "maxFreeBlock", "heapFragmentation", "freeContStack"}
    assert diagnostic["resetReason"] == 'External System "test"\\reset\n\t\x01'
    assert diagnostic["freeHeap"] == 40112 and diagnostic["maxFreeBlock"] == 32000
    assert diagnostic["heapFragmentation"] == 12 and diagnostic["freeContStack"] == 1536
    assert isinstance(diagnostic["uptimeMs"], int) and 0 <= diagnostic["uptimeMs"] <= 0xffffffff
assert rows[0]["diagnostics"]["uptimeMs"] == 0
assert rows[1]["diagnostics"]["uptimeMs"] == 1000
assert rows[7]["diagnostics"]["uptimeMs"] == 999
assert rows[1]["temp"] == 26.8 and rows[1]["sampleId"] == 1000 and rows[1]["sampleAge"] == 0
assert rows[53]["temp"] is None and rows[53]["tmin"] is None
assert rows[54]["temp"] == 0 and rows[55]["temp"] == 0
assert rows[55]["sampleAge"] == 10000
assert rows[56]["temp"] is None and rows[56]["tempAvg"] is None
assert rows[57]["temp"] is None and rows[57]["tmin"] == 24.1
assert rows[58]["temp"] == 25 and rows[58]["tempAvg"] == 25
assert rows[58]["sampleId"] != rows[57]["sampleId"]
